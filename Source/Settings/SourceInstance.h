#pragma once

#include <cstdint>
#include <optional>
#include <string>

namespace Scriptorium {

using SourceInstanceId = std::int64_t;

struct SourceSettings {
    std::string providerType;
    std::string name;
    bool enabled{};
    bool searchable{};
    std::string subreddit;
    std::string flair;
    std::string retriever{"curl"};
    std::string accessMethod{"public_web"};
};

struct SourceInstance {
    SourceInstanceId id;
    SourceSettings settings;
    std::optional<std::string> parserProfileId;
};

} // namespace Scriptorium
