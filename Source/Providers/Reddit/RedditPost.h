#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace Scriptorium {

struct RedditPost {
    std::string id;
    std::string subreddit;
    std::string title;
    std::string author;
    std::string flair;
    std::int64_t timestamp{};
    std::vector<std::string> navigationIds;
    std::string permalink;
    std::string matchQuality;
    std::optional<unsigned> relevance;
    std::vector<std::string> strategies;
};

}
