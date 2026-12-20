#pragma once

#include "RedditSearch.h"

namespace Scriptorium {

enum class StoryClassification { Story, NotStory, Uncertain };

struct StoryVerification {
    StoryClassification classification{StoryClassification::Uncertain};
    bool workMatch{};
    bool modelCertain{};
    std::vector<unsigned> evidence;
    std::size_t narrativeBytes{};
    std::string diagnostic;
};

using StoryVerificationResult = std::variant<StoryVerification, RetrieverError>;

StoryVerificationResult VerifyRedditStory(const SearchRequest& search,
    const PublicationCandidate& candidate, const AnalysisModel& model,
    const AnalysisLimits& limits, std::stop_token stop = {});

}
