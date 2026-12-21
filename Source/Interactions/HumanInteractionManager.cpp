#include "HumanInteractionManager.h"

#include <algorithm>
#include <array>
#include <openssl/rand.h>

namespace Scriptorium {
namespace {
using Clock = std::chrono::steady_clock;
}

HumanInteractionManager& HumanInteractionManager::Instance()
{
    static HumanInteractionManager manager;
    return manager;
}

bool HumanInteractionManager::ValidOwner(std::string_view owner)
{
    return owner.size() == 32 && std::ranges::all_of(owner, [](char c) {
        return (c >= 'a' && c <= 'f') || (c >= '0' && c <= '9');
    });
}

std::string HumanInteractionManager::NewId()
{
    std::array<unsigned char, 16> bytes{};
    if (RAND_bytes(bytes.data(), bytes.size()) != 1) throw std::runtime_error("Cannot create interaction identifier.");
    std::string id;
    for (auto byte : bytes)
    {
        id += "0123456789abcdef"[byte >> 4];
        id += "0123456789abcdef"[byte & 15];
    }
    return id;
}

bool HumanInteractionManager::Active(HumanInteractionState state)
{
    return state == HumanInteractionState::Pending || state == HumanInteractionState::InProgress;
}

void HumanInteractionManager::Expire()
{
    const auto now = Clock::now();
    for (auto& [id, entry] : entries_)
        if (Active(entry.status.state) && now >= entry.status.expires)
        {
            entry.status.state = HumanInteractionState::Expired;
            entry.resource = {};
            entry.controller.clear();
        }
    std::erase_if(entries_, [&](const auto& pair) {
        return !Active(pair.second.status.state) && now > pair.second.status.expires + std::chrono::minutes(5);
    });
}

std::optional<std::string> HumanInteractionManager::Request(InteractionScope scope, std::string origin,
    InteractionResource resource, std::chrono::seconds lifetime)
{
    if (!ValidOwner(scope.owner) || !ValidOwner(scope.operation) || scope.source.empty() ||
        !resource.frame || !resource.input || lifetime <= std::chrono::seconds::zero()) return {};
    std::lock_guard lock(mutex_);
    Expire();
    if (entries_.size() >= 64 || std::ranges::count_if(entries_, [](const auto& pair) { return Active(pair.second.status.state); }) >= 4)
        return {};
    const auto id = NewId();
    const auto now = Clock::now();
    auto bounded = std::min(lifetime, std::chrono::seconds(300));
    entries_.emplace(id, Entry{{id, std::move(scope), std::move(origin), now, now + bounded}, std::move(resource)});
    return id;
}

std::vector<HumanInteraction> HumanInteractionManager::List(std::string_view owner)
{
    std::lock_guard lock(mutex_);
    Expire();
    std::vector<HumanInteraction> result;
    for (const auto& [id, entry] : entries_) if (entry.status.scope.owner == owner) result.push_back(entry.status);
    return result;
}

std::optional<HumanInteraction> HumanInteractionManager::Inspect(std::string_view owner, std::string_view id)
{
    std::lock_guard lock(mutex_);
    Expire();
    const auto entry = entries_.find(std::string(id));
    if (entry == entries_.end() || entry->second.status.scope.owner != owner) return {};
    return entry->second.status;
}

bool HumanInteractionManager::Claim(std::string_view owner, std::string_view id, std::string controller)
{
    if (!ValidOwner(controller)) return false;
    std::lock_guard lock(mutex_);
    Expire();
    auto entry = entries_.find(std::string(id));
    if (entry == entries_.end() || entry->second.status.scope.owner != owner || !Active(entry->second.status.state) ||
        (!entry->second.controller.empty() && entry->second.controller != controller)) return false;
    entry->second.controller = std::move(controller);
    entry->second.status.state = HumanInteractionState::InProgress;
    return true;
}

bool HumanInteractionManager::Release(std::string_view owner, std::string_view id, std::string_view controller)
{
    std::lock_guard lock(mutex_);
    Expire();
    auto entry = entries_.find(std::string(id));
    if (entry == entries_.end() || entry->second.status.scope.owner != owner ||
        entry->second.controller != controller || !Active(entry->second.status.state)) return false;
    entry->second.controller.clear();
    entry->second.status.state = HumanInteractionState::Pending;
    return true;
}

bool HumanInteractionManager::Cancel(std::string_view owner, std::string_view id)
{
    std::lock_guard lock(mutex_);
    Expire();
    auto entry = entries_.find(std::string(id));
    if (entry == entries_.end() || entry->second.status.scope.owner != owner) return false;
    if (entry->second.status.state == HumanInteractionState::Cancelled) return true;
    if (!Active(entry->second.status.state)) return false;
    entry->second.status.state = HumanInteractionState::Cancelled;
    entry->second.resource = {};
    entry->second.controller.clear();
    return true;
}

void HumanInteractionManager::Finish(std::string_view id, HumanInteractionState state)
{
    if (Active(state)) return;
    std::lock_guard lock(mutex_);
    Expire();
    auto entry = entries_.find(std::string(id));
    if (entry == entries_.end() || !Active(entry->second.status.state)) return;
    entry->second.status.state = state;
    entry->second.resource = {};
    entry->second.controller.clear();
}

std::optional<std::string> HumanInteractionManager::Frame(std::string_view owner, std::string_view id, std::string_view controller)
{
    std::lock_guard lock(mutex_);
    Expire();
    auto entry = entries_.find(std::string(id));
    if (entry == entries_.end() || entry->second.status.scope.owner != owner ||
        entry->second.controller != controller || entry->second.status.state != HumanInteractionState::InProgress ||
        Clock::now() - entry->second.lastFrame < std::chrono::milliseconds(100)) return {};
    entry->second.lastFrame = Clock::now();
    return entry->second.resource.frame();
}

bool HumanInteractionManager::Input(std::string_view owner, std::string_view id, std::string_view controller, const Json::Value& event)
{
    if (!event.isObject() || !event["kind"].isString()) return false;
    const auto kind = event["kind"].asString();
    if (kind == "click" || kind == "scroll")
    {
        if (!event["x"].isInt() || !event["y"].isInt() || event["x"].asInt() < 0 || event["x"].asInt() >= 800 ||
            event["y"].asInt() < 0 || event["y"].asInt() >= 600) return false;
        if (kind == "scroll" && (!event["delta"].isInt() || std::abs(static_cast<long long>(event["delta"].asInt())) > 1000)) return false;
    }
    else if (kind == "key")
    {
        if (!event["key"].isString() || event["key"].asString().empty() || event["key"].asString().size() > 16) return false;
    }
    else return false;
    std::lock_guard lock(mutex_);
    Expire();
    auto entry = entries_.find(std::string(id));
    if (entry == entries_.end() || entry->second.status.scope.owner != owner ||
        entry->second.controller != controller || entry->second.status.state != HumanInteractionState::InProgress ||
        Clock::now() - entry->second.lastInput < std::chrono::milliseconds(20)) return false;
    entry->second.lastInput = Clock::now();
    return entry->second.resource.input(event);
}

std::string_view InteractionStateName(HumanInteractionState state)
{
    switch (state)
    {
        case HumanInteractionState::Pending: return "pending";
        case HumanInteractionState::InProgress: return "in_progress";
        case HumanInteractionState::Completed: return "completed";
        case HumanInteractionState::Cancelled: return "cancelled";
        case HumanInteractionState::Expired: return "expired";
        case HumanInteractionState::Failed: return "failed";
    }
    return "failed";
}
}
