#pragma once

#include "Discovery/Search.h"
#include "Inference/Analysis.h"

namespace Scriptorium {

struct RedditPost {
    std::string id;
    std::string subreddit;
    std::string title;
    std::string author;
    std::string flair;
    std::int64_t timestamp{};
};

using RedditTransport = std::function<std::vector<RedditPost>(const SearchRequest&, AnalysisDeadline, std::stop_token)>;

bool RedditAccessConfigured();
RedditTransport MakeRedditTransport();
std::vector<RedditPost> ParseRedditListing(const Json::Value& response);
ProviderSearchPage DiscoverReddit(const SearchRequest& request, const RedditTransport& transport,
                                  const AnalysisModel& model, const AnalysisLimits& limits,
                                  std::stop_token stop = {});

} // namespace Scriptorium
