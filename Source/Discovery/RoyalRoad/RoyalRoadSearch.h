#pragma once

#include "Discovery/Search.h"

#include <functional>

namespace Scriptorium {

inline constexpr auto RoyalRoadOrigin = "https://www.royalroad.com";


ProviderSearchPage ParseRoyalRoadSearch(std::string_view html);
ProviderSearchOperation MakeRoyalRoadSearch(Retrieve fixture = {});

} // namespace Scriptorium
