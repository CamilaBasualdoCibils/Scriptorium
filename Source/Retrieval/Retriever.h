#pragma once

#include "PageReadiness.h"
#include "RetrievalOptions.h"
#include "Interactions/HumanInteractionManager.h"

#include <chrono>
#include <functional>
#include <optional>
#include <stdexcept>
#include <stop_token>
#include <string>
#include <string_view>
#include <system_error>
#include <variant>
#include <vector>
#include <utility>

namespace Scriptorium {

using Headers = std::vector<std::pair<std::string, std::string>>;
enum class RetrievalCode {
    InvalidRequest, UnsupportedCapability, Unavailable, DnsFailure, ConnectionFailure, TlsFailure,
    Timeout, Cancelled, AuthenticationRequired, AccessDenied, RateLimited, VerificationRequired,
    NotFound, UnexpectedHttpStatus, ResponseTooLarge, InvalidResponse, RequestBudgetExceeded, JavaScriptRequired, RedirectLimitExceeded, RedirectLoop, RedirectDenied
};


struct RetrieverError {
    RetrievalCode code;
    std::string message;
    std::optional<long> status;
    std::optional<std::chrono::seconds> retryAfter;
    std::error_code underlying;
    // HTTP attempts sent by cURL; admitted network requests for Chromium.
    // An admitted request may fail before transmission.
    unsigned requestsUsed{};
    std::optional<std::string> redirectTarget;
    std::size_t responseBytes{};
};

// Carries a typed provider-level retrieval failure through asynchronous discovery.
class RetrieverFailure : public std::runtime_error {
public:
    explicit RetrieverFailure(RetrieverError error)
        : std::runtime_error(error.message), error_(std::move(error)) {}
    const RetrieverError& Error() const noexcept { return error_; }
private:
    RetrieverError error_;
};

std::string_view RetrievalCodeName(RetrievalCode code);

struct RetrieverResponse;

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
    // Provider classification: inspect the raw response, then each rendered
    // snapshot when supported. A returned error terminates retrieval; no error
    // permits the independent readiness policy to continue.
    std::function<std::optional<RetrieverError>(const RetrieverResponse&)> inspectDocument;
    std::optional<PageReadinessPolicy> readiness;
    std::optional<InteractionScope> interactionScope;
    std::function<void(std::chrono::milliseconds)> onHumanWait;
    bool requireRenderedDom{};
    unsigned maxAttempts{1};
    unsigned maxRedirects{3};
    std::chrono::milliseconds requestInterval{};
    std::chrono::milliseconds connectTimeout{};
    std::function<bool(std::string_view)> allowRedirect;
    bool documentOnly{};
};

struct RetrieverResponse {
    long status{};
    Headers headers;
    std::string body;
    std::string effectiveUrl;
    std::chrono::milliseconds elapsed{};
    std::optional<std::string> renderedHtml;
    unsigned requestsUsed{1};
};

using RetrieverResult = std::variant<RetrieverResponse, RetrieverError>;
using Retrieve = std::function<RetrieverResult(const RetrieverRequest&)>;

class IRetriever {
public:
    virtual ~IRetriever() = default;
    virtual RetrieverResult Retrieve(const RetrieverRequest&) const = 0;
};

struct RetrievalRequirements {
    bool http{true};
    bool authenticatedHttp{};
    bool javascript{};
    bool renderedDom{};
    bool sessions{};
    bool pageReadiness{};
    bool documentOnly{};
    bool ordinaryHttpIdentity{};
};

struct RetrieverDescriptor {
    std::string_view id;
    std::string_view name;
    bool available;
    bool http;
    bool sessions;
    std::string_view category{"HTTP"};
    bool authenticatedHttp{};
    bool javascript{};
    bool renderedDom{};
    bool pageReadiness{};
    bool documentOnly{};
    bool ordinaryHttpIdentity{};

    constexpr bool Supports(const RetrievalRequirements& required) const
    {
        return (!required.http || http) && (!required.authenticatedHttp || authenticatedHttp) &&
            (!required.javascript || javascript) && (!required.renderedDom || renderedDom) &&
            (!required.sessions || sessions) && (!required.pageReadiness || pageReadiness) &&
            (!required.documentOnly || documentOnly) && (!required.ordinaryHttpIdentity || ordinaryHttpIdentity);
    }
};

const std::vector<RetrieverDescriptor>& Retrievers();
const RetrieverDescriptor* FindRetriever(std::string_view id);
bool RetrieverAvailable(std::string_view id);
Retrieve MakeRetriever(std::string_view id);
Retrieve ConfigureRetriever(Retrieve retrieve, std::string_view id, const RetrievalOptions& options,
                            const RetrieverOptions& transports);
RetrieverResult RetrieveRestrictedDocument(const Retrieve& retrieve, const RetrieverRequest& request);
Retrieve MakeCurlBackend(bool impersonate, bool allowLoopbackFixtures);
Retrieve MakeCurlImpersonateRetriever(bool allowLoopbackFixtures = false);
Retrieve MakeCurlRetriever(bool allowLoopbackFixtures = false);
RetrieverResult MapHttpResponse(RetrieverResponse response, bool revalidate);
std::string EncodeQuery(std::string_view text);

} // namespace Scriptorium
