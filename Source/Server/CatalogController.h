#pragma once

#include "Catalog/ImportService.h"

#include <drogon/drogon.h>
#include <trantor/utils/ConcurrentTaskQueue.h>
#include <atomic>

namespace Scriptorium {

class CatalogController {
public:
    explicit CatalogController(drogon::orm::DbClient& client, Retrieve fixture = {});
    ~CatalogController();
    bool Handle(const drogon::HttpRequestPtr& request, const drogon::AdviceCallback& respond);

private:
    void Enqueue(std::string_view name, const drogon::AdviceCallback& respond, std::function<Json::Value()> operation);
    CatalogRepository catalog_;
    ImportService imports_;
    std::atomic_uint queued_{};
    trantor::ConcurrentTaskQueue databaseWorker_{2, "catalog"};
    trantor::ConcurrentTaskQueue analysisWorker_{1, "Import metadata"};
};

} // namespace Scriptorium
