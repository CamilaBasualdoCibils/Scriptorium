#pragma once

#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace Scriptorium {
bool RedditAccessConfigured(std::string_view accessMethod = "official_api");
std::vector<std::pair<std::string, std::string>> RedditApiHeaders();
}
