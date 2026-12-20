#include "Search.h"
#include "Providers/SourceProviderRegistry.h"

#include <algorithm>
#include <atomic>
#include <memory>
#include <stdexcept>
#include <unordered_map>

namespace Scriptorium {

SearchAvailability GetSearchAvailability(const SourceInstance& source)
{
    if (!source.settings.enabled || !source.settings.searchable) return SearchAvailability::Disabled;
    const auto* provider = FindSourceProvider(source.settings.providerType);
    if (provider && provider->searchImplemented) return SearchAvailability::Available;
    return SearchAvailability::NotImplemented;
}

std::string_view SearchAvailabilityCode(SearchAvailability availability)
{
    switch (availability)
    {
        case SearchAvailability::Available: return "available";
        case SearchAvailability::Disabled: return "disabled";
        case SearchAvailability::NotImplemented: return "not_implemented";
    }
    throw std::logic_error("Unknown search availability");
}

std::vector<SearchResultGroup> GroupSearchHits(std::vector<PublicationCandidate> hits, std::size_t limit)
{
    std::vector<SearchResultGroup> results;
    std::unordered_map<std::string, std::size_t> indices;
    for (auto& hit : hits)
    {
        auto id = hit.providerType + ":" + hit.externalWorkId;
        if (const auto found = indices.find(id); found != indices.end())
        {
            auto& sources = results[found->second].publications.front().sources;
            for (auto& source : hit.sources)
                if (std::ranges::none_of(sources, [&](const auto& existing) { return existing.id == source.id; }))
                    sources.push_back(std::move(source));
        }
        else if (results.size() < limit)
        {
            indices.emplace(id, results.size());
            results.push_back({std::move(id), {std::move(hit)}});
        }
    }
    return results;
}

SearchResponse ResolveSearchSources(const SearchRequest& request, std::span<const SourceInstance> configured)
{
    SearchResponse response;
    for (const auto id : request.sources)
    {
        const auto source = std::ranges::find(configured, id, &SourceInstance::id);
        if (source == configured.end()) throw std::invalid_argument("Unknown source instance: " + std::to_string(id));
        const auto availability = GetSearchAvailability(*source);
        if (availability != SearchAvailability::Available)
            throw std::invalid_argument("Search unavailable for " + source->settings.name + " (" +
                                        std::string(SearchAvailabilityCode(availability)) + ").");
    }

    for (const auto& source : configured)
    {
        if (GetSearchAvailability(source) != SearchAvailability::Available) continue;
        if (!request.sources.empty() && std::ranges::find(request.sources, source.id) == request.sources.end()) continue;
        response.sourceStatuses.push_back({source.id, source.settings.name, "available", {}, source.settings.providerType});
    }
    return response;
}

namespace {

struct SearchBatch {
    std::string providerType;
    std::vector<std::size_t> statuses;
    std::vector<SearchSource> sources;
    std::optional<ProviderSearchPage> page;
};

struct PendingSearch {
    SearchResponse response;
    std::vector<SearchBatch> batches;
    SearchCompletion complete;
    std::atomic_size_t remaining{};

    void Receive(std::size_t index, std::optional<ProviderSearchPage> result, const std::string& error,
                 std::size_t limit, unsigned page)
    {
        auto& batch = batches[index];
        for (const auto statusIndex : batch.statuses)
        {
            auto& status = response.sourceStatuses[statusIndex];
            status.status = !result ? "failed" : result->hits.empty() ? "empty" : "success";
            if (!result) status.message = error;
        }
        batch.page = std::move(result);
        if (remaining.fetch_sub(1) != 1) return;

        std::vector<PublicationCandidate> hits;
        for (auto& completed : batches)
        {
            if (!completed.page) continue;
            if (completed.page->hasNextPage && page < 25) response.nextPage = page + 1;
            for (auto& hit : completed.page->hits)
            {
                hit.sources = completed.sources;
                hits.push_back(std::move(hit));
            }
        }
        response.results = GroupSearchHits(std::move(hits), limit);
        complete(std::move(response));
    }
};

} // namespace

void RunSearch(const SearchRequest& request, SearchResponse response,
               const ProviderSearchOperations& providers, SearchCompletion complete)
{
    constexpr std::size_t maxParallelProviders = 4;
    auto pending = std::make_shared<PendingSearch>();
    pending->response = std::move(response);
    pending->complete = std::move(complete);

    // Instances of one provider share a single request for the same query and
    // page. Batches retain configured order even if responses arrive out of order.
    auto& statuses = pending->response.sourceStatuses;
    for (std::size_t index = 0; index < statuses.size(); ++index)
    {
        auto& status = statuses[index];
        if (status.status != "available") continue;
        auto& batches = pending->batches;
        auto batch = std::ranges::find(batches, status.providerType, &SearchBatch::providerType);
        if (batch == batches.end())
        {
            if (!providers.contains(status.providerType) || batches.size() == maxParallelProviders)
            {
                status.status = "ineligible";
                status.message = "This provider could not be scheduled for search.";
                continue;
            }
            batches.push_back({status.providerType, {}, {}, std::nullopt});
            batch = std::prev(batches.end());
        }
        batch->statuses.push_back(index);
        batch->sources.push_back({status.id, status.name});
    }

    const auto batchCount = pending->batches.size();
    if (!batchCount) return pending->complete(std::move(pending->response));
    pending->remaining = batchCount;
    for (std::size_t index = 0; index < batchCount; ++index)
    {
        providers.at(pending->batches[index].providerType)(request,
            [pending, index, limit = request.limit, page = request.page](
                std::optional<ProviderSearchPage> result, std::string error) {
                pending->Receive(index, std::move(result), error, limit, page);
            });
    }
}

} // namespace Scriptorium
