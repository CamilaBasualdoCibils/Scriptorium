#pragma once

#include "Inference/Analysis.h"
#include "Providers/Reddit/RedditPost.h"
#include "Retrieval/Retriever.h"
#include "Settings/SourceInstance.h"

namespace Scriptorium {
bool ValidDevvitEndpoint(std::string_view value);
bool ValidDevvitToken(std::string_view value);
Json::Value CallRedditDevvit(const DevvitConnection& connection, std::string_view retriever, const Retrieve& retrieve,
                           std::string_view route, const Json::Value& data, AnalysisDeadline deadline, std::stop_token stop);
RedditPost ReadDevvitPost(const Json::Value& value, std::string_view subreddit);
struct DevvitPublication { RedditPost post; std::string body; std::vector<std::string> links; };
DevvitPublication RetrieveDevvitPublication(const DevvitConnection& connection, std::string_view retriever,
    const Retrieve& retrieve, const Json::Value& observation, std::string_view subreddit,
    std::string_view id, AnalysisDeadline deadline, std::stop_token stop);
}
