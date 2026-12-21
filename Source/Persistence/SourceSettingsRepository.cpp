#include "SourceSettingsRepository.h"

#include <spdlog/spdlog.h>

namespace Scriptorium {
namespace {

SourceInstance ReadSource(const drogon::orm::Row& row)
{
    return {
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
}

template <typename... Args>
void Query(drogon::orm::DbClient& client, const char* sql,
           SourceSettingsRepository::Completion complete, const Args&... args)
{
    client.execSqlAsync(sql,
        [complete](const drogon::orm::Result& result) {
            SourceSettingsRepository::Rows rows;
            for (const auto& row : result) rows.push_back(ReadSource(row));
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
    Query(client_, "INSERT INTO source_instances (provider_type, name, enabled, searchable, subreddit, flair, retriever, access_method, devvit_endpoint, devvit_token) "
                   "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?) RETURNING *",
          std::move(complete), settings.providerType, settings.name, int(settings.enabled),
          int(settings.searchable), settings.subreddit, settings.flair, settings.retriever, settings.accessMethod, settings.devvit.endpoint, settings.devvit.token);
}

void SourceSettingsRepository::Update(SourceInstanceId id, const SourceSettings& settings, Completion complete) const
{
    Query(client_, "UPDATE source_instances SET provider_type = ?, name = ?, enabled = ?, searchable = ?, subreddit = ?, flair = ?, retriever = ?, access_method = ?, devvit_token = CASE WHEN ? <> '' THEN ? WHEN devvit_endpoint = ? THEN devvit_token ELSE '' END, devvit_endpoint = ? "
                   "WHERE id = ? RETURNING *",
          std::move(complete), settings.providerType, settings.name, int(settings.enabled), int(settings.searchable),
          settings.subreddit, settings.flair, settings.retriever, settings.accessMethod, settings.devvit.token, settings.devvit.token,
          settings.devvit.endpoint, settings.devvit.endpoint, id);
}

void SourceSettingsRepository::Delete(SourceInstanceId id, Completion complete) const
{
    Query(client_, "DELETE FROM source_instances WHERE id = ? RETURNING *", std::move(complete), id);
}

} // namespace Scriptorium
