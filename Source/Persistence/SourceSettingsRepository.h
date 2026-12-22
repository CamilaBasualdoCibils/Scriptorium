#pragma once

#include "Settings/DiscoverySource.h"

#include <drogon/orm/DbClient.h>

#include <functional>
#include <vector>

namespace Scriptorium {

class SourceSettingsRepository {
public:
    using Rows = std::vector<SourceInstance>;
    // Null means the SQL operation failed. Empty rows mean no matching record.
    using Completion = std::function<void(std::optional<Rows>)>;

    explicit SourceSettingsRepository(drogon::orm::DbClient& client) : client_(client) {}
    void List(Completion complete) const;
    using DiscoveryMutation = std::function<void(bool, std::optional<SourceInstanceId>)>;
    using DiscoveryRows = std::vector<DiscoverySource>;
    void ListDiscovery(std::function<void(std::optional<DiscoveryRows>)> complete) const;
    void GetProvider(const std::string& providerId, Completion complete) const;
    void SaveDiscovery(std::optional<SourceInstanceId> id, std::string providerId, std::string name,
                       bool enabled, std::string subreddit, std::string flair, std::string matchMode,
                       unsigned maxCandidates, std::optional<std::string> searchInferenceId, DiscoveryMutation complete) const;
    void DeleteDiscovery(SourceInstanceId id, DiscoveryMutation complete) const;
    void HasDependencies(SourceInstanceId id, std::function<void(std::optional<bool>)> complete) const;
    void Get(SourceInstanceId id, Completion complete) const;
    void Create(const SourceSettings& settings, Completion complete) const;
    void Update(SourceInstanceId id, const SourceSettings& settings, Completion complete,
                bool updateRetrieval = true, bool updateCurl = true, bool updateImpersonate = true) const;
    void ConfigurationChoices(SourceInstanceId id, Completion complete) const;
    void ResolveConfiguration(SourceInstanceId id, SourceInstanceId choice, Completion complete) const;
    void Delete(SourceInstanceId id, Completion complete) const;

private:
    drogon::orm::DbClient& client_;
};

} // namespace Scriptorium
