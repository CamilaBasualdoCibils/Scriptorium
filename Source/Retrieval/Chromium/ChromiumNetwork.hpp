#pragma once

#ifdef __linux__
#include <arpa/inet.h>
#include <netdb.h>
#include <net/if.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <poll.h>
#include <unistd.h>
#include <fcntl.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstring>
#include <filesystem>
#include <memory>
#include <optional>
#include <stdexcept>
#include <cctype>
#include <cerrno>
#include <regex>
#include <string>
#include <thread>
#include <vector>

namespace Scriptorium::BrowserNetwork {

struct Socket {
    int fd{-1};
    explicit Socket(int value = -1) : fd(value) {}
    ~Socket() { if (fd >= 0) close(fd); }
    Socket(const Socket&) = delete;
    Socket& operator=(const Socket&) = delete;
};

struct Origin {
    std::string scheme, host, port;
    std::string Authority() const { return host + ":" + port; }
    std::string Base() const { return scheme + "://" + host + ((scheme == "https" && port == "443") || (scheme == "http" && port == "80") ? "" : ":" + port); }
};

inline std::optional<Origin> ParseOrigin(const std::string& url)
{
    static const std::regex pattern(R"(^(https?)://([A-Za-z0-9.-]+)(?::([0-9]{1,5}))?(?:[/?#].*)?$)");
    std::smatch parts;
    if (url.size() > 8192 || !std::regex_match(url, parts, pattern)) return {};
    Origin origin{parts[1], parts[2], parts[3].matched ? parts[3].str() : (parts[1] == "https" ? "443" : "80")};
    std::ranges::transform(origin.host, origin.host.begin(), [](unsigned char c) { return std::tolower(c); });
    if (std::stoi(origin.port) < 1 || std::stoi(origin.port) > 65535) return {};
    return origin;
}

inline bool Allowed(const sockaddr* address, bool fixture)
{
    if (address->sa_family != AF_INET) return false;
    const auto value = ntohl(reinterpret_cast<const sockaddr_in*>(address)->sin_addr.s_addr);
    const auto a = value >> 24, b = (value >> 16) & 255;
    if (a == 127) return fixture;
    return a != 0 && a != 10 && a < 224 &&
        !(a == 169 && b == 254) && !(a == 172 && b >= 16 && b <= 31) &&
        !(a == 192 && (b == 168 || b == 0)) && !(a == 100 && b >= 64 && b <= 127) &&
        !(a == 198 && (b == 18 || b == 19));
}

inline bool Write(int fd, std::string_view bytes)
{
    while (!bytes.empty())
    {
        const auto sent = send(fd, bytes.data(), bytes.size(), MSG_NOSIGNAL);
        if (sent <= 0) return false;
        bytes.remove_prefix(sent);
    }
    return true;
}

inline void Relay(int a, int b, std::stop_token stop)
{
    std::array<char, 16384> buffer;
    bool alive[2]{true, true};
    while (!stop.stop_requested() && (alive[0] || alive[1]))
    {
        pollfd sockets[]{{a, static_cast<short>(alive[0] ? POLLIN : 0), 0},
                         {b, static_cast<short>(alive[1] ? POLLIN : 0), 0}};
        if (poll(sockets, 2, 100) < 0) break;
        for (int i = 0; i < 2; ++i)
        {
            if (!alive[i] || !sockets[i].revents) continue;
            const auto count = recv(sockets[i].fd, buffer.data(), buffer.size(), 0);
            if (count <= 0)
            {
                alive[i] = false;
                shutdown(sockets[1-i].fd, SHUT_WR);
                continue;
            }
            if (!Write(sockets[1-i].fd, {buffer.data(), static_cast<std::size_t>(count)})) return;
        }
    }
}

inline sockaddr_un UnixAddress(const std::filesystem::path& path)
{
    sockaddr_un address{};
    address.sun_family = AF_UNIX;
    const auto value = path.string();
    if (value.size() >= sizeof(address.sun_path)) throw std::runtime_error("Browser socket path too long.");
    std::memcpy(address.sun_path, value.c_str(), value.size()+1);
    return address;
}

// This is a transport relay. HTTPS CONNECT carries Chromium's own TLS bytes
// unchanged; ordinary HTTP forwards Chromium's own request and response.
class RelayServer {
public:
    RelayServer(const std::filesystem::path& path, const Origin& origin, bool fixture)
        : origin_(origin), listener_(socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0))
    {
        addrinfo hints{};
        hints.ai_family = AF_INET;
        hints.ai_socktype = SOCK_STREAM;
        addrinfo* addresses{};
        if (getaddrinfo(origin.host.c_str(), origin.port.c_str(), &hints, &addresses) != 0) return;
        std::unique_ptr<addrinfo, decltype(&freeaddrinfo)> owned(addresses, freeaddrinfo);
        for (auto* item = addresses; item; item = item->ai_next)
        {
            if (!Allowed(item->ai_addr, fixture)) { restricted_ = true; return; }
            if (!usable_) { std::memcpy(&destination_, item->ai_addr, sizeof(destination_)); usable_ = true; }
        }
        if (!usable_) return;
        auto address = UnixAddress(path);
        if (listener_.fd < 0 || bind(listener_.fd, reinterpret_cast<sockaddr*>(&address), sizeof(address)) ||
            listen(listener_.fd, 16)) { usable_ = false; return; }
        worker_ = std::jthread([this](std::stop_token stop) {
            std::vector<std::jthread> connections;
            while (!stop.stop_requested())
            {
                pollfd ready{listener_.fd, POLLIN, 0};
                if (poll(&ready, 1, 100) <= 0) continue;
                const int fd = accept4(listener_.fd, nullptr, nullptr, SOCK_CLOEXEC);
                if (fd < 0) continue;
                if (connections.size() >= 32) { close(fd); continue; }
                connections.emplace_back([this, fd](std::stop_token token) { Handle(fd, token); });
            }
            for (auto& connection : connections) connection.request_stop();
        });
    }

    bool Ready() const { return usable_ && !restricted_; }
    bool Restricted() const { return restricted_; }

private:
    void Handle(int fd, std::stop_token stop)
    {
        Socket client(fd);
        timeval timeout{1,0};
        setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
        setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof(timeout));
        std::string header;
        char byte{};
        while (!stop.stop_requested() && header.size() < 16384)
        {
            if (recv(fd, &byte, 1, 0) != 1) return;
            header += byte;
            if (header.ends_with("\r\n\r\n")) break;
        }
        if (!header.ends_with("\r\n\r\n")) return;
        const auto end = header.find("\r\n");
        const auto line = header.substr(0, end);
        const auto first = line.find(' '), second = line.find(' ', first+1);
        if (first == std::string::npos || second == std::string::npos) return;
        const auto method = line.substr(0, first), target = line.substr(first+1, second-first-1);
        const bool tunnel = method == "CONNECT" && origin_.scheme == "https" && target == origin_.Authority();
        if (!tunnel)
        {
            auto parsed = ParseOrigin(target);
            if (method != "GET" || origin_.scheme != "http" || !parsed || parsed->Base() != origin_.Base())
            {
                // Deny locally by closing the bridge. Never manufacture an
                // HTTP response that could be mistaken for an origin status.
                return;
            }
            auto path = target.substr(target.find("://")+3);
            const auto slash = path.find_first_of("/?");
            path = slash == std::string::npos ? "/" : path.substr(slash);
            if (path.starts_with("?")) path = "/" + path;
            header.replace(first+1, target.size(), path);
        }
        Socket upstream(socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0));
        if (upstream.fd < 0) return;
        if (connect(upstream.fd, reinterpret_cast<sockaddr*>(&destination_), sizeof(destination_)) != 0)
        {
            if (errno != EINPROGRESS) return;
            pollfd ready{upstream.fd, POLLOUT, 0};
            while (!stop.stop_requested() && poll(&ready, 1, 100) == 0) {}
            int error{}; socklen_t size=sizeof(error);
            if (stop.stop_requested() || getsockopt(upstream.fd, SOL_SOCKET, SO_ERROR, &error, &size) || error) return;
        }
        fcntl(upstream.fd, F_SETFL, 0);
        setsockopt(upstream.fd, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof(timeout));
        if (!Write(tunnel ? fd : upstream.fd, tunnel ? "HTTP/1.1 200 Connection established\r\n\r\n" : header)) return;
        Relay(fd, upstream.fd, stop);
    }
    Origin origin_;
    Socket listener_;
    sockaddr_in destination_{};
    bool usable_{};
    bool restricted_{};
    std::jthread worker_;
};

// Chromium sees only loopback in its network namespace. This endpoint bridges
// to the parent process over a private UNIX socket without terminating TLS.
class LocalProxy {
public:
    explicit LocalProxy(std::filesystem::path path) : listener_(socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0))
    {
        ifreq interface{};
        std::strcpy(interface.ifr_name, "lo");
        if (listener_.fd < 0 || ioctl(listener_.fd, SIOCGIFFLAGS, &interface)) return;
        interface.ifr_flags |= IFF_UP;
        if (ioctl(listener_.fd, SIOCSIFFLAGS, &interface)) return;
        sockaddr_in local{};
        local.sin_family = AF_INET;
        local.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        socklen_t length = sizeof(local);
        if (bind(listener_.fd, reinterpret_cast<sockaddr*>(&local), sizeof(local)) ||
            listen(listener_.fd, 16) || getsockname(listener_.fd, reinterpret_cast<sockaddr*>(&local), &length)) return;
        port_ = ntohs(local.sin_port);
        worker_ = std::jthread([this, path=std::move(path)](std::stop_token stop) {
            std::vector<std::jthread> connections;
            while (!stop.stop_requested())
            {
                pollfd ready{listener_.fd, POLLIN, 0};
                if (poll(&ready, 1, 100) <= 0) continue;
                int fd = accept4(listener_.fd, nullptr, nullptr, SOCK_CLOEXEC);
                if (fd < 0) continue;
                if (connections.size() >= 32) { close(fd); continue; }
                connections.emplace_back([fd, path](std::stop_token token) {
                    Socket browser(fd), parent(socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0));
                    const auto address = UnixAddress(path);
                    if (parent.fd >= 0 && connect(parent.fd, reinterpret_cast<const sockaddr*>(&address), sizeof(address)) == 0)
                    {
                        timeval timeout{1,0};
                        setsockopt(browser.fd, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof(timeout));
                        setsockopt(parent.fd, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof(timeout));
                        Relay(browser.fd, parent.fd, token);
                    }
                });
            }
            for (auto& connection : connections) connection.request_stop();
        });
    }
    unsigned Port() const { return port_; }
private:
    Socket listener_;
    unsigned port_{};
    std::jthread worker_;
};
}
#endif
