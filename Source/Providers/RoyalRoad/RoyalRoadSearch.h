#pragma once

#include "Discovery/Search.h"

#include <drogon/HttpClient.h>
#include <functional>

namespace Scriptorium {

inline constexpr auto RoyalRoadOrigin = "https://www.royalroad.com";

using SearchTransport = std::function<void(const drogon::HttpRequestPtr&, drogon::HttpReqCallback, double)>;

ProviderSearchPage ParseRoyalRoadSearch(std::string_view html);
ProviderSearchOperation MakeRoyalRoadSearch(SearchTransport transport);
SearchTransport MakeRoyalRoadHttpTransport();

} // namespace Scriptorium
