#pragma once
#include <chrono>
#include <mutex>
#include <condition_variable>
#include <stop_token>
#include <string>
#include <unordered_map>
#include <algorithm>

namespace Scriptorium {
namespace DomainPolicy {
using Clock = std::chrono::steady_clock;
struct State { bool active{}; Clock::time_point next{}, last{}; };
inline std::mutex mutex;
inline std::unordered_map<std::string, State> domains;

class Lease {
public:
    explicit Lease(std::string host, bool fixture, std::chrono::milliseconds interval = {})
        : host_(std::move(host)), interval_(std::max(interval, std::chrono::milliseconds(fixture ? 0 : 2000)))
    {
        std::lock_guard lock(mutex);
        auto& state = domains[host_];
        const auto now = Clock::now();
        if (state.active || now < std::max(state.next, state.last + interval_)) return;
        state.active = acquired_ = true;
        state.last = now;
        state.next = now + interval_;
    }
    Lease(const Lease&) = delete;
    ~Lease()
    {
        if (!acquired_) return;
        std::lock_guard lock(mutex);
        domains[host_].active = false;
    }
    explicit operator bool() const { return acquired_; }
    bool Pace(Clock::time_point deadline, std::stop_token stop)
    {
        std::unique_lock lock(mutex);
        auto next = domains[host_].next;
        std::condition_variable_any wait;
        while (next > Clock::now() && next < deadline && !stop.stop_requested())
        {
            wait.wait_until(lock, stop, next, [] { return false; });
            next = domains[host_].next;
        }
        if (stop.stop_requested() || Clock::now() >= deadline || next >= deadline) return false;
        auto& state = domains[host_];
        state.last = Clock::now();
        state.next = state.last + interval_;
        return true;
    }

    void Backoff(std::chrono::milliseconds delay)
    {
        std::lock_guard lock(mutex);
        auto& state = domains[host_];
        state.next = std::max(state.next, Clock::now() + delay);
    }
private:
    std::string host_;
    std::chrono::milliseconds interval_;
    bool acquired_{};
};
}
}
