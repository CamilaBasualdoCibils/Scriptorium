#pragma once

#include "Analysis.h"

namespace Scriptorium {

struct SearchModel {
    std::string endpoint;
    std::string model;
    unsigned timeoutSeconds;
};

std::optional<SearchModel> ResolveSearchModel(const Json::Value& providers, std::string& reason);
bool IsOllamaSearchModelReady(const SearchModel& settings, std::stop_token stop);
AnalysisModel MakeOllamaAnalysisModel(SearchModel settings, std::stop_token stop);

} // namespace Scriptorium
