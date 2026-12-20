#include "Persistence/DatabaseService.h"
#include "Persistence/Migrations/SourceInstances.h"
#include "Persistence/Migrations/InferenceProviders.h"
#include "Persistence/Migrations/InferenceTasks.h"
#include "Persistence/Migrations/SourceRetrievers.h"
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
        Require(client.execSqlSync("SELECT COUNT(*) FROM schema_migrations")[0][0].as<int>() == 5, "Startup migrations not recorded");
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
            Migration{6, {"CREATE TABLE rollback_test (id INTEGER PRIMARY KEY)",
                          "INSERT INTO rollback_test VALUES (1)",
                          "INVALID SQL"}}
        };
        Reject([&] { database.ApplyMigrations(migrations); }, "Failing migration succeeded");
        Require(client.execSqlSync("SELECT COUNT(*) FROM schema_migrations")[0][0].as<int>() == 5,
                "Failed migration was recorded");
        Require(client.execSqlSync("SELECT COUNT(*) FROM sqlite_master WHERE name='rollback_test'")[0][0].as<int>() == 0,
                "Failed migration DDL was not rolled back");
    }
    {
        DatabaseService database(path);
        auto& client = database.Client();
        Require(client.execSqlSync("SELECT value FROM test_parent WHERE id=1")[0][0].as<std::string>() == "persistent",
                "Record did not survive restart");
        Require(client.execSqlSync("SELECT COUNT(*) FROM schema_migrations")[0][0].as<int>() == 5, "Migration reran on restart");
        Require(client.execSqlSync("PRAGMA foreign_keys")[0][0].as<int>() == 1, "Foreign keys disabled after restart");
        const std::array alreadyApplied{Migration{1, {"INVALID SQL"}}, Migration{2, {"INVALID SQL"}}, Migration{3, {"INVALID SQL"}}, Migration{4, {"INVALID SQL"}}, Migration{5, {"INVALID SQL"}}};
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
        Require(client.execSqlSync("SELECT COUNT(*) FROM schema_migrations")[0][0].as<int>() == 5,
                "Version 1 database did not upgrade");
        Require(client.execSqlSync("SELECT COUNT(*) FROM source_instances")[0][0].as<int>() == 0,
                "Migrated source table should be empty");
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
