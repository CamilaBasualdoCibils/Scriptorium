#include "SourceSettingsRepository.h"
#include "Settings/RetrievalSettingsJson.h"
#include "Catalog/Identity.h"

#include <spdlog/spdlog.h>

namespace Scriptorium {
namespace {

SourceInstance ReadSource(const drogon::orm::Row& row)
{
    SourceInstance source{
        row["id"].as<SourceInstanceId>(),
        {
            row["provider_type"].as<std::string>(),
            row["name"].as<std::string>(),
            row["enabled"].as<int>() != 0,
            row["retriever"].as<std::string>(),
            row["access_method"].as<std::string>(),
            {row["devvit_endpoint"].as<std::string>(), row["devvit_token"].as<std::string>()},
        },
        row["parser_profile_id"].isNull()
            ? std::nullopt : std::optional{row["parser_profile_id"].as<std::string>()},
    };
    if (!row["legacy_configuration_name"].isNull()) source.legacyConfigurationName = row["legacy_configuration_name"].as<std::string>();
    source.configurationConflict = row["configuration_conflict"].as<int>() != 0;
    if (!row["story_inference_id"].isNull())
        source.settings.storyInferenceId = row["story_inference_id"].as<std::string>();
    source.providerId = row["provider_id"].as<std::string>();
    source.settings.directImport = row["direct_import"].as<int>() != 0;
    Json::Reader reader;
    Json::Value common, transports;
    if (!reader.parse(row["retrieval_options"].as<std::string>(), common) ||
        !reader.parse(row["retriever_configuration"].as<std::string>(), transports))
        throw std::runtime_error("Invalid persisted retrieval configuration.");
    ReadRetrievalFields(source.settings.retrieval, common, RetrievalFields);
    ReadTransportSettings(source.settings.transports, transports);
    return source;
}

template <typename... Args>
void Query(drogon::orm::DbClient& client, const char* sql,
           SourceSettingsRepository::Completion complete, const Args&... args)
{
    client.execSqlAsync(sql,
        [complete](const drogon::orm::Result& result) {
            SourceSettingsRepository::Rows rows;
            try { for (const auto& row : result) rows.push_back(ReadSource(row)); }
            catch (const std::exception&) {
                spdlog::error("Could not decode persisted source settings.");
                return complete(std::nullopt);
            }
            complete(std::move(rows));
        },
        [complete](const drogon::orm::DrogonDbException&) {
            spdlog::error("Source settings database operation failed.");
            complete(std::nullopt);
        }, args...);
}

} // namespace

void SourceSettingsRepository::List(Completion complete) const
{
    Query(client_, "SELECT * FROM source_instances WHERE archived_configuration=0 ORDER BY id", std::move(complete));
}

void SourceSettingsRepository::ListDiscovery(std::function<void(std::optional<DiscoveryRows>)> complete) const
{
    client_.execSqlAsync(R"(SELECT p.*, d.id AS discovery_id, d.name AS discovery_name,
        d.enabled AS discovery_enabled, d.subreddit AS discovery_subreddit, d.flair AS discovery_flair,
        d.match_mode, d.max_candidates, d.search_inference_id
        FROM discovery_sources d JOIN source_instances p ON p.provider_id=d.provider_id
        WHERE p.archived_configuration=0 ORDER BY d.id)",
        [complete](const drogon::orm::Result& rows) {
            DiscoveryRows result;
            try
            {
                for (const auto& row : rows)
                    result.push_back({row["discovery_id"].as<SourceInstanceId>(), ReadSource(row),
                        row["discovery_name"].as<std::string>(), row["discovery_enabled"].as<int>() != 0,
                        row["discovery_subreddit"].as<std::string>(), row["discovery_flair"].as<std::string>(),
                        row["match_mode"].as<std::string>(), row["max_candidates"].as<unsigned>(), row["search_inference_id"].isNull()
                            ? std::nullopt : std::optional{row["search_inference_id"].as<std::string>()}});
            }
            catch (const std::exception&)
            {
                spdlog::error("Could not decode persisted discovery settings.");
                return complete(std::nullopt);
            }
            complete(std::move(result));
        }, [complete](const drogon::orm::DrogonDbException&) {
            spdlog::error("Could not load discovery settings.");
            complete(std::nullopt);
        });
}

void SourceSettingsRepository::SaveDiscovery(std::optional<SourceInstanceId> id, std::string providerId,
    std::string name, bool enabled, std::string subreddit, std::string flair, std::string matchMode,
    unsigned maxCandidates, std::optional<std::string> searchInferenceId, DiscoveryMutation complete) const
{
    constexpr auto allowed = "EXISTS(SELECT 1 FROM source_instances WHERE provider_id = ? AND archived_configuration=0)";
    const auto sql = id
        ? std::string("UPDATE discovery_sources SET provider_id=?, name=?, enabled=?, subreddit=?, flair=?, match_mode=?, max_candidates=?, search_inference_id=? WHERE ") + allowed + " AND id=? RETURNING id"
        : std::string("INSERT INTO discovery_sources(provider_id,name,enabled,subreddit,flair,match_mode,max_candidates,search_inference_id) SELECT ?,?,?,?,?,?,?,? WHERE ") + allowed + " RETURNING id";
    const auto success = [complete](const drogon::orm::Result& rows) {
        complete(true, rows.empty() ? std::nullopt : std::optional{rows[0][0].as<SourceInstanceId>()});
    };
    const auto error = [complete](const drogon::orm::DrogonDbException&) {
        spdlog::error("Could not save discovery source");
        complete(false, std::nullopt);
    };
    if (id) client_.execSqlAsync(sql, success, error, providerId, name, int(enabled), subreddit, flair, matchMode, maxCandidates, searchInferenceId,
        providerId, *id);
    else client_.execSqlAsync(sql, success, error, providerId, name, int(enabled), subreddit, flair, matchMode, maxCandidates, searchInferenceId,
        providerId);
}

void SourceSettingsRepository::DeleteDiscovery(SourceInstanceId id, DiscoveryMutation complete) const
{
    client_.execSqlAsync("DELETE FROM discovery_sources WHERE id = ? RETURNING id",
        [complete](const drogon::orm::Result& rows) {
            complete(true, rows.empty() ? std::nullopt : std::optional{rows[0][0].as<SourceInstanceId>()});
        }, [complete](const drogon::orm::DrogonDbException&) {
            spdlog::error("Could not delete discovery source");
            complete(false, std::nullopt);
        }, id);
}

void SourceSettingsRepository::HasDependencies(SourceInstanceId id, std::function<void(std::optional<bool>)> complete) const
{
    client_.execSqlAsync("SELECT EXISTS(SELECT 1 FROM discovery_sources d JOIN source_instances p ON d.provider_id=p.provider_id WHERE p.id=?)",
        [complete](const drogon::orm::Result& result) { complete(result[0][0].as<int>() != 0); },
        [complete](const drogon::orm::DrogonDbException&) { complete(std::nullopt); }, id);
}

void SourceSettingsRepository::GetProvider(const std::string& providerId, Completion complete) const
{
    Query(client_, "SELECT * FROM source_instances WHERE provider_id = ? AND archived_configuration=0",
          std::move(complete), providerId);
}

void SourceSettingsRepository::Get(SourceInstanceId id, Completion complete) const
{
    Query(client_, "SELECT * FROM source_instances WHERE id = ? AND archived_configuration=0", std::move(complete), id);
}

void SourceSettingsRepository::Create(const SourceSettings& settings, Completion complete) const
{
    Query(client_, "INSERT INTO source_instances (provider_type, name, enabled, searchable, retriever, access_method, devvit_endpoint, devvit_token, retrieval_options, retriever_configuration, provider_id, direct_import, story_inference_id) "
                   "SELECT ?, ?, ?, 0, ?, ?, ?, ?, ?, ?, ?, ?, ? WHERE NOT EXISTS (SELECT 1 FROM source_instances WHERE provider_type=? AND archived_configuration=0) RETURNING *",
          std::move(complete), settings.providerType, settings.name, int(settings.enabled),
          settings.retriever, settings.accessMethod, settings.devvit.endpoint, settings.devvit.token,
          Json::FastWriter{}.write(WriteRetrievalFields(settings.retrieval, RetrievalFields)),
          Json::FastWriter{}.write(WriteTransportSettings(settings.transports)),
          ProviderID::Create().String(), int(settings.directImport), settings.storyInferenceId, settings.providerType);
}

void SourceSettingsRepository::Update(SourceInstanceId id, const SourceSettings& settings, Completion complete,
                                      bool updateRetrieval, bool updateCurl, bool updateImpersonate) const
{
    Query(client_, "UPDATE source_instances SET provider_type = ?, name = ?, enabled = ?, direct_import = ?, story_inference_id = ?, retriever = ?, access_method = ?, devvit_token = CASE WHEN ? <> '' THEN ? WHEN devvit_endpoint = ? THEN devvit_token ELSE '' END, devvit_endpoint = ?, retrieval_options = coalesce(?, retrieval_options), retriever_configuration = json_set(retriever_configuration, "
                   "'$.curl', json(coalesce(?, json_extract(retriever_configuration, '$.curl'), '{}')), "
                   "'$.curl-impersonate', json(coalesce(?, json_extract(retriever_configuration, '$.curl-impersonate'), '{}'))) "
                   "WHERE id = ? AND provider_type = ? AND archived_configuration=0 AND configuration_conflict=0 RETURNING *",
          std::move(complete), settings.providerType, settings.name, int(settings.enabled),
          int(settings.directImport), settings.storyInferenceId, settings.retriever, settings.accessMethod, settings.devvit.token, settings.devvit.token,
          settings.devvit.endpoint, settings.devvit.endpoint,
          updateRetrieval ? std::optional{Json::FastWriter{}.write(WriteRetrievalFields(settings.retrieval, RetrievalFields))} : std::nullopt,
          updateCurl ? std::optional{Json::FastWriter{}.write(WriteRetrievalFields(settings.transports.curl, CurlFields))} : std::nullopt,
          updateImpersonate ? std::optional{Json::FastWriter{}.write(WriteRetrievalFields(settings.transports.impersonate, CurlFields))} : std::nullopt, id, settings.providerType);
}

void SourceSettingsRepository::Delete(SourceInstanceId id, Completion complete) const
{
    Query(client_, "DELETE FROM source_instances WHERE id = ? AND archived_configuration=0 AND configuration_conflict=0 RETURNING *", std::move(complete), id);
}

void SourceSettingsRepository::ConfigurationChoices(SourceInstanceId id, Completion complete) const
{
    Query(client_, R"(SELECT * FROM source_instances
        WHERE provider_type=(SELECT provider_type FROM source_instances
            WHERE id=? AND archived_configuration=0 AND configuration_conflict=1)
        ORDER BY archived_configuration,id)", std::move(complete), id);
}

void SourceSettingsRepository::ResolveConfiguration(SourceInstanceId id, SourceInstanceId choice, Completion complete) const
{
    Query(client_, R"(UPDATE source_instances AS active SET configuration_conflict=0,
        (enabled,retriever,access_method,devvit_endpoint,devvit_token,parser_profile_id,
         retrieval_options,retriever_configuration,direct_import,story_inference_id) =
        (SELECT enabled,retriever,access_method,devvit_endpoint,devvit_token,parser_profile_id,
                retrieval_options,retriever_configuration,direct_import,story_inference_id
         FROM source_instances WHERE id=? AND provider_type=active.provider_type)
        WHERE id=? AND archived_configuration=0 AND configuration_conflict=1
          AND EXISTS(SELECT 1 FROM source_instances WHERE id=? AND provider_type=active.provider_type)
        RETURNING *)", std::move(complete), choice, id, choice);
}

} // namespace Scriptorium
