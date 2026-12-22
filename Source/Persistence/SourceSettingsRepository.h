#pragma once

#include "Settings/SourceInstance.h"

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
    void Get(SourceInstanceId id, Completion complete) const;
    void Create(const SourceSettings& settings, Completion complete) const;
    void Update(SourceInstanceId id, const SourceSettings& settings, Completion complete,
                bool updateRetrieval = true, bool updateCurl = true, bool updateImpersonate = true) const;
    void Delete(SourceInstanceId id, Completion complete) const;

private:
    drogon::orm::DbClient& client_;
};

} // namespace Scriptorium
