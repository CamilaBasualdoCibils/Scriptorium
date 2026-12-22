#pragma once

#include "Persistence/CatalogRepository.h"
#include "Persistence/SourceSettingsRepository.h"
#include "Persistence/InferenceSettingsRepository.h"
#include "ImportProvider.h"

#include <mutex>
#include <unordered_map>

namespace Scriptorium {

class ImportService {
public:
    using Clock = std::chrono::steady_clock;
    explicit ImportService(drogon::orm::DbClient& client, Retrieve fixture = {},
                           std::function<Clock::time_point()> now = Clock::now,
                           std::vector<ImportProvider> providers = {});

    // At most one network analysis at a time. Reserve on the HTTP thread so
    // cancellation can address even an analysis waiting to start on the worker.
    bool Start(std::string owner, std::string operation);
    void Cancel(const std::string& owner, const std::string& operation);
    void Stop();
    Json::Value Analyze(const std::string& owner, const std::string& operation, const std::string& url);
    bool Discard(const std::string& owner, const std::string& id);
    std::optional<Json::Value> Confirm(const std::string& owner, const std::string& id);

private:
    struct Analysis {
        std::string owner, operation;
        std::stop_source stop;
    };

    struct Preview {
        std::string owner, operation, retrievedAt;
        SourceInstanceId source;
        std::string providerType;
        PublicationMetadata metadata;
        Clock::time_point expires;
    };

    SourceInstance EligibleSource(const ImportProvider& provider, std::optional<SourceInstanceId> id = std::nullopt) const;
    void Expire();
    SourceSettingsRepository sources_;
    CatalogRepository catalog_;
    InferenceSettingsRepository inference_;
    std::vector<ImportProvider> providers_;
    Retrieve fixture_;
    std::function<Clock::time_point()> now_;
    std::mutex mutex_;
    std::optional<Analysis> analysis_;
    std::unordered_map<std::string, Preview> previews_;
};

} // namespace Scriptorium
