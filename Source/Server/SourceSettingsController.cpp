#include "SourceSettingsController.h"
#include "Settings/RetrievalSettingsJson.h"
#include "Discovery/Search.h"

#include "Providers/SourceProviderRegistry.h"
#include "Settings/SourceSettingsService.h"

#include <charconv>
#include <spdlog/spdlog.h>
#include <stdexcept>
#include <utility>

namespace Scriptorium {
namespace {

using namespace drogon;

HttpResponsePtr JsonResponse(const Json::Value& body, HttpStatusCode status)
{
    auto response = HttpResponse::newHttpJsonResponse(body);
    response->setStatusCode(status);
    response->addHeader("Cache-Control", "no-store");
    return response;
}

HttpResponsePtr Error(HttpStatusCode status, const char* message)
{
    Json::Value body;
    body["error"] = message;
    if (status == k400BadRequest) body["code"] = "source_validation_failed";
    return JsonResponse(body, status);
}

Json::Value Providers()
{
    Json::Value providers(Json::arrayValue);
    for (const auto& descriptor : SourceProviders)
    {
        Json::Value provider;
        provider["type"] = std::string(descriptor.type);
        provider["displayName"] = std::string(descriptor.displayName);
        provider["supportsUrlImport"] = descriptor.supportsUrlImport;
        provider["supportsSearch"] = descriptor.searchScope != SourceSearchScope::None;
        provider["searchRequiresSubreddit"] = descriptor.searchScope == SourceSearchScope::Subreddit;
        provider["requiresLlmParser"] = descriptor.requiresLlmParser;
        provider["implemented"] = descriptor.implemented;
        provider["searchImplemented"] = descriptor.searchImplemented;
        for (const auto* mode : {"public_web", "offline", "official_api", "devvit"})
        {
            if (descriptor.type == "reddit" && std::string_view(mode) == "public_web") continue;
            const auto requirements = descriptor.Requirements(mode);
            if (!requirements) continue;
            Json::Value compatible(Json::arrayValue);
            for (const auto& retriever : Retrievers())
                if (descriptor.SupportsRetriever(mode, retriever)) compatible.append(std::string(retriever.id));
            provider["compatibleRetrievers"][mode] = std::move(compatible);
        }
        providers.append(std::move(provider));
    }
    return providers;
}

Json::Value Serialize(const SourceInstance& source)
{
    const auto& settings = source.settings;
    const auto& provider = *FindSourceProvider(settings.providerType);
    Json::Value body;
    body["id"] = std::to_string(source.id);
    body["providerType"] = settings.providerType;
    body["name"] = settings.name;
    body["retriever"] = settings.retriever;
    body["retrievalOptions"] = WriteRetrievalFields(settings.retrieval, RetrievalFields);
    body["retrieverConfiguration"] = WriteTransportSettings(settings.transports);
    body["accessMethod"] = settings.accessMethod;
    body["enabled"] = settings.enabled;
    body["searchable"] = settings.searchable;
    body["configuration"] = Json::Value(Json::objectValue);
    if (provider.searchScope == SourceSearchScope::Subreddit)
    {
        body["configuration"]["subreddit"] = settings.subreddit;
        body["configuration"]["flair"] = settings.flair;
        body["configuration"]["devvitEndpoint"] = settings.devvit.endpoint;
        body["devvitTokenConfigured"] = !settings.devvit.token.empty();
        body["configuration"]["devvitTokenConfigured"] = body["devvitTokenConfigured"]; // Older clients.
    }
    body["parserProfileId"] = source.parserProfileId ? Json::Value(*source.parserProfileId) : Json::Value{};
    body["acquisitionReady"] = false;
    const auto* retriever = FindRetriever(settings.retriever);
    body["metadataImportReady"] = settings.providerType == "ao3" && settings.enabled && retriever &&
        retriever->available && provider.SupportsRetriever(settings.accessMethod, *retriever);
    body["searchAvailability"] = std::string(SearchAvailabilityCode(GetSearchAvailability(source)));
    body["eligibleForFutureSearch"] = settings.enabled && settings.searchable &&
        provider.searchScope != SourceSearchScope::None &&
        (provider.searchScope != SourceSearchScope::Subreddit || !settings.subreddit.empty());
    return body;
}

SourceSettings ParseSettings(const HttpRequestPtr& request)
{
    const auto body = request->getJsonObject();
    if (!body || !body->isObject()) throw std::invalid_argument("Expected a source settings object.");
    const auto& fields = std::as_const(*body);
    for (const auto& key : fields.getMemberNames())
        if (key != "providerType" && key != "name" && key != "enabled" && key != "searchable" &&
            key != "configuration" && key != "parserProfileId" && key != "retriever" && key != "accessMethod" && key != "retrievalOptions" && key != "retrieverConfiguration")
            throw std::invalid_argument("Unknown source settings field.");
    if (!fields["providerType"].isString() ||
        !fields["name"].isString() || !fields["enabled"].isBool() || !fields["searchable"].isBool())
        throw std::invalid_argument("Expected providerType and name strings and enabled and searchable booleans.");

    const auto& configuration = fields["configuration"];
    if (!configuration.isObject()) throw std::invalid_argument("Expected a configuration object.");
    if (!fields["parserProfileId"].isNull())
        throw std::invalid_argument("Parser profiles are unavailable.");

    SourceSettings settings{
        fields["providerType"].asString(), fields["name"].asString(),
        fields["enabled"].asBool(), fields["searchable"].asBool(), {}, {},
    };
    for (const auto* key : {"retriever", "accessMethod"})
        if (fields.isMember(key))
        {
            if (!fields[key].isString()) throw std::invalid_argument("Expected a retriever or access method identifier.");
            if (std::string_view(key) == "retriever") settings.retriever = fields[key].asString();
            else settings.accessMethod = fields[key].asString();
        }
    for (const auto& key : configuration.getMemberNames())
    {
        if (settings.providerType == "reddit" && key == "devvitTokenConfigured" && configuration[key].isBool())
            continue; // Legacy response-only indicator. The stored token is checked separately.
        if (settings.providerType != "reddit" || (key != "subreddit" && key != "flair" && key != "devvitEndpoint" && key != "devvitToken") ||
            !configuration[key].isString())
            throw std::invalid_argument("Invalid provider configuration field.");
        auto& field = key == "subreddit" ? settings.subreddit : key == "flair" ? settings.flair :
            key == "devvitEndpoint" ? settings.devvit.endpoint : settings.devvit.token;
        field = configuration[key].asString();
    }
    if (fields.isMember("retrievalOptions")) ReadRetrievalFields(settings.retrieval, fields["retrievalOptions"], RetrievalFields);
    if (fields.isMember("retrieverConfiguration")) ReadTransportSettings(settings.transports, fields["retrieverConfiguration"]);
    ValidateSourceSettings(settings);
    return settings;
}

SourceSettingsRepository::Completion Complete(AdviceCallback respond, HttpMethod method, bool collection)
{
    return [respond = std::move(respond), method, collection](std::optional<SourceSettingsRepository::Rows> rows) {
        if (!rows) return respond(Error(k500InternalServerError, "Source settings database operation failed."));
        if (collection && method == Get)
        {
            Json::Value body(Json::arrayValue);
            for (const auto& row : *rows) body.append(Serialize(row));
            return respond(JsonResponse(body, k200OK));
        }
        if (rows->empty()) return respond(Error(k404NotFound, "Source not found."));
        if (method == Delete)
        {
            auto response = HttpResponse::newHttpResponse();
            response->setStatusCode(k204NoContent);
            return respond(response);
        }
        respond(JsonResponse(Serialize(rows->front()), method == Post ? k201Created : k200OK));
    };
}

} // namespace

bool SourceSettingsController::Handle(const drogon::HttpRequestPtr& request,
                                      const drogon::AdviceCallback& respond) const
{
    constexpr std::string_view collectionPath = "/api/v1/sources";
    constexpr std::string_view itemPrefix = "/api/v1/sources/";
    const std::string_view path = request->path();
    const bool descriptors = path == "/api/v1/providers/sources";
    const bool collection = path == collectionPath;
    const bool item = path.starts_with(itemPrefix) &&
        path.substr(itemPrefix.size()).find('/') == std::string_view::npos;
    if (!descriptors && !collection && !item) return false;

    const auto method = request->method();
    if (method != Get && !(collection && method == Post) && !(item && (method == Put || method == Delete)))
    {
        auto response = Error(k405MethodNotAllowed, "Method not allowed");
        response->addHeader("Allow", descriptors ? "GET" : collection ? "GET, POST" : "GET, PUT, DELETE");
        respond(response);
        return true;
    }

    try
    {
        SourceInstanceId id{};
        if (item)
        {
            const auto segment = path.substr(itemPrefix.size());
            const auto end = segment.data() + segment.size();
            const auto result = std::from_chars(segment.data(), end, id);
            if (result.ec != std::errc{} || result.ptr != end || id <= 0 || segment.front() == '0')
                throw std::invalid_argument("Invalid source ID.");
        }

        auto complete = Complete(respond, method, collection);
        if (descriptors) respond(JsonResponse(Providers(), k200OK));
        else if (collection && method == Get) repository_.List(std::move(complete));
        else if (method == Get) repository_.Get(id, std::move(complete));
        else if (method == Post)
        {
            const auto settings = ParseSettings(request);
            if (settings.accessMethod == "devvit" && settings.devvit.token.empty())
                throw std::invalid_argument("Enter the managed Devvit token.");
            repository_.Create(settings, std::move(complete));
        }
        else if (method == Put)
        {
            auto settings = ParseSettings(request);
            const bool updateRetrieval = request->getJsonObject()->isMember("retrievalOptions");
            const auto& fields = std::as_const(*request->getJsonObject());
            const auto& transports = fields["retrieverConfiguration"];
            const bool updateCurl = transports.isObject() && transports.isMember("curl");
            const bool updateImpersonate = transports.isObject() && transports.isMember("curl-impersonate");
            if (settings.accessMethod == "devvit" && settings.devvit.token.empty())
            {
                repository_.Get(id, [repository = repository_, id, settings = std::move(settings), complete, respond, updateRetrieval, updateCurl, updateImpersonate](auto rows) {
                    if (!rows || rows->empty()) return complete(std::move(rows));
                    const auto& previous = rows->front().settings.devvit;
                    if (previous.endpoint != settings.devvit.endpoint || previous.token.empty())
                    {
                        spdlog::warn("Source settings validation failed for source {}: Devvit token required for selected endpoint", id);
                        return respond(Error(k400BadRequest, "Enter a managed Devvit token for the selected endpoint."));
                    }
                    repository.Update(id, settings, complete, updateRetrieval, updateCurl, updateImpersonate);
                });
            }
            else repository_.Update(id, settings, std::move(complete), updateRetrieval, updateCurl, updateImpersonate);
        }
        else repository_.Delete(id, std::move(complete));
    }
    catch (const std::invalid_argument& error)
    {
        spdlog::warn("Source settings {} validation failed: {}", request->methodString(), error.what());
        respond(Error(drogon::k400BadRequest, error.what()));
    }
    return true;
}

} // namespace Scriptorium
