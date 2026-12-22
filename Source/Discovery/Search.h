#pragma once

#include "Settings/DiscoverySource.h"
#include "Retrieval/Retriever.h"

#include <functional>
#include <optional>
#include <span>
#include <stop_token>
#include <string_view>
#include <vector>
#include <unordered_map>

namespace Scriptorium {

enum class SearchAvailability { Available, Disabled, NotImplemented, Blocked };

SearchAvailability GetSearchAvailability(const DiscoverySource& source);
std::string_view SearchAvailabilityCode(SearchAvailability availability);

struct SearchResponse;

struct SearchRequest {
    std::string query;
    std::vector<SourceInstanceId> sources;
    std::size_t limit{40};
    unsigned page{1};
    std::string author;
    std::string subreddit;
    std::string flair;
    std::stop_token cancellation;
    std::string retriever{"curl"};
    std::string accessMethod{"public_web"};
    Retrieve retrieve;
    std::optional<InteractionScope> interactionScope;
    std::function<void(std::chrono::milliseconds)> onHumanWait;
    std::function<void(const SearchResponse&)> progress;
    DevvitConnection devvit;
    std::string matchMode{"auto"};
    std::optional<std::int64_t> publishedAfter;
    std::optional<std::int64_t> publishedBefore;
    std::optional<std::string> searchInferenceId;
};

struct SearchSource {
    SourceInstanceId id;
    std::string name;
};

struct ReportedPages {
    unsigned count;
    std::string unit;
};

struct PublicationMetrics {
    std::optional<ReportedPages> reportedPages;
    std::optional<unsigned> reportedChapters;
    std::optional<unsigned> wordCount;
    std::optional<unsigned> followerCount;
    std::optional<unsigned> favoriteCount;
    std::optional<unsigned> viewCount;
    std::optional<double> rating;
    std::optional<double> ratingScale;
    std::optional<std::string> updatedAt;
    std::optional<std::int64_t> publishedAtUtc;
};

struct PublicationCandidate {
    std::string providerType;
    std::string externalWorkId;
    std::string canonicalUrl;
    std::string title;
    std::optional<std::string> author;
    std::optional<std::string> description;
    std::optional<std::string> coverUrl;
    PublicationMetrics metrics;
    std::vector<SearchSource> sources;
    bool incompatibleIdentity{};
};

struct SearchResultGroup {
    std::string id;
    std::vector<PublicationCandidate> publications;
    bool provisional{};
};

struct SearchSourceStatus {
    SourceInstanceId id;
    std::string name;
    std::string status;
    std::string message;
    std::string providerType;
    std::string subreddit;
    std::string flair;
    std::string retriever{"curl"};
    std::string accessMethod{"public_web"};
    std::string errorCode;
    DevvitConnection devvit;
    RetrievalOptions retrieval;
    RetrieverOptions transports;
    std::string matchMode{"auto"};
    unsigned maxCandidates{40};
    std::optional<std::string> searchInferenceId;
};

struct SearchResponse {
    std::vector<SearchResultGroup> results;
    std::vector<SearchSourceStatus> sourceStatuses;
    std::optional<unsigned> nextPage;
};

struct ProviderSearchPage {
    std::vector<PublicationCandidate> hits;
    bool hasNextPage{};
    std::string warning;
    bool blocked{};
    std::string errorCode;
};

using ProviderSearchCompletion = std::function<void(std::optional<ProviderSearchPage>, std::string)>;
using ProviderSearchOperation = std::function<void(const SearchRequest&, ProviderSearchCompletion)>;
using ProviderSearchOperations = std::unordered_map<std::string, ProviderSearchOperation>;
using SearchCompletion = std::function<void(SearchResponse)>;

void RunSearch(const SearchRequest& request, SearchResponse response,
               const ProviderSearchOperations& providers, SearchCompletion complete);

// Preserve relevance order, deduplicate exact publications, and mark heuristic groups.
std::vector<SearchResultGroup> GroupSearchHits(std::vector<PublicationCandidate> hits, std::size_t limit);
SearchResponse ResolveSearchSources(const SearchRequest& request, std::span<const DiscoverySource> configured);

} // namespace Scriptorium
