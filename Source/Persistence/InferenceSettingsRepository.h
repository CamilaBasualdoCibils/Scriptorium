#pragma once

#include <drogon/orm/DbClient.h>
#include <cstdint>

namespace Scriptorium {

class InferenceSettingsRepository {
public:
    explicit InferenceSettingsRepository(drogon::orm::DbClient& client) : client_(client) {}

    template <typename Success, typename Failure>
    void Get(Success success, Failure failure) const
    {
        client_.execSqlAsync("SELECT revision, providers FROM inference_settings WHERE id = 1",
                             std::move(success), std::move(failure));
    }

    template <typename Success, typename Failure>
    void Save(std::int64_t revision, const std::string& providers, Success success, Failure failure) const
    {
        client_.execSqlAsync("UPDATE inference_settings SET revision = revision + 1, providers = ? "
                             "WHERE id = 1 AND revision = ? RETURNING revision, providers",
                             std::move(success), std::move(failure), providers, revision);
    }

private:
    drogon::orm::DbClient& client_;
};

} // namespace Scriptorium
