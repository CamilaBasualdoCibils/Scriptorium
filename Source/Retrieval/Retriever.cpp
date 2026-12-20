#include "Retriever.h"
#include "RetrieverWire.h"

#include <algorithm>
#include <charconv>
#include <cctype>

namespace Scriptorium {

const std::vector<RetrieverDescriptor>& Retrievers()
{
    static const std::vector<RetrieverDescriptor> types{
        {"curl", "cURL", true, true, false},
        {"curl-impersonate", "cURL Impersonate", ImpersonateHelperAvailable(), ImpersonateHelperAvailable(), false},
    };
    return types;
}

bool RetrieverAvailable(std::string_view id)
{
    const auto& types = Retrievers();
    const auto found = std::ranges::find(types, id, &RetrieverDescriptor::id);
    return found != types.end() && found->available;
}

Retrieve MakeRetriever(std::string_view id)
{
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
