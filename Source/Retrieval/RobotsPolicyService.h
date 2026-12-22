#pragma once

#include "Retriever.h"

#include <condition_variable>
#include <memory>
#include <mutex>
#include <unordered_map>

namespace Scriptorium {

inline constexpr std::string_view MetadataCrawlerToken = "Scriptorium";
inline constexpr std::string_view MetadataCrawlerUserAgent = "Scriptorium/0.1 (public metadata indexing)";

class RobotsPolicy {
public:
    explicit RobotsPolicy(std::string rules) : rules_(std::move(rules)) {}
    bool Allows(std::string_view productToken, std::string_view pathAndQuery) const;
private:
    std::string rules_;
};

struct RobotsPolicyLookup {
    std::shared_ptr<const RobotsPolicy> policy;
    unsigned requestsUsed{};
};

// Shared HTTP-only policy retrieval. Providers supply their approved origin;
// the page retriever is deliberately absent from this interface.
class RobotsPolicyService {
public:
    explicit RobotsPolicyService(Retrieve http = MakeCurlRetriever());
    static RobotsPolicyService& Shared();
    RobotsPolicyLookup Get(const std::string& origin,
                           std::chrono::steady_clock::time_point deadline,
                           std::stop_token cancellation,
                           std::chrono::milliseconds interval = std::chrono::seconds(2));

private:
    struct Entry {
        std::shared_ptr<const RobotsPolicy> policy;
        std::optional<RetrieverError> failure;
        std::chrono::steady_clock::time_point expires{};
        bool loading{};
    };
    Retrieve http_;
    std::mutex mutex_;
    std::condition_variable_any changed_;
    std::unordered_map<std::string, Entry> entries_;
};

} // namespace Scriptorium
