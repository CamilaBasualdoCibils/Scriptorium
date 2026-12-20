#include "SearchController.h"

#include <charconv>
#include <algorithm>
#include <stdexcept>
#include <trantor/net/EventLoop.h>

namespace Scriptorium {
namespace {

using namespace drogon;

void Send(const AdviceCallback& respond, const Json::Value& body, HttpStatusCode status)
{
    auto response = HttpResponse::newHttpJsonResponse(body);
    response->setStatusCode(status);
    response->addHeader("Cache-Control", "no-store");
    if (status == k405MethodNotAllowed) response->addHeader("Allow", "POST");
    respond(response);
}

void Error(const AdviceCallback& respond, HttpStatusCode status, const char* message)
{
    Json::Value body;
    body["error"] = message;
    Send(respond, body, status);
}

SearchRequest Parse(const Json::Value& json)
{
    if (!json.isObject()) throw std::invalid_argument("Expected a search request object.");
    const auto criterion = [&](const char* key, std::size_t limit) -> std::string {
        if (!json.isMember(key)) return {};
        if (!json[key].isString()) throw std::invalid_argument("Search criteria must be text.");
        const auto text = json[key].asString();
        const auto first = text.find_first_not_of(" \t\r\n");
        if (text.size() > limit) throw std::invalid_argument("Search criterion is too long.");
        if (first == std::string::npos) return {};
        auto trimmed = text.substr(first, text.find_last_not_of(" \t\r\n") - first + 1);
        if (std::ranges::any_of(trimmed, [](unsigned char c) { return c < 32 || c == 127; }))
            throw std::invalid_argument("Search criteria contain control characters.");
        return trimmed;
    };
    SearchRequest request;
    request.query = criterion("query", 300);
    request.author = criterion("author", 32);
    if (request.query.empty() && request.author.empty()) throw std::invalid_argument("Enter a title or author.");
    if (json.isMember("sort") && json["sort"] != Json::Value("relevance"))
        throw std::invalid_argument("Search supports relevance order.");
    if (json.isMember("limit"))
    {
        if (!json["limit"].isUInt() || json["limit"].asUInt() < 1 || json["limit"].asUInt() > 40)
            throw std::invalid_argument("Search limit must be between 1 and 40.");
        request.limit = json["limit"].asUInt();
    }
    if (json.isMember("page"))
    {
        if (!json["page"].isUInt() || json["page"].asUInt() < 1 || json["page"].asUInt() > 25)
            throw std::invalid_argument("Search page must be between 1 and 25.");
        request.page = json["page"].asUInt();
    }
    if (json.isMember("sourceInstanceIds"))
    {
        const auto& ids = json["sourceInstanceIds"];
        if (!ids.isArray() || ids.empty() || ids.size() > 20)
            throw std::invalid_argument("Select between 1 and 20 source instances, or omit the source filter.");
        for (const auto& value : ids)
        {
            if (!value.isString()) throw std::invalid_argument("Source IDs must be decimal strings.");
            const auto id = value.asString();
            SourceInstanceId parsed{};
            const auto end = id.data() + id.size();
            const auto result = std::from_chars(id.data(), end, parsed);
            if (result.ec != std::errc{} || result.ptr != end || parsed <= 0 || id.front() == '0')
                throw std::invalid_argument("Invalid source instance ID.");
            request.sources.push_back(parsed);
        }
    }
    return request;
}

class SearchDisconnectWatch {
public:
    static std::shared_ptr<SearchDisconnectWatch> Start(const std::weak_ptr<trantor::TcpConnection>& connection)
    {
        auto watch = std::make_shared<SearchDisconnectWatch>();
        if (const auto active = connection.lock()) Poll(active->getLoop(), connection, watch);
        return watch;
    }

    std::stop_token Token() const { return cancellation_.get_token(); }

private:
    static void Poll(trantor::EventLoop* loop, std::weak_ptr<trantor::TcpConnection> connection,
                     std::weak_ptr<SearchDisconnectWatch> monitor)
    {
        loop->runAfter(0.25, [loop, connection = std::move(connection), monitor = std::move(monitor)] {
            if (const auto watch = monitor.lock())
            {
                const auto current = connection.lock();
                if (!current || !current->connected()) watch->cancellation_.request_stop();
                else Poll(loop, connection, monitor);
            }
        });
    }

    std::stop_source cancellation_;
};

Json::Value Serialize(const SearchResponse& response)
{
    Json::Value body;
    body["results"] = Json::Value(Json::arrayValue);
    for (const auto& group : response.results)
    {
        Json::Value result;
        result["transientResultId"] = group.id;
        result["provisional"] = group.provisional;
        result["publications"] = Json::Value(Json::arrayValue);
        for (const auto& hit : group.publications)
        {
            Json::Value item;
            item["providerType"] = hit.providerType;
            item["externalWorkId"] = hit.externalWorkId;
            item["canonicalUrl"] = hit.canonicalUrl;
            item["title"] = hit.title;
            if (hit.author) item["author"] = *hit.author;
            if (hit.description) item["description"] = *hit.description;
            if (hit.coverUrl) item["coverUrl"] = *hit.coverUrl;
            item["sources"] = Json::Value(Json::arrayValue);
            for (const auto& source : hit.sources)
            {
                Json::Value instance;
                instance["id"] = std::to_string(source.id);
                instance["name"] = source.name;
                item["sources"].append(std::move(instance));
            }
            const auto& metrics = hit.metrics;
            item["metrics"] = Json::Value(Json::objectValue);
            auto& stats = item["metrics"];
            if (metrics.reportedPages)
            {
                stats["reportedPages"]["count"] = metrics.reportedPages->count;
                stats["reportedPages"]["unit"] = metrics.reportedPages->unit;
            }
            if (metrics.reportedChapters) stats["reportedChapters"] = *metrics.reportedChapters;
            if (metrics.wordCount) stats["wordCount"] = *metrics.wordCount;
            if (metrics.followerCount) stats["followerCount"] = *metrics.followerCount;
            if (metrics.favoriteCount) stats["favoriteCount"] = *metrics.favoriteCount;
            if (metrics.viewCount) stats["viewCount"] = *metrics.viewCount;
            if (metrics.rating) stats["rating"] = *metrics.rating;
            if (metrics.ratingScale) stats["ratingScale"] = *metrics.ratingScale;
            if (metrics.updatedAt) stats["updatedAt"] = *metrics.updatedAt;
            if (metrics.publishedAtUtc) stats["publishedAtUtc"] = Json::Int64(*metrics.publishedAtUtc);
            result["publications"].append(std::move(item));
        }
        body["results"].append(std::move(result));
    }

    body["sourceStatuses"] = Json::Value(Json::arrayValue);
    if (response.sourceStatuses.empty()) body["message"] = "No configured source can run a search.";
    for (const auto& status : response.sourceStatuses)
    {
        Json::Value value;
        value["sourceInstanceId"] = std::to_string(status.id);
        value["sourceName"] = status.name;
        value["providerType"] = status.providerType;
        value["status"] = status.status;
        if (!status.errorCode.empty()) value["errorCode"] = status.errorCode;
        if (!status.message.empty()) value["message"] = status.message;
        body["sourceStatuses"].append(std::move(value));
    }
    if (response.nextPage) body["nextPage"] = *response.nextPage;
    return body;
}

} // namespace

SearchController::SearchController(drogon::orm::DbClient& client, ProviderSearchOperations providers)
    : sources_(client), providers_(std::move(providers))
{
}

void SearchController::Handle(const HttpRequestPtr& request, const AdviceCallback& respond) const
{
    if (request->method() != Post) return Error(respond, k405MethodNotAllowed, "Method not allowed.");
    try
    {
        const auto json = request->getJsonObject();
        if (!json) throw std::invalid_argument("Expected a JSON search request.");
        auto search = Parse(*json);
        const auto watch = SearchDisconnectWatch::Start(request->getConnectionPtr());
        search.cancellation = watch->Token();
        sources_.List([search = std::move(search), watch, respond, providers = providers_](std::optional<SourceSettingsRepository::Rows> rows) {
            if (!rows) return Error(respond, k500InternalServerError, "Could not read source settings.");
            try
            {
                RunSearch(search, ResolveSearchSources(search, *rows), providers,
                          [watch, respond](SearchResponse response) {
                              if (!watch->Token().stop_requested()) Send(respond, Serialize(response), k200OK);
                          });
            }
            catch (const std::invalid_argument& error)
            {
                Error(respond, k400BadRequest, error.what());
            }
        });
    }
    catch (const std::invalid_argument& error)
    {
        Error(respond, k400BadRequest, error.what());
    }
}

} // namespace Scriptorium
