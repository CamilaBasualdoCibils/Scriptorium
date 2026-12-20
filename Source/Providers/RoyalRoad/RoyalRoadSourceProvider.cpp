#include "RoyalRoadSearch.h"

#include <spdlog/spdlog.h>
#include <atomic>
#include <stdexcept>

namespace Scriptorium {

ProviderSearchOperation MakeRoyalRoadSearch(SearchTransport transport)
{
    auto busy = std::make_shared<std::atomic_bool>(false);
    return [transport = std::move(transport), busy](const SearchRequest& search, ProviderSearchCompletion complete) {
        if (busy->exchange(true))
            return complete(std::nullopt, "Royal Road search is busy. Try again shortly.");

        auto request = drogon::HttpRequest::newHttpRequest();
        request->setMethod(drogon::Get);
        request->setPath("/fictions/search");
        request->setParameter("title", search.query);
        request->setParameter("globalFilters", "true");
        request->setParameter("page", std::to_string(search.page));
        request->addHeader("Accept", "text/html");
        request->addHeader("User-Agent", "Scriptorium/0.1 (fiction discovery)");

        transport(request, [busy, complete = std::move(complete)](drogon::ReqResult result, const drogon::HttpResponsePtr& response) {
            busy->store(false);
            if (result != drogon::ReqResult::Ok || !response)
            {
                spdlog::warn("Royal Road search transport failed: {}", static_cast<int>(result));
                return complete(std::nullopt, "Royal Road did not respond. Try again shortly.");
            }
            const auto status = response->statusCode();
            if (status != drogon::k200OK)
            {
                spdlog::warn("Royal Road search returned HTTP {}", static_cast<int>(status));
                if (status == 401 || status == 403 || status == 429)
                    return complete(std::nullopt, "Royal Road blocked or limited this request.");
                return complete(std::nullopt, "Royal Road search returned HTTP " + std::to_string(status) + ".");
            }
            ProviderSearchPage page;
            try
            {
                if (response->contentType() != drogon::CT_TEXT_HTML)
                    throw std::runtime_error("Expected a text/html response");
                page = ParseRoyalRoadSearch(response->body());
            }
            catch (const std::exception& error)
            {
                spdlog::warn("Royal Road search response could not be parsed: {}", error.what());
                return complete(std::nullopt, "Royal Road returned an unexpected search page.");
            }
            complete(std::move(page), {});
        }, 8.0);
    };
}

SearchTransport MakeRoyalRoadHttpTransport()
{
    return [](const drogon::HttpRequestPtr& request, drogon::HttpReqCallback callback, double timeout) {
        auto client = drogon::HttpClient::newHttpClient(RoyalRoadOrigin);
        // Drogon does not follow redirects. Use the fixed HTTPS origin with verified TLS.
        client->sendRequest(request, [client, callback = std::move(callback)](
            drogon::ReqResult result, const drogon::HttpResponsePtr& response) {
            callback(result, response);
        }, timeout);
    };
}

} // namespace Scriptorium
