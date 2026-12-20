#pragma once

#include <chrono>
#include <functional>
#include <optional>
#include <stop_token>
#include <string>
#include <string_view>
#include <system_error>
#include <variant>
#include <vector>

namespace Scriptorium {

using Headers = std::vector<std::pair<std::string, std::string>>;
enum class RetrievalCode {
    InvalidRequest, UnsupportedCapability, Unavailable, DnsFailure, ConnectionFailure, TlsFailure,
    Timeout, Cancelled, AuthenticationRequired, AccessDenied, RateLimited, VerificationRequired,
    NotFound, UnexpectedHttpStatus, ResponseTooLarge, InvalidResponse, RequestBudgetExceeded
};

struct RetrieverError {
    RetrievalCode code;
    std::string message;
    std::optional<long> status;
    std::optional<std::chrono::seconds> retryAfter;
    std::error_code underlying;
};

struct RetrieverRequest {
    std::string url;
    std::string method{"GET"};
    Headers headers;
    std::string body;
    std::chrono::steady_clock::time_point deadline;
    std::stop_token cancellation;
    std::size_t maxBytes{2 * 1024 * 1024};
    unsigned maxRequests{3};
    bool revalidate{};
};

struct RetrieverResponse {
    long status{};
    Headers headers;
    std::string body;
    std::string effectiveUrl;
    std::chrono::milliseconds elapsed{};
};

using RetrieverResult = std::variant<RetrieverResponse, RetrieverError>;
using Retrieve = std::function<RetrieverResult(const RetrieverRequest&)>;

struct RetrieverDescriptor {
    std::string_view id;
    std::string_view name;
    bool available;
    bool http;
    bool sessions;
};

const std::vector<RetrieverDescriptor>& Retrievers();
bool RetrieverAvailable(std::string_view id);
Retrieve MakeRetriever(std::string_view id);
Retrieve MakeCurlBackend(bool impersonate, bool allowLoopbackFixtures);
Retrieve MakeCurlImpersonateRetriever(bool allowLoopbackFixtures = false);
Retrieve MakeCurlRetriever(bool allowLoopbackFixtures = false);
RetrieverResult MapHttpResponse(RetrieverResponse response, bool revalidate);
std::string EncodeQuery(std::string_view text);

} // namespace Scriptorium
