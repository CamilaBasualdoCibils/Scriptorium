#pragma once

#include "Discovery/Search.h"
#include <drogon/orm/DbClient.h>

namespace Scriptorium {

ProviderSearchOperation MakeRedditDiscovery(drogon::orm::DbClient& client);

} // namespace Scriptorium
