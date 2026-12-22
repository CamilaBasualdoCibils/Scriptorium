#include "SourceSettingsController.h"
#include "Catalog/Identity.h"
#include "Settings/RetrievalSettingsJson.h"
#include "Discovery/Search.h"
#include "Providers/Reddit/RedditAccess.h"

#include "Providers/SourceProviderRegistry.h"
#include "Settings/SourceSettingsService.h"

#include <charconv>
#include <regex>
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
        provider["supportsDiscovery"] = descriptor.searchImplemented;
        provider["supportsMetadataRetrieval"] = descriptor.supportsMetadataRetrieval;
        provider["supportsContentRetrieval"] = descriptor.supportsContentRetrieval;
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
    body["providerId"] = source.providerId;
    body["directImport"] = settings.directImport;
    body["configurationConflict"] = source.configurationConflict;
    if (source.configurationConflict) body["savedConfigurationName"] = source.legacyConfigurationName;
    body["providerType"] = settings.providerType;
    body["name"] = settings.name;
    body["retriever"] = settings.retriever;
    body["retrievalOptions"] = WriteRetrievalFields(settings.retrieval, RetrievalFields);
    body["retrieverConfiguration"] = WriteTransportSettings(settings.transports);
    body["accessMethod"] = settings.accessMethod;
    body["enabled"] = settings.enabled;
    body["configuration"] = Json::Value(Json::objectValue);
    if (provider.searchScope == SourceSearchScope::Subreddit)
    {
        body["configuration"]["devvitEndpoint"] = settings.devvit.endpoint;
        body["devvitTokenConfigured"] = !settings.devvit.token.empty();
        body["configuration"]["devvitTokenConfigured"] = body["devvitTokenConfigured"]; // Older clients.
    }
    body["storyInferenceId"] = settings.storyInferenceId ? Json::Value(*settings.storyInferenceId) : Json::Value{};
    body["acquisitionReady"] = false;
    const auto* retriever = FindRetriever(settings.retriever);
    body["metadataImportReady"] = provider.supportsUrlImport && settings.directImport && settings.enabled && !source.configurationConflict && retriever &&
        retriever->available && provider.SupportsRetriever(settings.accessMethod, *retriever) &&
        (provider.type != "reddit" || ((settings.accessMethod == "official_api" || settings.accessMethod == "devvit") && RedditAccessConfigured("official_api")));
    return body;
}

Json::Value SerializeDiscovery(const DiscoverySource& source)
{
    Json::Value body;
    body["id"] = std::to_string(source.id);
    body["providerId"] = source.provider.providerId;
    body["providerType"] = source.provider.settings.providerType;
    body["name"] = source.name;
    body["providerEnabled"] = source.provider.settings.enabled && !source.provider.configurationConflict;
    body["enabled"] = source.enabled;
    body["searchAvailability"] = std::string(SearchAvailabilityCode(GetSearchAvailability(source)));
    body["subreddit"] = source.subreddit;
    body["flair"] = source.flair;
    body["matchMode"] = source.matchMode;
    body["maxCandidates"] = source.maxCandidates;
    body["searchInferenceId"] = source.searchInferenceId ? Json::Value(*source.searchInferenceId) : Json::Value{};
    return body;
}

SourceSettings ParseSettings(const HttpRequestPtr& request, bool legacy)
{
    const auto body = request->getJsonObject();
    if (!body || !body->isObject()) throw std::invalid_argument("Expected a source settings object.");
    const auto& fields = std::as_const(*body);
    for (const auto& key : fields.getMemberNames())
        if (key != "providerType" && key != "name" && key != "enabled" && key != "searchable" &&
            key != "configuration" && key != "parserProfileId" && key != "storyInferenceId" && key != "retriever" && key != "accessMethod" && key != "retrievalOptions" && key != "retrieverConfiguration" && key != "directImport" && key != "defaultImport")
            throw std::invalid_argument("Unknown source settings field.");
    if (!fields["providerType"].isString() ||
        !fields["name"].isString() || !fields["enabled"].isBool())
        throw std::invalid_argument("Expected provider type, name and enabled state.");

    const auto& configuration = fields["configuration"];
    if (!configuration.isObject()) throw std::invalid_argument("Expected a configuration object.");
    if (!fields["parserProfileId"].isNull())
        throw std::invalid_argument("Parser profiles are unavailable.");

    SourceSettings settings{
        fields["providerType"].asString(), fields["name"].asString(),
        fields["enabled"].asBool(),
    };
    if (!fields["storyInferenceId"].isNull())
    {
        const auto& model = fields["storyInferenceId"];
        if (!model.isString() || model.asString().empty() || model.asString().size() > 64 ||
            settings.providerType != "reddit")
            throw std::invalid_argument("Invalid provider story analysis selection.");
        settings.storyInferenceId = model.asString();
    }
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
        if (key == "subreddit" || key == "flair")
        {
            if (!legacy) throw std::invalid_argument("Configure subreddit and flair under Discovery Sources.");
            continue;
        }
        auto& field = key == "devvitEndpoint" ? settings.devvit.endpoint : settings.devvit.token;
        field = configuration[key].asString();
    }
    if (fields.isMember("retrievalOptions")) ReadRetrievalFields(settings.retrieval, fields["retrievalOptions"], RetrievalFields);
    if (fields.isMember("retrieverConfiguration")) ReadTransportSettings(settings.transports, fields["retrieverConfiguration"]);
    for (const auto* key : {"directImport", "defaultImport"})
        if (fields.isMember(key))
        {
            if (!fields[key].isBool()) throw std::invalid_argument("Import preferences must be booleans.");
            if (std::string_view(key) == "directImport") settings.directImport = fields[key].asBool();
        }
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
        if (rows->empty() && method == Post)
            return respond(Error(k409Conflict, "A provider already exists for this platform."));
        if (rows->empty()) return respond(Error(k404NotFound, "Source not found or configuration requires resolution."));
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
    constexpr std::string_view discoveryPath = "/api/v1/discovery-sources";
    const std::string_view requestPath = request->path();
    if (requestPath == discoveryPath || requestPath.starts_with("/api/v1/discovery-sources/"))
    {
        const auto method = request->method();
        const bool collection = requestPath == discoveryPath;
        if (collection && method == Get)
        {
            repository_.ListDiscovery([respond](auto rows) {
                if (!rows) return respond(Error(k500InternalServerError, "Could not load discovery settings."));
                Json::Value json(Json::arrayValue);
                for (const auto& row : *rows) json.append(SerializeDiscovery(row));
                respond(JsonResponse(json, k200OK));
            });
            return true;
        }
        if ((collection && method != Post) || (!collection && method != Put && method != Delete))
        {
            respond(Error(k405MethodNotAllowed, "Method not allowed."));
            return true;
        }
        try
        {
            std::optional<SourceInstanceId> id;
            if (!collection)
            {
                const auto segment = requestPath.substr(discoveryPath.size() + 1);
                SourceInstanceId parsed{};
                const auto result = std::from_chars(segment.data(), segment.data() + segment.size(), parsed);
                if (result.ec != std::errc{} || result.ptr != segment.data() + segment.size() || parsed <= 0)
                    throw std::invalid_argument("Invalid discovery source ID.");
                id = parsed;
            }
            const auto done = [respond, method](bool success, std::optional<SourceInstanceId> saved) {
                if (!success) return respond(Error(k500InternalServerError, "Could not save discovery source."));
                if (!saved) return respond(Error(k404NotFound, "Discovery source or provider not found."));
                Json::Value result;
                result["id"] = std::to_string(*saved);
                respond(JsonResponse(result, method == Post ? k201Created : k200OK));
            };
            if (method == Delete) repository_.DeleteDiscovery(*id, done);
            else
            {
                const auto body = request->getJsonObject();
                if (!body || !body->isObject() || !(*body)["providerId"].isString() || !(*body)["name"].isString() ||
                    !(*body)["enabled"].isBool()) throw std::invalid_argument("Expected provider, name and enabled state.");
                const auto& data = std::as_const(*body);
                const auto read = [&](const char* key, std::size_t max) {
                    if (data[key].isNull()) return std::string{};
                    if (!data[key].isString()) throw std::invalid_argument("Invalid discovery scope.");
                    auto value = data[key].asString();
                    if (value.size() > max || std::ranges::any_of(value, [](unsigned char c) { return c < 32 || c == 127; }))
                        throw std::invalid_argument("Invalid discovery scope.");
                    return value;
                };
                const auto name = read("name", 200);
                const auto providerId = read("providerId", 36);
                auto subreddit = read("subreddit", 24);
                if (subreddit.starts_with("/r/")) subreddit.erase(0, 3);
                else if (subreddit.starts_with("r/")) subreddit.erase(0, 2);
                static const std::regex community("[A-Za-z0-9_]{3,21}");
                if (name.find_first_not_of(' ') == std::string::npos || !ProviderID::Parse(providerId) ||
                    (!subreddit.empty() && !std::regex_match(subreddit, community)))
                    throw std::invalid_argument("Enter a name and valid discovery scope.");
                const auto flair = read("flair", 200);
                const bool enabled = data["enabled"].asBool();
                const auto match = read("matchMode", 5);
                const auto matchMode = match.empty() ? std::string("auto") : match;
                const auto& max = data["maxCandidates"];
                if ((!max.isNull() && (!max.isUInt() || max.asUInt() < 1 || max.asUInt() > 40)) ||
                    (matchMode != "auto" && matchMode != "exact" && matchMode != "loose"))
                    throw std::invalid_argument("Invalid discovery match strategy or candidate limit.");
                const auto maxCandidates = max.isNull() ? 40u : max.asUInt();
                const auto inferenceId = read("searchInferenceId", 64);
                const auto searchInferenceId = inferenceId.empty() ? std::nullopt : std::optional{inferenceId};
                repository_.GetProvider(providerId, [repository = repository_, respond, done, id, providerId,
                                                       name, enabled, subreddit, flair, matchMode, maxCandidates, searchInferenceId](auto rows) {
                    if (!rows) return done(false, std::nullopt);
                    if (rows->empty()) return respond(Error(k400BadRequest, "Select a configured provider."));
                    const auto* provider = FindSourceProvider(rows->front().settings.providerType);
                    if (!provider || !provider->searchImplemented)
                        return respond(Error(k400BadRequest, "The provider does not support discovery."));
                    if ((provider->searchScope == SourceSearchScope::Subreddit && subreddit.empty()) ||
                        (provider->searchScope == SourceSearchScope::Platform && (!subreddit.empty() || !flair.empty())))
                        return respond(Error(k400BadRequest, "Enter a discovery scope supported by the provider."));
                    if (matchMode != "auto" && rows->front().settings.accessMethod != "devvit")
                        return respond(Error(k400BadRequest, "This match strategy requires Devvit discovery."));
                    if (searchInferenceId && !provider->requiresLlmParser)
                        return respond(Error(k400BadRequest, "This discovery source does not use search inference."));
                    repository.SaveDiscovery(id, providerId, name, enabled, subreddit, flair, matchMode,
                                             maxCandidates, searchInferenceId, done);
                });
            }
        }
        catch (const std::invalid_argument& error) { respond(Error(k400BadRequest, error.what())); }
        return true;
    }
    const bool providerPath = requestPath == "/api/v1/providers" || requestPath.starts_with("/api/v1/providers/instances/");
    const std::string_view collectionPath = providerPath ? "/api/v1/providers" : "/api/v1/sources";
    const std::string_view itemPrefix = providerPath ? "/api/v1/providers/instances/" : "/api/v1/sources/";
    const std::string_view path = request->path();
    const bool descriptors = path == "/api/v1/providers/sources";
    const bool collection = path == collectionPath;
    const bool resolution = providerPath && path.ends_with("/configuration");
    auto itemSegment = path.starts_with(itemPrefix) ? path.substr(itemPrefix.size()) : std::string_view{};
    if (resolution && itemSegment.ends_with("/configuration"))
        itemSegment.remove_suffix(std::string_view("/configuration").size());
    const bool item = !itemSegment.empty() && itemSegment.find('/') == std::string_view::npos;
    if (!descriptors && !collection && !item) return false;

    const auto method = request->method();
    if ((resolution && method != Get && method != Put) || (method != Get && !(collection && method == Post) && !(item && (method == Put || method == Delete))))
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
            const auto segment = itemSegment;
            const auto end = segment.data() + segment.size();
            const auto result = std::from_chars(segment.data(), end, id);
            if (result.ec != std::errc{} || result.ptr != end || id <= 0 || segment.front() == '0')
                throw std::invalid_argument("Invalid source ID.");
        }

        auto complete = Complete(respond, method, collection);
        if (resolution && method == Get)
            repository_.ConfigurationChoices(id, Complete(respond, Get, true));
        else if (resolution)
        {
            const auto data = request->getJsonObject();
            if (!data || !(*data)["choice"].isString())
                throw std::invalid_argument("Select a saved provider configuration.");
            const auto choice = (*data)["choice"].asString();
            SourceInstanceId parsed{};
            const auto result = std::from_chars(choice.data(), choice.data() + choice.size(), parsed);
            if (result.ec != std::errc{} || result.ptr != choice.data() + choice.size() || parsed <= 0)
                throw std::invalid_argument("Invalid provider configuration choice.");
            repository_.ResolveConfiguration(id, parsed, std::move(complete));
        }
        else if (descriptors) respond(JsonResponse(Providers(), k200OK));
        else if (collection && method == Get) repository_.List(std::move(complete));
        else if (method == Get) repository_.Get(id, std::move(complete));
        else if (method == Post)
        {
            const auto settings = ParseSettings(request, !providerPath);
            if (settings.accessMethod == "devvit" && settings.devvit.token.empty())
                throw std::invalid_argument("Enter the managed Devvit token.");
            repository_.Create(settings, std::move(complete));
        }
        else if (method == Put)
        {
            auto settings = ParseSettings(request, !providerPath);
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
        else repository_.HasDependencies(id, [repository = repository_, id, respond, complete](auto dependent) {
            if (!dependent) return respond(Error(k500InternalServerError, "Could not check provider dependencies."));
            if (*dependent) return respond(Error(k409Conflict, "Remove or reassign the provider's discovery sources before deleting it."));
            repository.Delete(id, complete);
        });
    }
    catch (const std::invalid_argument& error)
    {
        spdlog::warn("Source settings {} validation failed: {}", request->methodString(), error.what());
        respond(Error(drogon::k400BadRequest, error.what()));
    }
    return true;
}

} // namespace Scriptorium
