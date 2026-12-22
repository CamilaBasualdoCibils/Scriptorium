#include "DatabaseService.h"
#include "Migrations/SourceInstances.h"
#include "Migrations/InferenceProviders.h"
#include "Migrations/InferenceTasks.h"
#include "Migrations/SourceRetrievers.h"
#include "Migrations/RedditDevvit.h"
#include "Migrations/Catalog.h"
#include "Migrations/RetrievalSettings.h"
#include "Migrations/ProviderArchitecture.h"
#include "Migrations/PlatformProviders.h"

#include <spdlog/spdlog.h>

#include <array>
#include <chrono>
#include <future>
#include <cerrno>
#include <fcntl.h>
#include <sys/stat.h>
#include <system_error>
#include <unistd.h>
#include <stdexcept>
#include <string_view>

namespace Scriptorium {
namespace {
using namespace std::chrono_literals;

constexpr std::string_view MigrationTable =
    "CREATE TABLE IF NOT EXISTS schema_migrations ("
    "version INTEGER PRIMARY KEY CHECK(version > 0), "
    "applied_at TEXT NOT NULL DEFAULT CURRENT_TIMESTAMP)";

const std::array InitialMigrations{
    Migration{1, {}}, SourceInstancesMigration, InferenceProvidersMigration, InferenceTasksMigration, SourceRetrieversMigration, RedditDevvitMigration, CatalogMigration, RetrievalSettingsMigration, ProviderArchitectureMigration, PlatformProvidersMigration
};

std::string ConnectionInfo(const std::filesystem::path& path)
{
    // Drogon's filename connection parameter accepts single-quoted values with
    // backslash escaping. Keep the entire absolute path inside the value.
    std::string info = "filename='";
    for (const auto c : path.string())
    {
        if (c == '\\' || c == '\'') info += '\\';
        info += c;
    }
    info += '\'';
    return info;
}

void CheckDatabaseFile(const std::filesystem::path& path)
{
    // Preflight access before handing the path to Drogon (whose failed SQLite
    // connection initialization otherwise enters its reconnect machinery).
    // O_CREAT without O_TRUNC preserves every existing database.
    const int fd = ::open(path.c_str(), O_RDWR | O_CREAT | O_NOFOLLOW | O_CLOEXEC | O_NONBLOCK, 0600);
    if (fd < 0) throw std::system_error(errno, std::generic_category(), "Open SQLite database");
    struct stat status{};
    const int result = ::fstat(fd, &status);
    const int error = errno;
    ::close(fd);
    if (result < 0) throw std::system_error(error, std::generic_category(), "Inspect SQLite database");
    if (!S_ISREG(status.st_mode)) throw std::runtime_error("SQLite database must be a regular file");
}

int ReadInt(drogon::orm::DbClient& client, const std::string& sql)
{
    const auto rows = client.execSqlSync(sql);
    if (rows.size() != 1) throw std::runtime_error("Unexpected SQLite pragma or aggregate result");
    return rows[0][0].as<int>();
}
} // namespace

DatabaseService::DatabaseService(const std::filesystem::path& path)
{
    try
    {
        CheckDatabaseFile(path);
        // Drogon's SQLite client has no per-connection initialization callback.
        // A single connection guarantees that all SQL uses the verified settings
        // and serializes writers. Its own worker thread handles async requests.
        client_ = drogon::orm::DbClient::newSqlite3Client(ConnectionInfo(path), 1);
        client_->setTimeout(15.0);

        client_->execSqlSync("PRAGMA busy_timeout = 5000");
        if (ReadInt(*client_, "PRAGMA busy_timeout") != 5000)
            throw std::runtime_error("SQLite busy timeout was not applied");

        client_->execSqlSync("PRAGMA foreign_keys = ON");
        if (ReadInt(*client_, "PRAGMA foreign_keys") != 1)
            throw std::runtime_error("SQLite foreign key enforcement was not enabled");

        const auto mode = client_->execSqlSync("PRAGMA journal_mode = WAL");
        if (mode.size() != 1 || mode[0][0].as<std::string>() != "wal")
            throw std::runtime_error("SQLite WAL mode is unavailable; use a writable local filesystem");

        spdlog::info("SQLite initialized at {} (WAL, foreign keys, busy timeout 5000 ms)", path.string());
        ApplyMigrations(InitialMigrations);
    }
    catch (const std::exception& error)
    {
        if (client_) client_->closeAll();
        throw std::runtime_error("Database initialization failed at " + path.string() + ": " + error.what());
    }
}

DatabaseService::~DatabaseService()
{
    // Drain the SQLite worker while this thread still owns the client.
    client_->closeAll();
}

void DatabaseService::StartupTransaction(const std::function<void(drogon::orm::Transaction&)>& action)
{
    auto committed = std::make_shared<std::promise<bool>>();
    auto result = committed->get_future();
    auto transaction = client_->newTransaction(
        [committed](bool success) { committed->set_value(success); },
        drogon::orm::TransactionType::Immediate);
    try
    {
        action(*transaction);
    }
    catch (...)
    {
        transaction->rollback();
        transaction.reset();
        // The single connection services this only once rollback releases it.
        // Preserve the original migration failure if the barrier also fails.
        try { client_->execSqlSync("SELECT 1"); }
        catch (const std::exception& error) { spdlog::error("Rollback verification failed: {}", error.what()); }
        throw;
    }

    // Drogon commits when the transaction's final owner is released.
    transaction.reset();
    if (result.wait_for(20s) != std::future_status::ready || !result.get())
        throw std::runtime_error("SQLite migration commit failed or timed out");
}

void DatabaseService::ApplyMigrations(std::span<const Migration> migrations)
{
    int previous = 0;
    for (const auto& migration : migrations)
    {
        if (migration.version != previous + 1)
            throw std::invalid_argument("Migrations must be consecutive and start at version 1");
        previous = migration.version;
    }
    if (migrations.empty()) throw std::invalid_argument("No schema migrations defined");

    for (const auto& migration : migrations)
    {
        bool applied = false;
        try
        {
            StartupTransaction([&](drogon::orm::Transaction& transaction) {
                // Bootstrap the bookkeeping table inside the first transaction.
                // A concurrent startup is serialized by BEGIN IMMEDIATE.
                if (migration.version == 1 &&
                    ReadInt(transaction, "SELECT COUNT(*) FROM sqlite_master "
                                         "WHERE type='table' AND name='schema_migrations'") == 0)
                    transaction.execSqlSync(std::string(MigrationTable));

                const auto rows = transaction.execSqlSync("SELECT version FROM schema_migrations ORDER BY version");
                int expected = 1;
                for (const auto& row : rows)
                {
                    if (row[0].as<int>() != expected++)
                        throw std::runtime_error("Database migration history has a gap");
                }
                const int current = expected - 1;
                if (current > migrations.back().version)
                    throw std::runtime_error("Database schema is newer than this application");
                if (current >= migration.version) return;
                if (current != migration.version - 1)
                    throw std::runtime_error("Database schema migration is out of order");

                for (const auto& statement : migration.statements)
                    transaction.execSqlSync(statement);
                transaction.execSqlSync("INSERT INTO schema_migrations(version) VALUES (?)", migration.version);
                applied = true;
            });
        }
        catch (const std::exception& error)
        {
            throw std::runtime_error("Migration " + std::to_string(migration.version) + " failed: " + error.what());
        }
        if (applied) spdlog::info("Applied schema migration {}", migration.version);
    }
}

} // namespace Scriptorium
