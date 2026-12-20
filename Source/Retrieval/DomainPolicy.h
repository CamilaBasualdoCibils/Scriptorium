#pragma once
#include <chrono>
#include <mutex>
#include <string>
#include <unordered_map>
#include <algorithm>

namespace Scriptorium {
namespace DomainPolicy {
using Clock = std::chrono::steady_clock;
struct State { bool active{}; Clock::time_point next{}; };
inline std::mutex mutex;
inline std::unordered_map<std::string, State> domains;

class Lease {
public:
    explicit Lease(std::string host, bool fixture) : host_(std::move(host))
    {
        std::lock_guard lock(mutex);
        auto& state = domains[host_];
        const auto now = Clock::now();
        if (state.active || now < state.next) return;
        state.active = acquired_ = true;
        state.next = now + std::chrono::seconds(fixture ? 0 : 2);
    }
    Lease(const Lease&) = delete;
    ~Lease()
    {
        if (!acquired_) return;
        std::lock_guard lock(mutex);
        domains[host_].active = false;
    }
    explicit operator bool() const { return acquired_; }
    void Backoff(std::chrono::seconds delay)
    {
        std::lock_guard lock(mutex);
        auto& state = domains[host_];
        state.next = std::max(state.next, Clock::now() + delay);
    }
private:
    std::string host_;
    bool acquired_{};
};
}
}
