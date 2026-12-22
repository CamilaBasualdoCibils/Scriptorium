#include "Persistence/DatabaseService.h"
#include "Persistence/Migrations/SourceInstances.h"
#include "Persistence/Migrations/InferenceProviders.h"
#include "Persistence/Migrations/InferenceTasks.h"
#include "Persistence/Migrations/SourceRetrievers.h"
#include "Persistence/Migrations/RedditDevvit.h"
#include "Persistence/Migrations/Catalog.h"
#include "Persistence/Migrations/RetrievalSettings.h"
#include "Persistence/Migrations/ProviderArchitecture.h"
#include "Persistence/Migrations/PlatformProviders.h"
#include "Persistence/SourceSettingsRepository.h"
#include <future>
#include "TestSupport.h"

#include <spdlog/spdlog.h>
#include <trantor/utils/Logger.h>
#include <array>

namespace Scriptorium::Tests {

void Run()
{
    TemporaryDirectory temporary;
    // Include spaces and apostrophes to exercise connection-string escaping.
    const auto path = temporary.Path() / "test database's.db";
    {
        DatabaseService database(path);
        auto& client = database.Client();
        Require(std::filesystem::is_regular_file(path), "Database file not created");
        Require(client.execSqlSync("PRAGMA foreign_keys")[0][0].as<int>() == 1, "Foreign keys disabled");
        Require(client.execSqlSync("PRAGMA busy_timeout")[0][0].as<int>() == 5000, "Timeout not applied");
        Require(client.execSqlSync("PRAGMA journal_mode")[0][0].as<std::string>() == "wal", "WAL not applied");
        Require(client.execSqlSync("SELECT COUNT(*) FROM schema_migrations")[0][0].as<int>() == 10, "Startup migrations not recorded");
        client.execSqlSync("CREATE TABLE test_parent(id INTEGER PRIMARY KEY, value TEXT NOT NULL)");
        client.execSqlSync("CREATE TABLE test_child(parent_id INTEGER REFERENCES test_parent(id))");
        client.execSqlAsyncFuture("INSERT INTO test_parent VALUES (?, ?)", 1, std::string("persistent")).get();
        Reject([&] { client.execSqlSync("INSERT INTO test_child VALUES (99)"); }, "Foreign key violation accepted");

        const std::array migrations{
            Migration{1, {"THIS MUST NEVER RUN"}},
            SourceInstancesMigration,
            InferenceProvidersMigration,
            InferenceTasksMigration,
            SourceRetrieversMigration,
            RedditDevvitMigration,
            CatalogMigration,
            RetrievalSettingsMigration,
            ProviderArchitectureMigration,
            PlatformProvidersMigration,
            Migration{11, {"CREATE TABLE rollback_test (id INTEGER PRIMARY KEY)",
                          "INSERT INTO rollback_test VALUES (1)",
                          "INVALID SQL"}}
        };
        Reject([&] { database.ApplyMigrations(migrations); }, "Failing migration succeeded");
        Require(client.execSqlSync("SELECT COUNT(*) FROM schema_migrations")[0][0].as<int>() == 10,
                "Failed migration was recorded");
        Require(client.execSqlSync("SELECT COUNT(*) FROM sqlite_master WHERE name='rollback_test'")[0][0].as<int>() == 0,
                "Failed migration DDL was not rolled back");
    }
    {
        DatabaseService database(path);
        auto& client = database.Client();
        Require(client.execSqlSync("SELECT value FROM test_parent WHERE id=1")[0][0].as<std::string>() == "persistent",
                "Record did not survive restart");
        Require(client.execSqlSync("SELECT COUNT(*) FROM schema_migrations")[0][0].as<int>() == 10, "Migration reran on restart");
        Require(client.execSqlSync("PRAGMA foreign_keys")[0][0].as<int>() == 1, "Foreign keys disabled after restart");
        const std::array alreadyApplied{Migration{1, {"INVALID SQL"}}, Migration{2, {"INVALID SQL"}}, Migration{3, {"INVALID SQL"}}, Migration{4, {"INVALID SQL"}}, Migration{5, {"INVALID SQL"}}, Migration{6, {"INVALID SQL"}}, Migration{7, {"INVALID SQL"}}, Migration{8, {"INVALID SQL"}}, Migration{9, {"INVALID SQL"}}, Migration{10, {"INVALID SQL"}}};
        database.ApplyMigrations(alreadyApplied); // Should skip it, not execute the invalid SQL.
    }
    const auto legacyPath = temporary.Path() / "legacy.db";
    {
        auto legacy = drogon::orm::DbClient::newSqlite3Client("filename=" + legacyPath.string(), 1);
        legacy->execSqlSync("CREATE TABLE schema_migrations (version INTEGER PRIMARY KEY CHECK(version > 0), applied_at TEXT NOT NULL DEFAULT CURRENT_TIMESTAMP)");
        legacy->execSqlSync("INSERT INTO schema_migrations (version) VALUES (1)");
        legacy->closeAll();
    }
    {
        DatabaseService upgraded(legacyPath);
        auto& client = upgraded.Client();
        Require(client.execSqlSync("SELECT COUNT(*) FROM schema_migrations")[0][0].as<int>() == 10,
                "Version 1 database did not upgrade");
        Require(client.execSqlSync("SELECT COUNT(*) FROM source_instances")[0][0].as<int>() == 0,
                "Migrated source table should be empty");
    }
    const auto accessMigrationPath = temporary.Path() / "access-migration.db";
    {
        auto legacy = drogon::orm::DbClient::newSqlite3Client("filename=" + accessMigrationPath.string(), 1);
        legacy->execSqlSync("CREATE TABLE schema_migrations (version INTEGER PRIMARY KEY CHECK(version > 0), applied_at TEXT NOT NULL DEFAULT CURRENT_TIMESTAMP)");
        const std::array migrations{Migration{1, {}}, SourceInstancesMigration, InferenceProvidersMigration, InferenceTasksMigration, SourceRetrieversMigration};
        for (const auto& migration : migrations)
        {
            for (const auto& statement : migration.statements) legacy->execSqlSync(statement);
            legacy->execSqlSync("INSERT INTO schema_migrations(version) VALUES (?)", migration.version);
        }
        legacy->execSqlSync("INSERT INTO source_instances(provider_type,name,enabled,searchable,subreddit,retriever,access_method) VALUES ('reddit','Web',1,1,'HFY','chromium','public_web'),('reddit','API',1,1,'NatureofPredators','curl','official_api'),('royalroad','RR',1,1,'','curl','public_web')");
        legacy->closeAll();
    }
    {
        DatabaseService migrated(accessMigrationPath);
        const auto rows = migrated.Client().execSqlSync("SELECT access_method,retriever FROM source_instances ORDER BY id");
        const auto scopes = migrated.Client().execSqlSync(
            "SELECT d.subreddit, p.name, length(p.provider_id) FROM discovery_sources d "
            "JOIN source_instances p USING(provider_id) ORDER BY d.id");
        Require(scopes.size() == 3 && scopes[0][0].as<std::string>() == "HFY" &&
                scopes[1][0].as<std::string>() == "NatureofPredators" && scopes[1][1].as<std::string>() == "Reddit" && scopes[2][2].as<int>() == 36,
                "Migration lost discovery scopes or provider associations");
        auto& db = migrated.Client();
        const auto providers = db.execSqlSync("SELECT id,configuration_conflict,subreddit FROM source_instances WHERE provider_type='reddit' AND archived_configuration=0");
        Require(providers.size() == 1 && providers[0][1].as<int>() == 1 && providers[0][2].as<std::string>().empty(),
                "Reddit configurations were not grouped or the conflict was silently resolved");
        const auto archived = db.execSqlSync("SELECT id,access_method FROM source_instances WHERE provider_type='reddit' AND archived_configuration=1");
        Require(archived.size() == 1 && archived[0][1].as<std::string>() == "official_api",
                "Migration discarded the competing Reddit connection");
        SourceSettingsRepository repository(db);
        std::promise<std::optional<SourceSettingsRepository::Rows>> resolved;
        auto future = resolved.get_future();
        repository.ResolveConfiguration(providers[0][0].as<SourceInstanceId>(), archived[0][0].as<SourceInstanceId>(),
                                        [&resolved](auto result) { resolved.set_value(std::move(result)); });
        Require(future.wait_for(std::chrono::seconds(5)) == std::future_status::ready, "Resolution timed out");
        const auto result = future.get();
        Require(result && result->size() == 1 && !result->front().configurationConflict &&
                result->front().settings.accessMethod == "official_api", "Could not resolve the conflict");
        const auto oldChoice = db.execSqlSync("SELECT id FROM source_instances WHERE provider_type='reddit' AND archived_configuration=1 AND access_method='offline'");
        Require(oldChoice.size() == 1, "Resolving the conflict lost the previously active configuration");
        Reject([&] { migrated.Client().execSqlSync("DELETE FROM source_instances WHERE name = 'Reddit'"); },
               "Provider with dependent discovery sources was deleted");
        Require(rows[0]["access_method"].as<std::string>() == "offline" && rows[0]["retriever"].as<std::string>() == "chromium" &&
            rows[1]["access_method"].as<std::string>() == "official_api" && rows[2]["access_method"].as<std::string>() == "public_web",
            "Access migration changed approved modes or unrelated providers");
    }
    const auto catalogMigrationPath = temporary.Path() / "catalog-migration.db";
    {
        auto legacy = drogon::orm::DbClient::newSqlite3Client("filename=" + catalogMigrationPath.string(), 1);
        legacy->execSqlSync("CREATE TABLE schema_migrations (version INTEGER PRIMARY KEY, applied_at TEXT NOT NULL DEFAULT CURRENT_TIMESTAMP)");
        const std::array migrations{Migration{1, {}}, SourceInstancesMigration, InferenceProvidersMigration,
            InferenceTasksMigration, SourceRetrieversMigration, RedditDevvitMigration, CatalogMigration,
            RetrievalSettingsMigration};
        for (const auto& migration : migrations)
        {
            for (const auto& statement : migration.statements) legacy->execSqlSync(statement);
            legacy->execSqlSync("INSERT INTO schema_migrations(version) VALUES (?)", migration.version);
        }
        legacy->execSqlSync("INSERT INTO source_instances(provider_type,name,enabled,searchable,retriever,retrieval_options) "
                            "VALUES ('ao3','Archive',1,0,'curl',?)", std::string(R"({"maxHTTPRequests":3})"));
        legacy->execSqlSync("INSERT INTO stories(id,title,searchable_title,searchable_authors,authors) "
                            "VALUES ('018f0000-0000-7000-8000-000000000001','Example','example','[]','[]')");
        legacy->execSqlSync("INSERT INTO publications(id,story_id,provider_type,external_id,canonical_url,metadata,retrieved_at) "
                            "VALUES ('018f0000-0000-7000-8000-000000000002','018f0000-0000-7000-8000-000000000001',"
                            "'ao3','77','https://archiveofourown.org/works/77','{}','2026-12-01')");
        legacy->execSqlSync("INSERT INTO library_stories(library_id,story_id) VALUES ('default','018f0000-0000-7000-8000-000000000001')");
        legacy->closeAll();
    }
    {
        DatabaseService migrated(catalogMigrationPath);
        auto& db = migrated.Client();
        const auto publication = db.execSqlSync("SELECT p.id, p.story_id, p.canonical_url, p.metadata FROM publications p "
                                               "JOIN library_stories l ON p.story_id = l.story_id WHERE l.library_id = 'default'");
        Require(publication.size() == 1 &&
                publication[0][0].as<std::string>() == "018f0000-0000-7000-8000-000000000002" &&
                publication[0][1].as<std::string>() == "018f0000-0000-7000-8000-000000000001" &&
                publication[0][2].as<std::string>() == "https://archiveofourown.org/works/77" &&
                publication[0][3].as<std::string>() == "{}", "Migration changed existing catalog identity or metadata");
        const auto settings = db.execSqlSync("SELECT retriever, json_extract(retrieval_options,'$.maxHTTPRequests'), archived_configuration FROM source_instances");
        Require(settings[0][0].as<std::string>() == "curl" && settings[0][1].as<int>() == 3 &&
                settings[0][2].as<int>() == 0, "Migration changed retrieval settings or did not preserve the provider");
    }
    spdlog::info("Database tests passed");
}
} // namespace Scriptorium::Tests

int main()
{
    trantor::Logger::enableSpdLog(spdlog::default_logger());
    try { Scriptorium::Tests::Run(); return EXIT_SUCCESS; }
    catch (const std::exception& error) { spdlog::error("{}", error.what()); return EXIT_FAILURE; }
}
