#include "Retriever.h"
#include "RetrieverWire.h"
#ifndef SCRIPTORIUM_IMPERSONATE_HELPER
#include "Chromium/ChromiumRetriever.hpp"
#endif

#include <algorithm>
#include <charconv>
#include <cctype>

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
    }
    return "unknown";
}

const std::vector<RetrieverDescriptor>& Retrievers()
{
    static const std::vector<RetrieverDescriptor> types{
        {"curl", "cURL", true, true, false, "HTTP", true},
        {"curl-impersonate", "cURL Impersonate", ImpersonateHelperAvailable(), true, false, "HTTP", true},
#ifndef SCRIPTORIUM_IMPERSONATE_HELPER
        {"chromium", "Chromium", ChromiumAvailable(), true, false, "Browser", false, true, true, true},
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
        return [browser = ChromiumRetriever()](const RetrieverRequest& request) { return browser.Retrieve(request); };
#endif
    if (id == "curl") return MakeCurlRetriever();
    if (id == "curl-impersonate") return MakeCurlImpersonateRetriever();
    return [](const RetrieverRequest&) -> RetrieverResult {
        return RetrieverError{RetrievalCode::Unavailable, "Selected retriever is unavailable."};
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
    for (const auto& [name, value] : response.headers)
        if (name == "retry-after")
        {
            unsigned seconds{};
            const auto parsed = std::from_chars(value.data(), value.data() + value.size(), seconds);
            if (parsed.ec == std::errc{} && parsed.ptr == value.data() + value.size())
                error.retryAfter = std::chrono::seconds(seconds);
        }
    return error;
}

} // namespace Scriptorium
