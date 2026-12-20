#pragma once

#include <chrono>
#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <vector>
#include <utility>

namespace Scriptorium {

enum class ReadinessKind { DOMContentLoaded, LoadComplete, NetworkIdle, DOMStable, ElementPresent, ElementAbsent, FixedDelay };
enum class ReadinessEvent { DOMContentLoaded, LoadComplete };

struct ReadinessCondition {
    ReadinessKind kind{};
    std::chrono::milliseconds window{};
    std::string selector;
    ReadinessEvent after{ReadinessEvent::LoadComplete};
};

struct ReadinessGroup {
    bool any{};
    std::vector<ReadinessCondition> conditions;
};

// Every group must pass. A provider may require any one of a group of
// alternative page states, for example a result list or an explicit empty state.
struct PageReadinessPolicy {
    std::vector<ReadinessGroup> groups;
};

class PageReadinessTracker {
public:
    using Clock = std::chrono::steady_clock;
    using Matches = std::function<bool(std::string_view)>;

    explicit PageReadinessTracker(PageReadinessPolicy policy = {}) : policy_(std::move(policy))
    {
        using namespace std::chrono_literals;
        policy_.groups.push_back({false, {{ReadinessKind::LoadComplete},
            {ReadinessKind::DOMStable, 150ms}, {ReadinessKind::NetworkIdle, 100ms},
            {ReadinessKind::FixedDelay, 350ms}}});
    }

    void BeginDocument()
    {
        ++generation_;
        domLoaded_ = loaded_ = observed_ = false;
        snapshot_.clear();
    }

    std::uint64_t Generation() const { return generation_; }

    void DOMContentLoaded(Clock::time_point now)
    {
        if (!domLoaded_) domLoadedAt_ = now;
        domLoaded_ = true;
    }

    void LoadComplete(Clock::time_point now)
    {
        DOMContentLoaded(now);
        loaded_ = true;
        loadedAt_ = now;
    }

    bool Observe(std::uint64_t generation, std::string_view html, bool networkBusy, Clock::time_point now,
        const Matches& matches = {})
    {
        if (generation != generation_ || !domLoaded_) return false;
        if (!observed_ || snapshot_ != html)
        {
            snapshot_ = html;
            stableSince_ = now;
        }
        if (!observed_ || networkBusy) networkActiveAt_ = now;
        observed_ = true;
        const auto pass = [&](const ReadinessCondition& rule) {
            switch (rule.kind)
            {
                case ReadinessKind::DOMContentLoaded: return domLoaded_;
                case ReadinessKind::LoadComplete: return loaded_;
                case ReadinessKind::NetworkIdle: return !networkBusy && now - networkActiveAt_ >= rule.window;
                case ReadinessKind::DOMStable: return now - stableSince_ >= rule.window;
                case ReadinessKind::ElementPresent: return matches && matches(rule.selector);
                case ReadinessKind::ElementAbsent: return matches && !matches(rule.selector);
                case ReadinessKind::FixedDelay:
                    return rule.after == ReadinessEvent::DOMContentLoaded
                        ? domLoaded_ && now - domLoadedAt_ >= rule.window
                        : loaded_ && now - loadedAt_ >= rule.window;
            }
            return false;
        };
        for (const auto& group : policy_.groups)
        {
            bool ready = !group.any;
            for (const auto& condition : group.conditions)
                if (pass(condition) == group.any) { ready = group.any; break; }
            if (!ready) return false;
        }
        return true;
    }

private:
    PageReadinessPolicy policy_;
    std::uint64_t generation_{};
    bool domLoaded_{};
    bool loaded_{};
    bool observed_{};
    Clock::time_point domLoadedAt_{};
    Clock::time_point loadedAt_{};
    Clock::time_point stableSince_{};
    Clock::time_point networkActiveAt_{};
    std::string snapshot_;
};
}
