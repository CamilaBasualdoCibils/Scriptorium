#pragma once

#include "Settings/SourceInstance.h"

#include <functional>
#include <optional>
#include <span>
#include <string_view>
#include <vector>
#include <unordered_map>

namespace Scriptorium {

enum class SearchAvailability { Available, Disabled, NotImplemented };

SearchAvailability GetSearchAvailability(const SourceInstance& source);
std::string_view SearchAvailabilityCode(SearchAvailability availability);

struct SearchRequest {
    std::string query;
    std::vector<SourceInstanceId> sources;
    std::size_t limit{40};
    unsigned page{1};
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
};

struct SearchResultGroup {
    std::string id;
    std::vector<PublicationCandidate> publications;
};

struct SearchSourceStatus {
    SourceInstanceId id;
    std::string name;
    std::string status;
    std::string message;
    std::string providerType;
};

struct SearchResponse {
    std::vector<SearchResultGroup> results;
    std::vector<SearchSourceStatus> sourceStatuses;
    std::optional<unsigned> nextPage;
};

struct ProviderSearchPage {
    std::vector<PublicationCandidate> hits;
    bool hasNextPage{};
};

using ProviderSearchCompletion = std::function<void(std::optional<ProviderSearchPage>, std::string)>;
using ProviderSearchOperation = std::function<void(const SearchRequest&, ProviderSearchCompletion)>;
using ProviderSearchOperations = std::unordered_map<std::string, ProviderSearchOperation>;
using SearchCompletion = std::function<void(SearchResponse)>;

void RunSearch(const SearchRequest& request, SearchResponse response,
               const ProviderSearchOperations& providers, SearchCompletion complete);

// Preserve adapter relevance order and collapse only exact publication identities.
std::vector<SearchResultGroup> GroupSearchHits(std::vector<PublicationCandidate> hits, std::size_t limit);
SearchResponse ResolveSearchSources(const SearchRequest& request, std::span<const SourceInstance> configured);

} // namespace Scriptorium
