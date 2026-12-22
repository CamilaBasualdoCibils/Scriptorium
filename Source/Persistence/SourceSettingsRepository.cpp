#include "SourceSettingsRepository.h"
#include "Settings/RetrievalSettingsJson.h"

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
            row["searchable"].as<int>() != 0,
            row["subreddit"].as<std::string>(),
            row["flair"].as<std::string>(),
            row["retriever"].as<std::string>(),
            row["access_method"].as<std::string>(),
            {row["devvit_endpoint"].as<std::string>(), row["devvit_token"].as<std::string>()},
        },
        row["parser_profile_id"].isNull()
            ? std::nullopt : std::optional{row["parser_profile_id"].as<std::string>()},
    };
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
    Query(client_, "SELECT * FROM source_instances ORDER BY id", std::move(complete));
}

void SourceSettingsRepository::Get(SourceInstanceId id, Completion complete) const
{
    Query(client_, "SELECT * FROM source_instances WHERE id = ?", std::move(complete), id);
}

void SourceSettingsRepository::Create(const SourceSettings& settings, Completion complete) const
{
    Query(client_, "INSERT INTO source_instances (provider_type, name, enabled, searchable, subreddit, flair, retriever, access_method, devvit_endpoint, devvit_token, retrieval_options, retriever_configuration) "
                   "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?) RETURNING *",
          std::move(complete), settings.providerType, settings.name, int(settings.enabled),
          int(settings.searchable), settings.subreddit, settings.flair, settings.retriever, settings.accessMethod, settings.devvit.endpoint, settings.devvit.token,
          Json::FastWriter{}.write(WriteRetrievalFields(settings.retrieval, RetrievalFields)),
          Json::FastWriter{}.write(WriteTransportSettings(settings.transports)));
}

void SourceSettingsRepository::Update(SourceInstanceId id, const SourceSettings& settings, Completion complete,
                                      bool updateRetrieval, bool updateCurl, bool updateImpersonate) const
{
    Query(client_, "UPDATE source_instances SET provider_type = ?, name = ?, enabled = ?, searchable = ?, subreddit = ?, flair = ?, retriever = ?, access_method = ?, devvit_token = CASE WHEN ? <> '' THEN ? WHEN devvit_endpoint = ? THEN devvit_token ELSE '' END, devvit_endpoint = ?, retrieval_options = coalesce(?, retrieval_options), retriever_configuration = json_set(retriever_configuration, "
                   "'$.curl', json(coalesce(?, json_extract(retriever_configuration, '$.curl'), '{}')), "
                   "'$.curl-impersonate', json(coalesce(?, json_extract(retriever_configuration, '$.curl-impersonate'), '{}'))) "
                   "WHERE id = ? RETURNING *",
          std::move(complete), settings.providerType, settings.name, int(settings.enabled), int(settings.searchable),
          settings.subreddit, settings.flair, settings.retriever, settings.accessMethod, settings.devvit.token, settings.devvit.token,
          settings.devvit.endpoint, settings.devvit.endpoint,
          updateRetrieval ? std::optional{Json::FastWriter{}.write(WriteRetrievalFields(settings.retrieval, RetrievalFields))} : std::nullopt,
          updateCurl ? std::optional{Json::FastWriter{}.write(WriteRetrievalFields(settings.transports.curl, CurlFields))} : std::nullopt,
          updateImpersonate ? std::optional{Json::FastWriter{}.write(WriteRetrievalFields(settings.transports.impersonate, CurlFields))} : std::nullopt, id);
}

void SourceSettingsRepository::Delete(SourceInstanceId id, Completion complete) const
{
    Query(client_, "DELETE FROM source_instances WHERE id = ? RETURNING *", std::move(complete), id);
}

} // namespace Scriptorium
