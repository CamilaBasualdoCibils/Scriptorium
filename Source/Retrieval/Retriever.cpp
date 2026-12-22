#include "Retriever.h"
#include "RetrievalLogging.h"
#include "RetrieverWire.h"
#ifndef SCRIPTORIUM_IMPERSONATE_HELPER
#include "Chromium/ChromiumRetriever.hpp"
#endif

#include <algorithm>
#include <charconv>
#include <cctype>
#include <ctime>
#include <iomanip>
#include <sstream>
#include <locale>

namespace Scriptorium {

std::string_view RetrievalCodeName(RetrievalCode code)
{
    switch (code)
    {
        case RetrievalCode::InvalidRequest: return "invalid_request";
        case RetrievalCode::UnsupportedCapability: return "unsupported_capability";
        case RetrievalCode::Unavailable: return "unavailable";
        case RetrievalCode::DnsFailure: return "dns_failure";
        case RetrievalCode::ConnectionFailure: return "connection_failure";
        case RetrievalCode::TlsFailure: return "tls_failure";
        case RetrievalCode::Timeout: return "timeout";
        case RetrievalCode::Cancelled: return "cancelled";
        case RetrievalCode::AuthenticationRequired: return "authentication_required";
        case RetrievalCode::AccessDenied: return "access_denied";
        case RetrievalCode::RateLimited: return "rate_limited";
        case RetrievalCode::JavaScriptRequired: return "javascript_required";
        case RetrievalCode::VerificationRequired: return "verification_required";
        case RetrievalCode::NotFound: return "not_found";
        case RetrievalCode::UnexpectedHttpStatus: return "unexpected_http_status";
        case RetrievalCode::ResponseTooLarge: return "response_too_large";
        case RetrievalCode::InvalidResponse: return "invalid_response";
        case RetrievalCode::RequestBudgetExceeded: return "request_budget_exceeded";
        case RetrievalCode::RedirectLimitExceeded: return "redirect_limit_exceeded";
        case RetrievalCode::RedirectLoop: return "redirect_loop";
        case RetrievalCode::RedirectDenied: return "redirect_denied";
    }
    return "unknown";
}

const std::vector<RetrieverDescriptor>& Retrievers()
{
    static const std::vector<RetrieverDescriptor> types{
        {"curl", "cURL", true, true, false, "HTTP", true, false, false, false, true, true},
        {"curl-impersonate", "cURL Impersonate", ImpersonateHelperAvailable(), true, false, "HTTP", true, false, false, false, true, false},
#ifndef SCRIPTORIUM_IMPERSONATE_HELPER
        {"chromium", "Chromium", ChromiumAvailable(), true, false, "Browser", false, true, true, true, true, false},
#endif
    };
    return types;
}

const RetrieverDescriptor* FindRetriever(std::string_view id)
{
    const auto& types = Retrievers();
    const auto found = std::ranges::find(types, id, &RetrieverDescriptor::id);
    return found == types.end() ? nullptr : &*found;
}

bool RetrieverAvailable(std::string_view id)
{
    const auto* retriever = FindRetriever(id);
    return retriever && retriever->available;
}

Retrieve MakeRetriever(std::string_view id)
{
#ifndef SCRIPTORIUM_IMPERSONATE_HELPER
    if (id == "chromium")
        return [browser = ChromiumRetriever()](const RetrieverRequest& request) {
            const Retrieve execute = [&browser](const RetrieverRequest& hop) { return browser.Retrieve(hop); };
            return request.documentOnly ? RetrieveRestrictedDocument(execute, request) : execute(request);
        };
#endif
    if (id == "curl") return MakeCurlRetriever();
    if (id == "curl-impersonate") return MakeCurlImpersonateRetriever();
    return [](const RetrieverRequest&) -> RetrieverResult {
        return RetrieverError{RetrievalCode::Unavailable, "Selected retriever is unavailable."};
    };
}

Retrieve ConfigureRetriever(Retrieve retrieve, std::string_view id, const RetrievalOptions& options,
                            const RetrieverOptions& transports)
{
    const bool browser = id == "chromium";
    const auto connection = id == "curl-impersonate" ? transports.impersonate : transports.curl;
    return [retrieve = std::move(retrieve), id = std::string(id), browser, options, connection](const RetrieverRequest& input) {
        auto request = input;
        if (options.timeoutMs || !browser || request.documentOnly) request.deadline = std::min(request.deadline, std::chrono::steady_clock::now() +
            std::chrono::milliseconds(options.timeoutMs.value_or(15000)));
        if (options.maxHTTPRequests || !browser || request.documentOnly)
            request.maxRequests = std::min(request.maxRequests, options.maxHTTPRequests.value_or(4));
        if (options.maxResponseMiB || !browser || request.documentOnly) request.maxBytes = std::min(request.maxBytes,
            std::size_t(options.maxResponseMiB.value_or(4)) * 1024 * 1024);
        request.requestInterval = std::max(request.requestInterval,
            std::chrono::milliseconds(options.requestIntervalMs.value_or(2000)));
        if (!browser || request.documentOnly)
        {
            request.maxAttempts = options.maxAttempts.value_or(1);
            request.maxRedirects = std::min(request.maxRedirects, options.maxRedirects.value_or(3));
        }
        if (!browser)
            request.connectTimeout = std::chrono::milliseconds(connection.connectTimeoutMs.value_or(5000));
        const auto overrideText = [](std::optional<unsigned> value) {
            return value ? std::to_string(*value) : std::string("inherited");
        };
        spdlog::debug("Source retrieval overrides for {} (maxRequests={}, maxAttempts={}, maxRedirects={}, "
                      "timeoutMs={}, intervalMs={}, maxResponseMiB={}, connectTimeoutMs={})",
                      id, overrideText(options.maxHTTPRequests), overrideText(options.maxAttempts),
                      overrideText(options.maxRedirects), overrideText(options.timeoutMs),
                      overrideText(options.requestIntervalMs), overrideText(options.maxResponseMiB),
                      browser ? std::string("not applicable") : overrideText(connection.connectTimeoutMs));
        LogRetrievalConfiguration(id, request);
        return retrieve(request);
    };
}

std::string EncodeQuery(std::string_view text)
{
    constexpr char digits[] = "0123456789ABCDEF";
    std::string encoded;
    for (unsigned char c : text)
    {
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
            c == '-' || c == '_' || c == '.' || c == '~') encoded += c;
        else
        {
            encoded += '%';
            encoded += digits[c >> 4];
            encoded += digits[c & 15];
        }
    }
    return encoded;
}

RetrieverResult MapHttpResponse(RetrieverResponse response, bool revalidate)
{
    if ((response.status >= 200 && response.status < 300) || (response.status == 304 && revalidate))
        return response;
    if (response.status < 100 || response.status > 599)
    {
        RetrieverError error{RetrievalCode::InvalidResponse, "No valid upstream HTTP status received."};
        error.requestsUsed = response.requestsUsed;
        error.responseBytes = response.body.size();
        return error;
    }
    auto code = RetrievalCode::UnexpectedHttpStatus;
    switch (response.status)
    {
        case 401: code = RetrievalCode::AuthenticationRequired; break;
        case 403: code = RetrievalCode::AccessDenied; break;
        case 404: code = RetrievalCode::NotFound; break;
        case 429: code = RetrievalCode::RateLimited; break;
        default: break;
    }
    RetrieverError error{code, "Upstream HTTP " + std::to_string(response.status) + ".", response.status};
    error.requestsUsed = response.requestsUsed;
    error.responseBytes = response.body.size();
    for (const auto& [name, value] : response.headers)
        if (name == "retry-after")
        {
            unsigned seconds{};
            const auto parsed = std::from_chars(value.data(), value.data() + value.size(), seconds);
            if (parsed.ec == std::errc{} && parsed.ptr == value.data() + value.size())
                error.retryAfter = std::chrono::seconds(seconds);
            else
            {
                std::istringstream date(value);
                date.imbue(std::locale::classic());
                std::tm utc{};
                if (date >> std::get_time(&utc, "%a, %d %b %Y %H:%M:%S GMT"))
                {
                    const auto remaining = std::difftime(timegm(&utc), std::time(nullptr));
                    if (remaining <= 86400 * 365)
                        error.retryAfter = std::chrono::seconds(static_cast<long>(std::max(0.0, remaining)));
                }
            }
        }
    return error;
}

} // namespace Scriptorium
