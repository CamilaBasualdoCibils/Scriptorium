#pragma once

#include "Retrieval/RetrievalOptions.h"

#include <cstdint>
#include <optional>
#include <string>

namespace Scriptorium {

using SourceInstanceId = std::int64_t;

struct DevvitConnection {
    std::string endpoint;
    std::string token;
    bool operator==(const DevvitConnection&) const = default;
};

struct SourceSettings {
    std::string providerType;
    std::string name;
    bool enabled{};
    std::string retriever{"curl"};
    std::string accessMethod{"public_web"};
    DevvitConnection devvit;
    RetrievalOptions retrieval;
    RetrieverOptions transports;
    bool directImport{true};
    std::optional<std::string> storyInferenceId;
};

struct SourceInstance {
    SourceInstanceId id;
    SourceSettings settings;
    std::optional<std::string> parserProfileId;
    std::string providerId;
    bool configurationConflict{};
    std::string legacyConfigurationName;
};

} // namespace Scriptorium
