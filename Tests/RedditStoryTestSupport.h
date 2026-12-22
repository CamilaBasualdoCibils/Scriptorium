#pragma once
#include "Discovery/Reddit/RedditSearch.h"
#include "Providers/Reddit/RedditStory.h"

namespace Scriptorium::Tests {
inline StoryVerificationResult VerifyDiscoveredRedditStory(const SearchRequest& search,
    const PublicationCandidate& candidate, const AnalysisModel& model, const AnalysisLimits& limits)
{
    RedditStoryRequest story{candidate.externalWorkId, candidate.canonicalUrl, search.subreddit,
        search.query.empty() ? candidate.title : search.query, candidate.author.value_or(""),
        search.retriever, search.accessMethod, search.retrieve, search.devvit};
    if (search.accessMethod == "devvit") story.devvitObservation = DevvitSearchCriteria(search);
    return VerifyRedditStory(story, model, limits);
}
}
