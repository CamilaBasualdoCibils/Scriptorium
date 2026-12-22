#include "Retriever.h"
#include "DomainPolicy.h"
#include "RetrieverWire.h"
#include "RetrievalLogging.h"

#include <curl/curl.h>
#include <spdlog/spdlog.h>
#include <arpa/inet.h>
#include <sys/socket.h>
#include <algorithm>
#include <cctype>
#include <memory>
#include <mutex>
#include <unordered_set>
#include <condition_variable>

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
    std::size_t bodyBytes{};
};

bool PublicIpv4(std::uint32_t value)
{
    const auto a = value >> 24;
    const auto b = (value >> 16) & 255;
    return a != 0 && a != 10 && a != 127 && a < 224 && !(a == 100 && b >= 64 && b <= 127) &&
        !(a == 192 && b == 0) && !(a == 198 && b == 51 && ((value >> 8) & 255) == 100) &&
        !(a == 203 && b == 0 && ((value >> 8) & 255) == 113) &&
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
    if (length > state.request.maxBytes - state.bodyBytes)
    {
        state.oversized = true;
        return 0;
    }
    state.bodyBytes += length;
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

std::string UrlPart(const std::string& url, CURLUPart requested)
{
    const std::unique_ptr<CURLU, decltype(&curl_url_cleanup)> parsed(curl_url(), curl_url_cleanup);
    if (!parsed || curl_url_set(parsed.get(), CURLUPART_URL, url.c_str(), CURLU_DISALLOW_USER) != CURLUE_OK) return {};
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
    if (host.ends_with('.')) return {};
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
    if (request.requireRenderedDom)
        return RetrieverError{RetrievalCode::JavaScriptRequired, "This operation requires browser-rendered HTML."};
    if (request.readiness)
        return RetrieverError{RetrievalCode::UnsupportedCapability, "HTTP retrieval cannot satisfy browser readiness rules."};
    static const auto initialized = curl_global_init(CURL_GLOBAL_DEFAULT);
    if (initialized != CURLE_OK) return RetrieverError{RetrievalCode::Unavailable, "cURL initialization failed."};
    if (request.cancellation.stop_requested()) return RetrieverError{RetrievalCode::Cancelled, "Retrieval cancelled."};
    if (request.deadline <= Clock::now()) return RetrieverError{RetrievalCode::Timeout, "Retrieval deadline expired."};
    if (!request.maxRequests || !request.maxAttempts) return RetrieverError{RetrievalCode::RequestBudgetExceeded, "Request budget exhausted."};
    const auto host = UrlPart(request.url, CURLUPART_HOST);
    if (host.empty() || request.url.size() > 8192 || request.url.find('\0') != std::string::npos ||
        (request.method != "GET" && request.method != "POST") || !request.maxBytes ||
        request.maxBytes > 16 * 1024 * 1024 || request.body.size() > 1024 * 1024 ||
        (request.method == "GET" && !request.body.empty()))
        return RetrieverError{RetrievalCode::InvalidRequest, "Invalid retrieval request."};
    for (const auto& [name, value] : request.headers)
        if (!SafeHeader(name, value)) return RetrieverError{RetrievalCode::InvalidRequest, "Invalid request header."};
    DomainPolicy::Lease lease(host, fixture, request.requestInterval);
    if (!lease) return RetrieverError{RetrievalCode::RateLimited, "Domain retrieval is busy or rate limited."};
#ifndef SCRIPTORIUM_IMPERSONATE_HELPER
    if (impersonate)
    {
        if (request.allowRedirect)
            return RetrieverError{RetrievalCode::UnsupportedCapability, "This helper cannot execute a caller-defined redirect policy."};
        auto result = RetrieveWithImpersonateHelper(request, fixture);
        const auto used = std::visit([](const auto& outcome) { return outcome.requestsUsed; }, result);
        if (used > 1) lease.Backoff(std::max(request.requestInterval, std::chrono::milliseconds(fixture ? 0 : 2000)));
        if (const auto* error = std::get_if<RetrieverError>(&result); error && error->retryAfter)
        {
            lease.Backoff(*error->retryAfter);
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
    if (request.connectTimeout.count() > 0)
        curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT_MS, static_cast<long>(request.connectTimeout.count()));
    curl_easy_setopt(curl, CURLOPT_FRESH_CONNECT, 1L);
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
    unsigned requests = 0, sent = 0, redirects = 0, attempts = 1;
    std::unordered_set<std::string> visited{url};
    std::optional<long> redirectStatus;
    const auto failed = [&](RetrievalCode code, const char* message, std::optional<long> status = std::nullopt) {
        RetrieverError error{code, message, status};
        error.requestsUsed = sent;
        error.responseBytes = transfer.bodyBytes;
        return error;
    };
    while (true)
    {
        if (request.cancellation.stop_requested() || (requests && !lease.Pace(request.deadline, request.cancellation)))
        {
            if (request.cancellation.stop_requested())
                return failed(RetrievalCode::Cancelled, "Retrieval cancelled.", redirectStatus);
            return failed(RetrievalCode::Timeout, "Retrieval deadline expired during request pacing.", redirectStatus);
        }
        if (Clock::now() >= request.deadline)
            return failed(RetrievalCode::Timeout, "Retrieval deadline expired.", redirectStatus);
        curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
        curl_easy_setopt(curl, CURLOPT_TIMEOUT_MS, static_cast<long>(std::max<long long>(1,
            std::chrono::duration_cast<std::chrono::milliseconds>(request.deadline - Clock::now()).count())));
        transfer.response.status = 0;
        transfer.response.body.clear();
        transfer.response.headers.clear();
        ++requests;
        LogRetrievalConfiguration(impersonate ? "cURL Impersonate" : "cURL", request, url);
        spdlog::info("{} {} {} (request {}/{}, redirects {}, attempt {})",
                     impersonate ? "cURL Impersonate" : "cURL", request.method, RetrievalLogUrl(url),
                     requests, request.maxRequests, redirects, attempts);
        result = curl_easy_perform(curl);
        long requestSize = 0;
        curl_easy_getinfo(curl, CURLINFO_REQUEST_SIZE, &requestSize);
        if (requestSize > 0) ++sent;
        if (result != CURLE_OK)
        {
            const bool transient = result == CURLE_COULDNT_CONNECT || result == CURLE_RECV_ERROR ||
                                   result == CURLE_SEND_ERROR || result == CURLE_GOT_NOTHING;
            if (transient && !transfer.restricted && request.method == "GET" && attempts < request.maxAttempts &&
                !request.cancellation.stop_requested())
            {
                if (requests >= request.maxRequests)
                    return failed(RetrievalCode::RequestBudgetExceeded, "HTTP request budget exhausted before retry.");
                ++attempts;
                continue;
            }
            break;
        }
        curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &transfer.response.status);
        const auto status = transfer.response.status;
        if ((status == 502 || status == 503 || status == 504) && request.method == "GET" &&
            attempts < request.maxAttempts && std::ranges::none_of(transfer.response.headers,
                [](const auto& header) { return header.first == "retry-after"; }))
        {
            if (requests >= request.maxRequests)
                return failed(RetrievalCode::RequestBudgetExceeded, "HTTP request budget exhausted before retry.", status);
            ++attempts;
            continue;
        }
        if (status != 301 && status != 302 && status != 303 && status != 307 && status != 308) break;
        redirectStatus = status;
        char* redirect = nullptr;
        curl_easy_getinfo(curl, CURLINFO_REDIRECT_URL, &redirect);
        const std::string target = redirect ? redirect : "";
        const auto locations = std::ranges::count_if(transfer.response.headers,
            [](const auto& header) { return header.first == "location" && !header.second.empty(); });
#ifndef SCRIPTORIUM_IMPERSONATE_HELPER
        spdlog::debug("cURL received HTTP {} redirect (requests {}, redirects {}, remaining HTTP budget {})",
                      status, requests, redirects, request.maxRequests - requests);
#endif
        const bool invalidLocation = std::ranges::any_of(transfer.response.headers, [](const auto& header) {
            return header.first == "location" && std::ranges::any_of(header.second,
                [](unsigned char byte) { return byte <= 32 || byte == 127 || byte == '\\'; });
        });
        if (target.empty() || target.size() > 8192 || locations != 1 || invalidLocation)
            return failed(RetrievalCode::InvalidResponse, "Redirect has a missing or invalid Location.", status);
        const bool allowed = !request.allowRedirect || request.allowRedirect(target);
        if (request.method != "GET" || UrlPart(target, CURLUPART_HOST) != host ||
            UrlPart(target, CURLUPART_PORT) != UrlPart(url, CURLUPART_PORT) ||
            UrlPart(target, CURLUPART_SCHEME) != UrlPart(url, CURLUPART_SCHEME) || !allowed)
            return failed(RetrievalCode::RedirectDenied, "Redirect target is outside the approved navigation policy.", status);
        if (visited.contains(target)) return failed(RetrievalCode::RedirectLoop, "Redirect loop detected.", status);
        if (requests >= request.maxRequests)
        {
            auto error = failed(RetrievalCode::RequestBudgetExceeded, "HTTP request budget exhausted before redirect.", status);
            if (request.documentOnly) error.redirectTarget = target;
            return error;
        }
        if (redirects >= request.maxRedirects)
            return failed(RetrievalCode::RedirectLimitExceeded, "Redirect limit reached.", status);
        visited.insert(target);
        ++redirects;
        url = target;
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
        return failed(code, "cURL retrieval failed.", redirectStatus);
    }
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &transfer.response.status);
    transfer.response.effectiveUrl = url;
    transfer.response.requestsUsed = sent;
    transfer.response.elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - started);
    auto mapped = MapHttpResponse(std::move(transfer.response), request.revalidate);
    if (const auto* error = std::get_if<RetrieverError>(&mapped); error && error->retryAfter)
    {
        lease.Backoff(*error->retryAfter);
    }
    if (auto* error = std::get_if<RetrieverError>(&mapped)) error->requestsUsed = sent;
    return mapped;
}

} // namespace

// Isolated document executors return a proposed redirect before sending it.
// Keep provider callbacks in the parent process and share one logical budget.
RetrieverResult RetrieveRestrictedDocument(const Retrieve& retrieve, const RetrieverRequest& request)
{
    if (!request.maxRequests || !request.maxBytes)
        return RetrieverError{RetrievalCode::RequestBudgetExceeded, "Document retrieval budget exhausted."};
    LogRetrievalConfiguration("Isolated document operation", request);
    auto hop = request;
    hop.allowRedirect = {};
    hop.maxRequests = 1;
    hop.maxAttempts = 1;
    hop.maxRedirects = 0;
    std::unordered_set<std::string> visited{hop.url};
    unsigned sent = 0, issued = 0, redirects = 0, attempts = 1;
    std::size_t bytes = 0;
    for (;;)
    {
        ++issued;
        spdlog::info("Isolated document navigation {}/{} ({} redirects, attempt {}/{}, remaining logical request budget {}, per-navigation request cap {})",
                     issued, request.maxRequests, redirects, attempts, request.maxAttempts,
                     request.maxRequests - issued, hop.maxRequests);
        LogRetrievalConfiguration("Isolated document navigation", hop);
        auto result = retrieve(hop);
        if (auto* response = std::get_if<RetrieverResponse>(&result))
        {
            response->requestsUsed += sent;
            return result;
        }
        auto error = std::get<RetrieverError>(std::move(result));
        const auto hopSent = error.requestsUsed;
        sent += hopSent;
        bytes += error.responseBytes;
        error.requestsUsed = sent;
        const auto target = std::exchange(error.redirectTarget, std::nullopt);
        if (target)
        {
            if (!hopSent || !error.status || *error.status < 300 || *error.status >= 400)
                return RetrieverError{RetrievalCode::InvalidResponse, "Invalid isolated redirect response."};
            if (!request.allowRedirect || !request.allowRedirect(*target) ||
                UrlPart(*target, CURLUPART_HOST) != UrlPart(request.url, CURLUPART_HOST) ||
                UrlPart(*target, CURLUPART_PORT) != UrlPart(request.url, CURLUPART_PORT) ||
                UrlPart(*target, CURLUPART_SCHEME) != UrlPart(request.url, CURLUPART_SCHEME))
            {
                error.code = RetrievalCode::RedirectDenied;
                error.message = "Redirect target is outside the approved navigation policy.";
                return error;
            }
            if (visited.contains(*target))
            {
                error.code = RetrievalCode::RedirectLoop;
                error.message = "Redirect loop detected.";
                return error;
            }
            if (redirects >= request.maxRedirects && issued < request.maxRequests)
            {
                error.code = RetrievalCode::RedirectLimitExceeded;
                error.message = "Redirect limit reached.";
                return error;
            }
        }
        else
        {
            const bool transient = error.code == RetrievalCode::ConnectionFailure ||
                (error.code == RetrievalCode::UnexpectedHttpStatus && (error.status == 502 ||
                  error.status == 503 || error.status == 504));
            if (!transient || error.retryAfter || request.method != "GET" || attempts >= request.maxAttempts)
                return error;
        }
        if (issued >= request.maxRequests)
        {
            error.code = RetrievalCode::RequestBudgetExceeded;
            error.message = "Document HTTP request budget exhausted.";
            return error;
        }
        if (bytes >= request.maxBytes)
        {
            error.code = RetrievalCode::ResponseTooLarge;
            error.message = "Response budget exhausted.";
            return error;
        }
        const auto next = Clock::now() + std::max(request.requestInterval, std::chrono::milliseconds(2000));
        std::mutex mutex;
        std::unique_lock lock(mutex);
        std::condition_variable_any timer;
        timer.wait_until(lock, request.cancellation, std::min(next, request.deadline), [] { return false; });
        if (request.cancellation.stop_requested() || Clock::now() >= request.deadline)
        {
            error.code = request.cancellation.stop_requested() ? RetrievalCode::Cancelled : RetrievalCode::Timeout;
            error.message = "Document retrieval stopped while waiting for the next request.";
            return error;
        }
        if (target)
        {
            visited.insert(*target);
            ++redirects;
            hop.url = *target;
        }
        else ++attempts;
        hop.maxBytes = request.maxBytes - bytes;
    }
}

Retrieve MakeCurlBackend(bool impersonate, bool fixture)
{
    return [impersonate, fixture](const RetrieverRequest& request) -> RetrieverResult {
        auto result = impersonate && request.documentOnly && request.allowRedirect
            ? RetrieveRestrictedDocument([&](const RetrieverRequest& hop) { return Execute(hop, fixture, impersonate); }, request)
            : Execute(request, fixture, impersonate);
        if (auto* response = std::get_if<RetrieverResponse>(&result); response && request.inspectDocument)
        {
            if (auto failure = request.inspectDocument(*response)) return *failure;
        }
        return result;
    };
}

Retrieve MakeCurlRetriever(bool fixture)
{
    return MakeCurlBackend(false, fixture);
}

} // namespace Scriptorium
