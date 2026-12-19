#pragma once

#include <drogon/orm/DbClient.h>

#include <filesystem>
#include <span>
#include <string>
#include <vector>

namespace Scriptorium {

struct Migration {
    int version;
    std::vector<std::string> statements;
};

class DatabaseService {
public:
    explicit DatabaseService(const std::filesystem::path& path);
    ~DatabaseService();
    DatabaseService(const DatabaseService&) = delete;
    DatabaseService& operator=(const DatabaseService&) = delete;

    // For application repositories: use Drogon's async SQL/transaction API
    // on this client; do not block HTTP event-loop threads.
    drogon::orm::DbClient& Client() const { return *client_; }

    // Startup only, before publishing the client to request handlers. Each
    // migration contains individual statements and MUST NOT manage transactions.
    void ApplyMigrations(std::span<const Migration> migrations);

private:
    void StartupTransaction(const std::function<void(drogon::orm::Transaction&)>& action);
    drogon::orm::DbClientPtr client_;
};
} // namespace Scriptorium
