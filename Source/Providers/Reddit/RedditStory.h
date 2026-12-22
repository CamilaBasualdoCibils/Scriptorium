#pragma once

#include "Inference/Analysis.h"
#include "Retrieval/Retriever.h"
#include "Settings/SourceInstance.h"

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

struct RedditStoryRequest {
    std::string postId, canonicalUrl, subreddit, title, author;
    std::string retriever, accessMethod;
    Retrieve retrieve;
    DevvitConnection devvit;
    Json::Value devvitObservation;
};

std::vector<std::string> RedditNarrativeBlocks(std::string_view body);
StoryVerification ClassifyRedditStory(const RedditStoryRequest& story, std::string title,
    Json::Value links, const std::vector<std::string>& blocks, const AnalysisModel& model,
    AnalysisLimits limits, std::stop_token stop);

StoryVerificationResult VerifyRedditStory(const RedditStoryRequest& story, const AnalysisModel& model,
    const AnalysisLimits& limits, std::stop_token stop = {});

}
