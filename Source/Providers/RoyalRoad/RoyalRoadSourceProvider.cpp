#include "Catalog/ImportProvider.h"
#include <regex>

namespace Scriptorium {

ImportProvider MakeRoyalRoadImportProvider()
{
    return {"royalroad", "Royal Road", [](auto host, const auto& url) {
        if (host != "royalroad.com" && host != "www.royalroad.com") return UrlMatch::None;
        static const std::regex fiction(R"(https://(?:www\.)?royalroad\.com/fiction/[1-9][0-9]{0,17}(?:/[a-z0-9_-]+)?/?(?:[?#].*)?)", std::regex::icase);
        return std::regex_match(url, fiction) ? UrlMatch::Supported : UrlMatch::PlatformOnly;
    }, {}};
}

} // namespace Scriptorium
