#pragma once

#include "Settings/SourceInstance.h"

namespace Scriptorium {

struct DiscoverySource {
    SourceInstanceId id;
    SourceInstance provider;
    std::string name;
    bool enabled{};
    std::string subreddit;
    std::string flair;
    std::string matchMode{"auto"};
    unsigned maxCandidates{40};
    std::optional<std::string> searchInferenceId;
};

} // namespace Scriptorium
