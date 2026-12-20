#pragma once

#include "Persistence/SourceSettingsRepository.h"
#include "Discovery/Search.h"
#include <drogon/drogon.h>

namespace Scriptorium {

class SearchController {
public:
    SearchController(drogon::orm::DbClient& client, ProviderSearchOperations providers);
    void Handle(const drogon::HttpRequestPtr& request, const drogon::AdviceCallback& respond) const;

private:
    SourceSettingsRepository sources_;
    ProviderSearchOperations providers_;
};

} // namespace Scriptorium
