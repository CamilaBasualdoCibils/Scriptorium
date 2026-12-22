#include "CatalogController.h"

#include "Interactions/HumanInteractionManager.h"

#include <spdlog/spdlog.h>

#include <charconv>

namespace Scriptorium {
namespace {

using namespace drogon;

void Send(const AdviceCallback& respond, const Json::Value& body, HttpStatusCode status = k200OK,
          std::optional<std::chrono::seconds> retryAfter = {})
{
    auto response = status == k204NoContent ? HttpResponse::newHttpResponse() : HttpResponse::newHttpJsonResponse(body);
    response->setStatusCode(status);
    response->addHeader("Cache-Control", "no-store");
    if (retryAfter) response->addHeader("Retry-After", std::to_string(retryAfter->count()));
    respond(response);
}

void Error(const AdviceCallback& respond, HttpStatusCode status, std::string message, std::string_view code, std::optional<long> upstreamStatus = {},
           std::optional<std::chrono::seconds> retryAfter = {})
{
    Json::Value body;
    body["error"] = std::move(message);
    body["code"] = std::string(code);
    if (upstreamStatus) body["upstreamStatus"] = Json::Int64(*upstreamStatus);
    if (retryAfter) body["retryAfterSeconds"] = Json::Int64(retryAfter->count());
    Send(respond, body, status, retryAfter);
}

void Execute(std::string_view name, const AdviceCallback& respond, const std::function<Json::Value()>& operation)
{
    spdlog::trace("Catalog operation started ({})", name);
    try
    {
        auto result = operation();
        spdlog::trace("Catalog operation completed ({}, found: {})", name, !result.isNull());
        if (result.isNull()) Error(respond, k404NotFound, "Story or import preview not found. Analyze the URL again if the preview expired.", "not_found");
        else Send(respond, result);
    }
    catch (const std::invalid_argument& error)
    {
        Error(respond, k400BadRequest, error.what(), "invalid_request");
    }
    catch (const RetrieverFailure& failure)
    {
        const auto& error = failure.Error();
        auto status = k502BadGateway;
        switch (error.code)
        {
            case RetrievalCode::Unavailable: status = k503ServiceUnavailable; break;
            case RetrievalCode::Timeout: status = k504GatewayTimeout; break;
            case RetrievalCode::RateLimited: status = k429TooManyRequests; break;
            case RetrievalCode::NotFound: status = k404NotFound; break;
            case RetrievalCode::AccessDenied:
            case RetrievalCode::AuthenticationRequired:
            case RetrievalCode::VerificationRequired: status = k403Forbidden; break;
            case RetrievalCode::Cancelled: status = k409Conflict; break;
            default: break;
        }
        const auto level = error.code == RetrievalCode::Cancelled || error.status.has_value()
            ? spdlog::level::debug : spdlog::level::warn;
        spdlog::log(level, "Catalog operation stopped ({}, {})", name, RetrievalCodeName(error.code));
        Error(respond, status, error.message, RetrievalCodeName(error.code), error.status, status == k429TooManyRequests ? error.retryAfter : std::nullopt);
    }
    catch (const std::exception&)
    {
        spdlog::error("Catalog operation failed ({})", name);
        Error(respond, k500InternalServerError, "The catalog operation could not be completed.", "catalog_failure");
    }
}

CatalogQuery ParseQuery(const HttpRequestPtr& request, bool library)
{
    CatalogQuery query;
    query.libraryOnly = library;
    query.text = request->getParameter("q");
    query.status = request->getParameter("status");
    const auto sort = request->getParameter("sort");
    query.titleOrder = sort == "title";
    if (query.text.size() > 256 || query.text.find('\0') != std::string::npos ||
        (!query.status.empty() && query.status != "completed" && query.status != "ongoing") ||
        (!sort.empty() && sort != "title" && sort != "recent"))
        throw std::invalid_argument("Invalid catalog filters.");
    const auto page = request->getParameter("page");
    if (!page.empty())
    {
        const auto [end, error] = std::from_chars(page.data(), page.data() + page.size(), query.page);
        if (error != std::errc{} || end != page.data() + page.size() || query.page < 1 || query.page > 100000)
            throw std::invalid_argument("Invalid catalog page.");
    }
    return query;
}

} // namespace

CatalogController::CatalogController(drogon::orm::DbClient& client, Retrieve fixture)
    : catalog_(client), imports_(client, std::move(fixture))
{
}

CatalogController::~CatalogController()
{
    imports_.Stop();
}

void CatalogController::Enqueue(std::string_view name, const AdviceCallback& respond, std::function<Json::Value()> operation)
{
    if (queued_.fetch_add(1) >= 32)
    {
        --queued_;
        spdlog::debug("Catalog queue capacity reached ({})", name);
        return Error(respond, k503ServiceUnavailable, "The catalog is busy. Try again shortly.", "busy");
    }
    databaseWorker_.runTaskInQueue([this, name, respond, operation = std::move(operation)] {
        Execute(name, respond, operation);
        --queued_;
    });
}

bool CatalogController::Handle(const HttpRequestPtr& request, const AdviceCallback& respond)
{
    const auto& path = request->path();
    constexpr std::string_view library = "/api/v1/library";
    constexpr std::string_view catalog = "/api/v1/catalog";
    constexpr std::string_view imports = "/api/v1/imports/";
    const auto method = request->method();
    const auto invalidMethod = [&] { Error(respond, k405MethodNotAllowed, "Method not allowed.", "method_not_allowed"); };

    if (path == library || path == catalog)
    {
        if (method != Get) invalidMethod();
        else
        {
            try
            {
                auto query = ParseQuery(request, path == library);
                Enqueue(path == library ? "list library" : "search catalog", respond, [this, query = std::move(query)] { return catalog_.List(query); });
            }
            catch (const std::invalid_argument& error)
            {
                Error(respond, k400BadRequest, error.what(), "invalid_request");
            }
        }
        return true;
    }
    constexpr std::string_view relationshipsSuffix = "/relationships";
    if (path.starts_with("/api/v1/catalog/") && path.ends_with(relationshipsSuffix))
    {
        const auto reference = std::string_view(path).substr(catalog.size() + 1);
        const auto id = StoryID::Parse(reference.substr(0, reference.size() - relationshipsSuffix.size()));
        if (method != Get) invalidMethod();
        else if (id) Enqueue("list relationships", respond, [this, id = *id] { return catalog_.Relationships(id).value_or(Json::Value{}); });
        else Error(respond, k400BadRequest, "Invalid StoryID.", "invalid_story_id");
        return true;
    }
    if (path.starts_with("/api/v1/library/"))
    {
        if (method != Put) invalidMethod();
        else if (const auto id = StoryID::Parse(std::string_view(path).substr(library.size() + 1)))
            Enqueue("add to library", respond, [this, id = *id] { return catalog_.AddToLibrary(id).value_or(Json::Value{}); });
        else Error(respond, k400BadRequest, "Invalid StoryID.", "invalid_story_id");
        return true;
    }
    if (!path.starts_with(imports)) return false;
    const auto action = std::string_view(path).substr(imports.size());
    if (action != "analyze" && !action.starts_with("analysis/") && !action.starts_with("previews/"))
        return false;

    const auto owner = request->getHeader("x-scriptorium-interaction-owner");
    if (!HumanInteractionManager::ValidOwner(owner))
    {
        Error(respond, k400BadRequest, "An import session is required.", "invalid_session");
        return true;
    }
    if (action == "analyze")
    {
        if (method != Post) invalidMethod();
        else
        {
            const auto body = request->body().size() <= 4096 ? request->getJsonObject() : nullptr;
            if (!body || !body->isObject() || !(*body)["url"].isString() || !(*body)["operationId"].isString() ||
                !HumanInteractionManager::ValidOwner((*body)["operationId"].asString()))
                Error(respond, k400BadRequest, "Expected an AO3 URL and an analysis operation ID.", "invalid_request");
            else
            {
                auto url = (*body)["url"].asString();
                auto operation = (*body)["operationId"].asString();
                if (!DetectAo3Work(url))
                    Error(respond, k400BadRequest, "Enter an HTTPS Archive of Our Own work or chapter URL.", "unsupported_url");
                else if (!imports_.Start(owner, operation))
                    Error(respond, k429TooManyRequests, "AO3 analysis is busy. Try again shortly.", "busy");
                else analysisWorker_.runTaskInQueue([this, respond, owner, operation, url] {
                    Execute("analyze AO3 URL", respond, [&] { return imports_.Analyze(owner, operation, url); });
                });
            }
        }
        return true;
    }

    const auto id = std::string(action.substr(action.find('/') + 1));
    if (!HumanInteractionManager::ValidOwner(id))
        Error(respond, k404NotFound, "Import operation or preview not found.", "not_found");
    else if (action.starts_with("analysis/") && method == Delete)
    {
        imports_.Cancel(owner, id);
        Send(respond, {}, k204NoContent);
    }
    else if (action.starts_with("previews/") && method == Delete)
    {
        imports_.Discard(owner, id);
        Send(respond, {}, k204NoContent);
    }
    else if (action.starts_with("previews/") && method == Post)
        Enqueue("confirm AO3 import", respond, [this, owner, id] { return imports_.Confirm(owner, id).value_or(Json::Value{}); });
    else invalidMethod();
    return true;
}

} // namespace Scriptorium
