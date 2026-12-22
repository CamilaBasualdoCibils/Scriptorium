#pragma once

#include "Catalog/Identity.h"
#include "Catalog/PublicationMetadata.h"

#include <drogon/orm/DbClient.h>

namespace Scriptorium {

struct CatalogQuery {
    bool libraryOnly{};
    std::string text;
    std::string status;
    bool titleOrder{};
    unsigned page{1};
};

// Synchronous operations run on the catalog worker, outside HTTP event loops.
class CatalogRepository {
public:
    explicit CatalogRepository(drogon::orm::DbClient& client) : client_(client) {}
    Json::Value List(const CatalogQuery& query) const;
    std::optional<Json::Value> Relationships(StoryID id) const;
    Json::Value Import(const PublicationMetadata& metadata, const std::string& retrievedAt, std::optional<std::string> providerId = {}) const;
    std::optional<Json::Value> AddToLibrary(StoryID id) const;

private:
    drogon::orm::DbClient& client_;
};

} // namespace Scriptorium
