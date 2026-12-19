#include "Persistence/DatabaseService.h"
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
        Require(client.execSqlSync("SELECT COUNT(*) FROM schema_migrations")[0][0].as<int>() == 1, "Initial migration not recorded");
        client.execSqlSync("CREATE TABLE test_parent(id INTEGER PRIMARY KEY, value TEXT NOT NULL)");
        client.execSqlSync("CREATE TABLE test_child(parent_id INTEGER REFERENCES test_parent(id))");
        client.execSqlAsyncFuture("INSERT INTO test_parent VALUES (?, ?)", 1, std::string("persistent")).get();
        Reject([&] { client.execSqlSync("INSERT INTO test_child VALUES (99)"); }, "Foreign key violation accepted");

        const std::array migrations{
            Migration{1, {"THIS MUST NEVER RUN"}},
            Migration{2, {"CREATE TABLE rollback_test (id INTEGER PRIMARY KEY)",
                          "INSERT INTO rollback_test VALUES (1)",
                          "INVALID SQL"}}
        };
        Reject([&] { database.ApplyMigrations(migrations); }, "Failing migration succeeded");
        Require(client.execSqlSync("SELECT COUNT(*) FROM schema_migrations")[0][0].as<int>() == 1,
                "Failed migration was recorded");
        Require(client.execSqlSync("SELECT COUNT(*) FROM sqlite_master WHERE name='rollback_test'")[0][0].as<int>() == 0,
                "Failed migration DDL was not rolled back");
    }
    {
        DatabaseService database(path);
        auto& client = database.Client();
        Require(client.execSqlSync("SELECT value FROM test_parent WHERE id=1")[0][0].as<std::string>() == "persistent",
                "Record did not survive restart");
        Require(client.execSqlSync("SELECT COUNT(*) FROM schema_migrations")[0][0].as<int>() == 1, "Migration reran on restart");
        Require(client.execSqlSync("PRAGMA foreign_keys")[0][0].as<int>() == 1, "Foreign keys disabled after restart");
        const std::array alreadyApplied{Migration{1, {"INVALID SQL"}}};
        database.ApplyMigrations(alreadyApplied); // Should skip it, not execute the invalid SQL.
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
