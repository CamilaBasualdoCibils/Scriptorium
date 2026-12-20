#include "RoyalRoadSearch.h"

#include <trantor/utils/ConcurrentTaskQueue.h>
#include <spdlog/spdlog.h>
#include <atomic>
#include <cstdlib>

namespace Scriptorium {

ProviderSearchOperation MakeRoyalRoadSearch(Retrieve fixture)
{
    auto busy = std::make_shared<std::atomic_bool>(false);
    return [fixture = std::move(fixture), busy](const SearchRequest& search, ProviderSearchCompletion complete) {
        const auto* approved = std::getenv("SCRIPTORIUM_ROYALROAD_APPROVED");
        if (!fixture && (!approved || std::string_view(approved) != "1"))
            return complete(ProviderSearchPage{{}, false, "Approved Royal Road access is not configured.", true}, {});
        if (busy->exchange(true))
            return complete(std::nullopt, "Royal Road search is busy. Try again shortly.");
        auto run = [search, fixture, busy, complete = std::move(complete)] {
            std::optional<ProviderSearchPage> page;
            std::string error;
            try
            {
                RetrieverRequest request;
                request.url = std::string(RoyalRoadOrigin) + "/fictions/search?title=" + EncodeQuery(search.query) +
                    "&globalFilters=true&page=" + std::to_string(search.page);
                request.headers = {{"Accept", "text/html"}};
                const auto* browser = FindRetriever(search.retriever);
                if (!browser || !browser->renderedDom) request.headers.emplace_back("User-Agent", "Scriptorium/0.1 (fiction discovery)");
                request.deadline = std::chrono::steady_clock::now() + std::chrono::seconds(8);
                request.cancellation = search.cancellation;
                const auto& retriever = fixture ? fixture : search.retrieve;
                if (!retriever) throw std::runtime_error("Selected retriever unavailable.");
                const auto result = retriever(request);
                if (const auto* failure = std::get_if<RetrieverError>(&result)) error = failure->message;
                else
                {
                    const auto& reply = std::get<RetrieverResponse>(result);
                    page = ParseRoyalRoadSearch(reply.renderedHtml ? *reply.renderedHtml : reply.body);
                }
            }
            catch (const std::exception&)
            {
                error = "Royal Road returned an unexpected search page.";
                spdlog::warn("Royal Road search failed to parse a response.");
            }
            busy->store(false);
            complete(std::move(page), std::move(error));
        };
        if (fixture) run();
        else
        {
            static trantor::ConcurrentTaskQueue queue(1, "royalroad-search");
            queue.runTaskInQueue(std::move(run));
        }
    };
}

} // namespace Scriptorium
