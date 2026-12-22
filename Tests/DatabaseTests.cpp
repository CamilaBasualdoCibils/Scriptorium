#include "Persistence/DatabaseService.h"
#include "Persistence/Migrations/SourceInstances.h"
#include "Persistence/Migrations/InferenceProviders.h"
#include "Persistence/Migrations/InferenceTasks.h"
#include "Persistence/Migrations/SourceRetrievers.h"
#include "Persistence/Migrations/RedditDevvit.h"
#include "Persistence/Migrations/Catalog.h"
#include "Persistence/Migrations/RetrievalSettings.h"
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
        Require(client.execSqlSync("SELECT COUNT(*) FROM schema_migrations")[0][0].as<int>() == 8, "Startup migrations not recorded");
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
            Migration{9, {"CREATE TABLE rollback_test (id INTEGER PRIMARY KEY)",
                          "INSERT INTO rollback_test VALUES (1)",
                          "INVALID SQL"}}
        };
        Reject([&] { database.ApplyMigrations(migrations); }, "Failing migration succeeded");
        Require(client.execSqlSync("SELECT COUNT(*) FROM schema_migrations")[0][0].as<int>() == 8,
                "Failed migration was recorded");
        Require(client.execSqlSync("SELECT COUNT(*) FROM sqlite_master WHERE name='rollback_test'")[0][0].as<int>() == 0,
                "Failed migration DDL was not rolled back");
    }
    {
        DatabaseService database(path);
        auto& client = database.Client();
        Require(client.execSqlSync("SELECT value FROM test_parent WHERE id=1")[0][0].as<std::string>() == "persistent",
                "Record did not survive restart");
        Require(client.execSqlSync("SELECT COUNT(*) FROM schema_migrations")[0][0].as<int>() == 8, "Migration reran on restart");
        Require(client.execSqlSync("PRAGMA foreign_keys")[0][0].as<int>() == 1, "Foreign keys disabled after restart");
        const std::array alreadyApplied{Migration{1, {"INVALID SQL"}}, Migration{2, {"INVALID SQL"}}, Migration{3, {"INVALID SQL"}}, Migration{4, {"INVALID SQL"}}, Migration{5, {"INVALID SQL"}}, Migration{6, {"INVALID SQL"}}, Migration{7, {"INVALID SQL"}}, Migration{8, {"INVALID SQL"}}};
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
        Require(client.execSqlSync("SELECT COUNT(*) FROM schema_migrations")[0][0].as<int>() == 8,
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
        legacy->execSqlSync("INSERT INTO source_instances(provider_type,name,enabled,searchable,subreddit,retriever,access_method) VALUES ('reddit','Web',1,1,'HFY','chromium','public_web'),('reddit','API',1,1,'HFY','curl','official_api'),('royalroad','RR',1,1,'','curl','public_web')");
        legacy->closeAll();
    }
    {
        DatabaseService migrated(accessMigrationPath);
        const auto rows = migrated.Client().execSqlSync("SELECT access_method,retriever FROM source_instances ORDER BY id");
        Require(rows[0]["access_method"].as<std::string>() == "offline" && rows[0]["retriever"].as<std::string>() == "chromium" &&
            rows[1]["access_method"].as<std::string>() == "official_api" && rows[2]["access_method"].as<std::string>() == "public_web",
            "Access migration changed approved modes or unrelated providers");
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
