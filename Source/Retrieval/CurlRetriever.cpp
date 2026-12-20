#include "Retriever.h"
#include "RetrieverWire.h"

#include <curl/curl.h>
#include <arpa/inet.h>
#include <sys/socket.h>
#include <algorithm>
#include <cctype>
#include <memory>
#include <mutex>
#include <unordered_map>

namespace Scriptorium {
namespace {

using Clock = std::chrono::steady_clock;
struct Transfer {
    const RetrieverRequest& request;
    RetrieverResponse response;
    bool fixture;
    bool oversized{};
    bool restricted{};
    std::size_t headerBytes{};
};

bool PublicIpv4(std::uint32_t value)
{
    const auto a = value >> 24;
    const auto b = (value >> 16) & 255;
    return a != 0 && a != 10 && a != 127 && a < 224 &&
        !(a == 169 && b == 254) && !(a == 172 && b >= 16 && b <= 31) &&
        !(a == 192 && (b == 168 || b == 0)) && !(a == 100 && b >= 64 && b <= 127) &&
        !(a == 198 && (b == 18 || b == 19));
}

curl_socket_t OpenSocket(void* userdata, curlsocktype, curl_sockaddr* address)
{
    auto& transfer = *static_cast<Transfer*>(userdata);
    bool allowed = false;
    if (address->family == AF_INET)
    {
        const auto value = ntohl(reinterpret_cast<const sockaddr_in*>(&address->addr)->sin_addr.s_addr);
        allowed = PublicIpv4(value) || (transfer.fixture && (value >> 24) == 127);
    }
    else if (address->family == AF_INET6)
    {
        const auto& value = reinterpret_cast<const sockaddr_in6*>(&address->addr)->sin6_addr;
        // Limit external IPv6 to global unicast, excluding transition and documentation ranges.
        allowed = (value.s6_addr[0] & 0xe0) == 0x20 &&
            !(value.s6_addr[0] == 0x20 && value.s6_addr[1] == 0x02) &&
            !(value.s6_addr[0] == 0x20 && value.s6_addr[1] == 0x01 && value.s6_addr[2] <= 0x0f);
        if (transfer.fixture && IN6_IS_ADDR_LOOPBACK(&value)) allowed = true;
    }
    if (!allowed)
    {
        transfer.restricted = true;
        return CURL_SOCKET_BAD;
    }
    return socket(address->family, address->socktype, address->protocol);
}

size_t Body(char* bytes, size_t size, size_t count, void* userdata)
{
    auto& state = *static_cast<Transfer*>(userdata);
    const auto length = size * count;
    if (length > state.request.maxBytes - state.response.body.size())
    {
        state.oversized = true;
        return 0;
    }
    state.response.body.append(bytes, length);
    return length;
}

size_t Header(char* bytes, size_t size, size_t count, void* userdata)
{
    auto& state = *static_cast<Transfer*>(userdata);
    const auto length = size * count;
    state.headerBytes += length;
    if (state.headerBytes > 65536) { state.oversized = true; return 0; }
    std::string_view line(bytes, length);
    if (line.starts_with("HTTP/")) state.response.headers.clear();
    else if (const auto colon = line.find(':'); colon != std::string_view::npos)
    {
        auto name = std::string(line.substr(0, colon));
        std::ranges::transform(name, name.begin(), [](unsigned char c) { return std::tolower(c); });
        const auto first = line.find_first_not_of(" \t", colon + 1);
        const auto last = line.find_last_not_of("\r\n \t");
        state.response.headers.emplace_back(std::move(name),
            first == std::string_view::npos || last < first ? "" : std::string(line.substr(first, last - first + 1)));
    }
    return length;
}

int Progress(void* userdata, curl_off_t, curl_off_t, curl_off_t, curl_off_t)
{
    const auto& request = static_cast<Transfer*>(userdata)->request;
    return request.cancellation.stop_requested() || Clock::now() >= request.deadline;
}

struct DomainState { bool active{}; Clock::time_point next{}; };
std::mutex policyMutex;
std::unordered_map<std::string, DomainState> domains;
struct DomainLease {
    std::string host;
    ~DomainLease()
    {
        std::lock_guard lock(policyMutex);
        domains[host].active = false;
    }
};

std::string UrlPart(const std::string& url, CURLUPart requested)
{
    const std::unique_ptr<CURLU, decltype(&curl_url_cleanup)> parsed(curl_url(), curl_url_cleanup);
    if (!parsed || curl_url_set(parsed.get(), CURLUPART_URL, url.c_str(), 0) != CURLUE_OK) return {};
    auto get = [&](CURLUPart part) {
        char* value = nullptr;
        std::string result;
        if (curl_url_get(parsed.get(), part, &value, 0) == CURLUE_OK)
        {
            result = value;
            curl_free(value);
        }
        return result;
    };
    const auto scheme = get(CURLUPART_SCHEME);
    if ((scheme != "http" && scheme != "https") || !get(CURLUPART_USER).empty() ||
        !get(CURLUPART_PASSWORD).empty() || !get(CURLUPART_FRAGMENT).empty()) return {};
    auto host = get(CURLUPART_HOST);
    std::ranges::transform(host, host.begin(), [](unsigned char c) { return std::tolower(c); });
    if (host.ends_with('.')) host.pop_back();
    return requested == CURLUPART_HOST ? host : get(requested);
}

bool SafeHeader(const std::string& name, const std::string& value)
{
    if (name.empty() || name.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-") != std::string::npos ||
        std::ranges::any_of(value, [](unsigned char c) { return c < 32 || c == 127; })) return false;
    auto lower = name;
    std::ranges::transform(lower, lower.begin(), [](unsigned char c) { return std::tolower(c); });
    return lower != "host" && lower != "proxy-authorization" && lower != "connection" &&
        lower != "transfer-encoding" && lower != "content-length";
}

RetrieverResult Execute(const RetrieverRequest& request, bool fixture, bool impersonate)
{
    static const auto initialized = curl_global_init(CURL_GLOBAL_DEFAULT);
    if (initialized != CURLE_OK) return RetrieverError{RetrievalCode::Unavailable, "cURL initialization failed."};
    if (request.cancellation.stop_requested()) return RetrieverError{RetrievalCode::Cancelled, "Retrieval cancelled."};
    if (request.deadline <= Clock::now()) return RetrieverError{RetrievalCode::Timeout, "Retrieval deadline expired."};
    if (!request.maxRequests) return RetrieverError{RetrievalCode::RequestBudgetExceeded, "Request budget exhausted."};
    const auto host = UrlPart(request.url, CURLUPART_HOST);
    if (host.empty() || request.url.size() > 8192 || request.url.find('\0') != std::string::npos ||
        (request.method != "GET" && request.method != "POST") || !request.maxBytes ||
        request.maxBytes > 16 * 1024 * 1024 || request.body.size() > 1024 * 1024 ||
        (request.method == "GET" && !request.body.empty()))
        return RetrieverError{RetrievalCode::InvalidRequest, "Invalid retrieval request."};
    for (const auto& [name, value] : request.headers)
        if (!SafeHeader(name, value)) return RetrieverError{RetrievalCode::InvalidRequest, "Invalid request header."};
    {
        std::lock_guard lock(policyMutex);
        auto& state = domains[host];
        const auto now = Clock::now();
        if (state.active || now < state.next)
            return RetrieverError{RetrievalCode::RateLimited, "Domain retrieval is busy or rate limited."};
        state.active = true;
        state.next = now + (fixture ? std::chrono::seconds(0) : std::chrono::seconds(2));
    }
    DomainLease lease{host};
#ifndef SCRIPTORIUM_IMPERSONATE_HELPER
    if (impersonate)
    {
        auto result = RetrieveWithImpersonateHelper(request, fixture);
        if (const auto* error = std::get_if<RetrieverError>(&result); error && error->retryAfter)
        {
            std::lock_guard lock(policyMutex);
            domains[host].next = std::max(domains[host].next, Clock::now() + *error->retryAfter);
        }
        return result;
    }
#endif
    const std::unique_ptr<CURL, decltype(&curl_easy_cleanup)> handle(curl_easy_init(), curl_easy_cleanup);
    if (!handle) return RetrieverError{RetrievalCode::Unavailable, "Cannot allocate cURL request."};
    Transfer transfer{request, {}, fixture};
    curl_slist* raw = nullptr;
    for (const auto& [name, value] : request.headers)
    {
        auto* next = curl_slist_append(raw, (name + ": " + value).c_str());
        if (!next) { curl_slist_free_all(raw); return RetrieverError{RetrievalCode::Unavailable, "Cannot allocate HTTP headers."}; }
        raw = next;
    }
    const std::unique_ptr<curl_slist, decltype(&curl_slist_free_all)> headers(raw, curl_slist_free_all);
    auto* curl = handle.get();
#ifdef SCRIPTORIUM_IMPERSONATE_HELPER
    if (curl_easy_impersonate(curl, "chrome124", 0) != CURLE_OK)
        return RetrieverError{RetrievalCode::UnsupportedCapability, "Browser compatibility profile is unavailable."};
#endif
    curl_easy_setopt(curl, CURLOPT_URL, request.url.c_str());
    curl_easy_setopt(curl, CURLOPT_PROTOCOLS_STR, "http,https");
    // Redirects are validated manually before sending another request.
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 0L);
    curl_easy_setopt(curl, CURLOPT_PROXY, "");
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 1L);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 2L);
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers.get());
    curl_easy_setopt(curl, CURLOPT_ACCEPT_ENCODING, "");
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, Body);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &transfer);
    curl_easy_setopt(curl, CURLOPT_HEADERFUNCTION, Header);
    curl_easy_setopt(curl, CURLOPT_HEADERDATA, &transfer);
    curl_easy_setopt(curl, CURLOPT_OPENSOCKETFUNCTION, OpenSocket);
    curl_easy_setopt(curl, CURLOPT_OPENSOCKETDATA, &transfer);
    curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
    curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, Progress);
    curl_easy_setopt(curl, CURLOPT_XFERINFODATA, &transfer);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT_MS, static_cast<long>(std::max<long long>(1,
        std::chrono::duration_cast<std::chrono::milliseconds>(request.deadline - Clock::now()).count())));
    if (request.method == "POST")
    {
        curl_easy_setopt(curl, CURLOPT_POST, 1L);
        curl_easy_setopt(curl, CURLOPT_POSTFIELDS, request.body.data());
        curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE_LARGE, static_cast<curl_off_t>(request.body.size()));
    }
    const auto started = Clock::now();
    auto url = request.url;
    CURLcode result;
    unsigned requests = 0;
    while (true)
    {
        ++requests;
        result = curl_easy_perform(curl);
        if (result != CURLE_OK) break;
        curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &transfer.response.status);
        if (transfer.response.status < 300 || transfer.response.status >= 400 ||
            transfer.response.status == 304) break;
        char* redirect = nullptr;
        curl_easy_getinfo(curl, CURLINFO_REDIRECT_URL, &redirect);
        if (!redirect) break;
        const std::string target(redirect);
        // Only safe same-origin GET redirects; refuse cross-origin moves and
        // method-changing redirects rather than replaying credentials or bodies.
        if (request.method != "GET" || UrlPart(target, CURLUPART_HOST) != host ||
            UrlPart(target, CURLUPART_PORT) != UrlPart(url, CURLUPART_PORT) ||
            UrlPart(target, CURLUPART_SCHEME) != UrlPart(url, CURLUPART_SCHEME))
            return RetrieverError{RetrievalCode::AccessDenied, "Redirect target is outside the allowed origin.", transfer.response.status};
        if (requests >= request.maxRequests)
            return RetrieverError{RetrievalCode::RequestBudgetExceeded, "Redirect request budget exhausted.", transfer.response.status};
        if (request.cancellation.stop_requested()) return RetrieverError{RetrievalCode::Cancelled, "Retrieval cancelled."};
        if (Clock::now() >= request.deadline) return RetrieverError{RetrievalCode::Timeout, "Retrieval deadline expired."};
        url = target;
        transfer.response.body.clear();
        transfer.response.headers.clear();
        curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
        curl_easy_setopt(curl, CURLOPT_TIMEOUT_MS, static_cast<long>(std::max<long long>(1,
            std::chrono::duration_cast<std::chrono::milliseconds>(request.deadline - Clock::now()).count())));
    }
    if (result != CURLE_OK)
    {
        auto code = RetrievalCode::ConnectionFailure;
        if (request.cancellation.stop_requested()) code = RetrievalCode::Cancelled;
        else if (transfer.oversized) code = RetrievalCode::ResponseTooLarge;
        else if (transfer.restricted) code = RetrievalCode::AccessDenied;
        else if (result == CURLE_OPERATION_TIMEDOUT || Clock::now() >= request.deadline) code = RetrievalCode::Timeout;
        else if (result == CURLE_COULDNT_RESOLVE_HOST) code = RetrievalCode::DnsFailure;
        else if (result == CURLE_PEER_FAILED_VERIFICATION || result == CURLE_SSL_CONNECT_ERROR) code = RetrievalCode::TlsFailure;
        return RetrieverError{code, "cURL retrieval failed."};
    }
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &transfer.response.status);
    transfer.response.effectiveUrl = url;
    transfer.response.elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - started);
    auto mapped = MapHttpResponse(std::move(transfer.response), request.revalidate);
    if (const auto* error = std::get_if<RetrieverError>(&mapped); error && error->retryAfter)
    {
        std::lock_guard lock(policyMutex);
        domains[host].next = std::max(domains[host].next, Clock::now() + *error->retryAfter);
    }
    return mapped;
}

} // namespace

Retrieve MakeCurlBackend(bool impersonate, bool fixture)
{
    return [impersonate, fixture](const RetrieverRequest& request) { return Execute(request, fixture, impersonate); };
}

Retrieve MakeCurlRetriever(bool fixture)
{
    return MakeCurlBackend(false, fixture);
}

} // namespace Scriptorium
