#pragma once

#include "Analysis.h"

namespace Scriptorium {

struct SearchModel {
    std::string endpoint;
    std::string model;
    unsigned timeoutSeconds;
    std::string providerId;
};

std::optional<SearchModel> ResolveSearchModel(const Json::Value& providers, std::string& reason);
std::optional<SearchModel> ResolveStoryAnalysisModel(const Json::Value& providers, std::string_view id);
bool IsOllamaLocalModelReady(const SearchModel& settings, bool requiresTools, std::stop_token stop);
bool IsOllamaSearchModelReady(const SearchModel& settings, std::stop_token stop);
AnalysisModel MakeOllamaAnalysisModel(SearchModel settings, std::stop_token stop);

} // namespace Scriptorium
