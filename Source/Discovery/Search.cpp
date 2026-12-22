#include "Search.h"
#include "Providers/SourceProviderRegistry.h"
#include "Providers/Reddit/RedditAccess.h"
#include "Providers/Reddit/RedditDevvitClient.h"

#include <spdlog/spdlog.h>

#include <algorithm>
#include <atomic>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <unordered_map>
#include <unordered_set>

namespace Scriptorium {

namespace {
const char* RetrievalBlocker(const SourceSettings& settings)
{
    if (settings.providerType == "reddit")
    {
        if (settings.accessMethod == "offline" || settings.accessMethod == "public_web")
            return "Reddit is offline. Configure API Access or an approved Devvit Bot to enable search.";
        if (settings.accessMethod == "devvit" && (!ValidDevvitEndpoint(settings.devvit.endpoint) || !ValidDevvitToken(settings.devvit.token)))
            return "Configure the approved Devvit endpoint and managed token using cURL.";
    }
    const auto* retriever = FindRetriever(settings.retriever);
    if (!retriever || !retriever->available) return "Selected retriever is unavailable.";
    const auto* provider = FindSourceProvider(settings.providerType);
    const auto requirements = provider ? provider->Requirements(settings.accessMethod) : std::nullopt;
    if (!requirements || !provider->SupportsRetriever(settings.accessMethod, *retriever))
        return "Selected retriever is incompatible with this source access method.";
    if (settings.providerType == "reddit" && settings.accessMethod != "devvit" && !RedditAccessConfigured(settings.accessMethod))
        return "Reddit Official API credentials are not configured.";
    return nullptr;
}
}

SearchAvailability GetSearchAvailability(const DiscoverySource& source)
{
    if (!source.enabled || !source.provider.settings.enabled) return SearchAvailability::Disabled;
    if (source.provider.configurationConflict || RetrievalBlocker(source.provider.settings)) return SearchAvailability::Blocked;
    const auto* provider = FindSourceProvider(source.provider.settings.providerType);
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
        case SearchAvailability::Blocked: return "blocked";
    }
    throw std::logic_error("Unknown search availability");
}

namespace {

std::string NormalizeIdentity(std::string_view value)
{
    std::string normalized;
    bool space = false;
    for (unsigned char c : value)
    {
        if (c >= 'A' && c <= 'Z') c = static_cast<unsigned char>(c - 'A' + 'a');
        if (c == ' ' || c == '\t' || c == '\n' || c == '-')
        {
            space = !normalized.empty();
            continue;
        }
        if (std::string_view("!?.:,;\"'").find(c) != std::string_view::npos) continue;
        if (space) normalized.push_back(' ');
        space = false;
        normalized.push_back(static_cast<char>(c));
    }
    return normalized;
}

std::optional<std::string> IdentityKey(const PublicationCandidate& hit)
{
    if (!hit.author || hit.incompatibleIdentity) return std::nullopt;
    const auto author = NormalizeIdentity(*hit.author);
    const auto title = NormalizeIdentity(hit.title);
    if (author.empty() || title.empty()) return std::nullopt;
    return title + '\0' + author;
}

} // namespace

std::vector<SearchResultGroup> GroupSearchHits(std::vector<PublicationCandidate> hits, std::size_t limit)
{
    std::vector<SearchResultGroup> results;
    std::unordered_map<std::string, std::pair<std::size_t, std::size_t>> identities;
    std::unordered_multimap<std::string, std::size_t> metadataGroups;
    std::unordered_map<std::string, std::unordered_map<std::string, std::string>> candidates;
    std::unordered_set<std::string> ambiguous;
    for (const auto& hit : hits)
        if (const auto key = IdentityKey(hit))
        {
            const auto [first, inserted] = candidates[*key].try_emplace(hit.providerType, hit.externalWorkId);
            if (!inserted && first->second != hit.externalWorkId) ambiguous.insert(*key);
        }
    for (auto& hit : hits)
    {
        auto id = hit.providerType + ":" + hit.externalWorkId;
        if (const auto found = identities.find(id); found != identities.end())
        {
            const auto [groupIndex, publicationIndex] = found->second;
            auto& sources = results[groupIndex].publications[publicationIndex].sources;
            for (auto& source : hit.sources)
                if (std::ranges::none_of(sources, [&](const auto& existing) { return existing.id == source.id; }))
                    sources.push_back(std::move(source));
            continue;
        }

        const auto key = IdentityKey(hit);
        std::optional<std::size_t> match;
        if (key && !ambiguous.contains(*key))
        {
            // Ambiguous matches (including competing publications on a single
            // provider) stay independent.
            const auto [begin, end] = metadataGroups.equal_range(*key);
            if (begin != end && std::next(begin) == end)
            {
                const auto index = begin->second;
                if (std::ranges::none_of(results[index].publications, [&](const auto& existing) {
                    return existing.providerType == hit.providerType;
                })) match = index;
            }
        }
        if (match)
        {
            auto& group = results[*match];
            identities.emplace(std::move(id), std::pair{*match, group.publications.size()});
            group.publications.push_back(std::move(hit));
            group.provisional = true;
        }
        else if (results.size() < limit)
        {
            if (key) metadataGroups.emplace(*key, results.size());
            identities.emplace(id, std::pair{results.size(), std::size_t{0}});
            results.push_back({std::move(id), {std::move(hit)}, false});
        }
    }
    return results;
}

SearchResponse ResolveSearchSources(const SearchRequest& request, std::span<const DiscoverySource> configured)
{
    SearchResponse response;
    for (const auto id : request.sources)
    {
        const auto source = std::ranges::find(configured, id, &DiscoverySource::id);
        if (source == configured.end()) throw std::invalid_argument("Unknown source instance: " + std::to_string(id));
        const auto availability = GetSearchAvailability(*source);
        if (availability != SearchAvailability::Available && availability != SearchAvailability::Blocked)
            throw std::invalid_argument("Search unavailable for " + source->name + " (" +
                                        std::string(SearchAvailabilityCode(availability)) + ").");
    }

    for (const auto& source : configured)
    {
        const auto availability = GetSearchAvailability(source);
        auto retrieval = source.provider.settings.retrieval;
        RetrieverOptions activeTransport;
        if (source.provider.settings.retriever == "curl") activeTransport.curl = source.provider.settings.transports.curl;
        else if (source.provider.settings.retriever == "curl-impersonate")
            activeTransport.impersonate = source.provider.settings.transports.impersonate;
        else
        {
            retrieval.maxAttempts.reset();
            retrieval.maxRedirects.reset();
        }
        if (availability != SearchAvailability::Available && availability != SearchAvailability::Blocked) continue;
        if (!request.sources.empty() && std::ranges::find(request.sources, source.id) == request.sources.end()) continue;
        SearchSourceStatus status{source.id, source.name, std::string(SearchAvailabilityCode(availability)),
            {}, source.provider.settings.providerType, source.subreddit, source.flair, source.provider.settings.retriever, source.provider.settings.accessMethod, {}, source.provider.settings.devvit, retrieval, activeTransport, source.matchMode, source.maxCandidates, source.searchInferenceId};
        if (availability == SearchAvailability::Blocked)
            status.message = source.provider.configurationConflict ? "Resolve the provider configuration in Settings." : RetrievalBlocker(source.provider.settings);
        else if ((request.matchMode != "auto" || source.matchMode != "auto" || request.publishedAfter || request.publishedBefore) &&
            (source.provider.settings.providerType != "reddit" || source.provider.settings.accessMethod != "devvit"))
        {
            status.status = "ineligible";
            status.message = "This access method does not support the requested match mode or publication date filters.";
        }
        else if (source.provider.settings.providerType == "reddit" && request.page != 1)
        {
            status.status = "ineligible";
            status.message = "Reddit discovery is available on the first page only.";
        }
        else if (source.provider.settings.providerType == "royalroad" && !request.author.empty())
        {
            status.status = "ineligible";
            status.message = "Royal Road search supports title criteria only.";
        }
        response.sourceStatuses.push_back(std::move(status));
    }
    return response;
}

namespace {

struct SearchBatch {
    std::string providerType;
    std::string subreddit;
    std::string flair;
    std::string retriever;
    std::string accessMethod;
    std::vector<std::size_t> statuses;
    std::vector<SearchSource> sources;
    std::optional<ProviderSearchPage> page;
    DevvitConnection devvit;
    RetrievalOptions retrieval;
    RetrieverOptions transports;
    std::string matchMode;
    unsigned maxCandidates;
    std::optional<std::string> searchInferenceId;
};

struct PendingSearch {
    SearchResponse response;
    std::vector<SearchBatch> batches;
    SearchCompletion complete;
    std::atomic_size_t remaining{};
    std::mutex mutex;
    std::function<void(const SearchResponse&)> progress;

    void Receive(std::size_t index, std::optional<ProviderSearchPage> result, const std::string& error,
                 std::size_t limit, unsigned page)
    {
        std::lock_guard lock(mutex);
        auto& batch = batches[index];
        spdlog::debug("Discovery provider {} finished (result: {}, hits: {})", batch.providerType,
                      result.has_value(), result ? result->hits.size() : 0);
        for (const auto statusIndex : batch.statuses)
        {
            auto& status = response.sourceStatuses[statusIndex];
            status.status = !result ? "failed" : !result->errorCode.empty() ? "failed" : result->blocked ? "blocked" :
                !result->warning.empty() ? "partial" : result->hits.empty() ? "empty" : "success";
            status.message = result ? result->warning : error;
            status.errorCode = result ? result->errorCode : "";
        }
        batch.page = std::move(result);
        const bool finished = remaining.fetch_sub(1) == 1;
        if (!finished && !progress) return;

        std::vector<PublicationCandidate> hits;
        for (auto& completed : batches)
        {
            if (!completed.page) continue;
            if (completed.page->hasNextPage && page < 25) response.nextPage = page + 1;
            for (auto& hit : completed.page->hits)
            {
                hit.sources = completed.sources;
                hits.push_back(hit);
            }
        }
        response.results = GroupSearchHits(std::move(hits), limit);
        if (finished)
        {
            spdlog::info("Discovery completed ({} result groups)", response.results.size());
            complete(std::move(response));
        }
        else progress(response);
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
    pending->progress = request.progress;

    // Instances of one provider share a single request for the same query and
    // page. Batches retain configured order even if responses arrive out of order.
    auto& statuses = pending->response.sourceStatuses;
    for (std::size_t index = 0; index < statuses.size(); ++index)
    {
        auto& status = statuses[index];
        if (status.status != "available") continue;
        auto& batches = pending->batches;
        auto batch = std::ranges::find_if(batches, [&](const auto& entry) {
            return entry.providerType == status.providerType && entry.subreddit == status.subreddit &&
                   entry.flair == status.flair && entry.retriever == status.retriever && entry.accessMethod == status.accessMethod && entry.devvit == status.devvit &&
                   entry.retrieval == status.retrieval && entry.transports == status.transports &&
                   entry.matchMode == status.matchMode && entry.maxCandidates == status.maxCandidates && entry.searchInferenceId == status.searchInferenceId;
        });
        if (batch == batches.end())
        {
            if (!providers.contains(status.providerType) || batches.size() == maxParallelProviders)
            {
                status.status = "ineligible";
                status.message = "This provider could not be scheduled for search.";
                continue;
            }
            batches.push_back({status.providerType, status.subreddit, status.flair, status.retriever, status.accessMethod, {}, {}, std::nullopt, status.devvit, status.retrieval, status.transports, status.matchMode, status.maxCandidates, status.searchInferenceId});
            batch = std::prev(batches.end());
        }
        batch->statuses.push_back(index);
        batch->sources.push_back({status.id, status.name});
    }

    const auto batchCount = pending->batches.size();
    if (!batchCount) return pending->complete(std::move(pending->response));
    spdlog::info("Discovery started ({} provider batches, page {})", batchCount, request.page);
    pending->remaining = batchCount;
    if (pending->progress) pending->progress(pending->response);
    for (std::size_t index = 0; index < batchCount; ++index)
    {
        const auto& batch = pending->batches[index];
        auto scoped = request;
        scoped.subreddit = batch.subreddit;
        scoped.searchInferenceId = batch.searchInferenceId;
        if (scoped.matchMode == "auto") scoped.matchMode = batch.matchMode;
        scoped.limit = std::min<std::size_t>(scoped.limit, batch.maxCandidates);
        scoped.flair = batch.flair;
        scoped.retriever = batch.retriever;
        scoped.accessMethod = batch.accessMethod;
        scoped.devvit = batch.devvit;
        scoped.retrieve = ConfigureRetriever(MakeRetriever(batch.retriever), batch.retriever, batch.retrieval, batch.transports);
        if (scoped.interactionScope && !batch.sources.empty())
        {
            scoped.interactionScope->source = batch.sources.front().name;
            for (const auto& source : batch.sources)
                scoped.interactionScope->sourceIds.push_back(std::to_string(source.id));
        }
        spdlog::debug("Dispatching discovery provider {} using {}", batch.providerType, batch.retriever);
        providers.at(batch.providerType)(scoped,
            [pending, index, limit = request.limit, page = request.page, sourceLimit = scoped.limit](
                std::optional<ProviderSearchPage> result, std::string error) {
                if (result && result->hits.size() > sourceLimit) result->hits.resize(sourceLimit);
                pending->Receive(index, std::move(result), error, limit, page);
            });
    }
}

} // namespace Scriptorium
