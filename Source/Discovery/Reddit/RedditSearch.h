#pragma once

#include "Discovery/Search.h"
#include "Inference/Analysis.h"
#include "Providers/Reddit/RedditAccess.h"
#include "Providers/Reddit/RedditPost.h"

namespace Scriptorium {

struct RedditSearchCandidates {
    std::vector<RedditPost> posts;
    std::string warning;
    RedditSearchCandidates(std::vector<RedditPost> values, std::string message = {})
        : posts(std::move(values)), warning(std::move(message)) {}
};

using RedditTransport = std::function<RedditSearchCandidates(const SearchRequest&, AnalysisDeadline, std::stop_token)>;

std::vector<RedditPost> ParseRedditWeb(std::string_view html);
RedditTransport MakeRedditTransport();
Json::Value DevvitSearchCriteria(const SearchRequest& search);
std::vector<RedditPost> ParseRedditListing(const Json::Value& response);
ProviderSearchPage DiscoverReddit(const SearchRequest& request, const RedditTransport& transport,
                                  const AnalysisModel& model, const AnalysisLimits& limits,
                                  std::stop_token stop = {});

} // namespace Scriptorium
