#pragma once
#include "RedditSearch.h"
namespace Scriptorium {
bool ValidDevvitEndpoint(std::string_view value);
bool ValidDevvitToken(std::string_view value);
RedditSearchCandidates SearchDevvit(const SearchRequest& search, AnalysisDeadline deadline, std::stop_token stop);
struct DevvitPublication { RedditPost post; std::string body; std::vector<std::string> links; };
DevvitPublication RetrieveDevvitPublication(const SearchRequest& search, std::string_view id, AnalysisDeadline deadline, std::stop_token stop);
}
