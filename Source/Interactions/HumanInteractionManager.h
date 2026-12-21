#pragma once

#include <chrono>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>
#include <json/json.h>

namespace Scriptorium {

enum class HumanInteractionState { Pending, InProgress, Completed, Cancelled, Expired, Failed };

struct InteractionScope {
    std::string owner;
    std::string operation;
    std::string source;
    std::vector<std::string> sourceIds;
};

struct InteractionResource {
    std::function<std::optional<std::string>()> frame;
    std::function<bool(const Json::Value&)> input;
};

struct HumanInteraction {
    std::string id;
    InteractionScope scope;
    std::string origin;
    std::chrono::steady_clock::time_point created;
    std::chrono::steady_clock::time_point expires;
    HumanInteractionState state{HumanInteractionState::Pending};
};

class HumanInteractionManager {
public:
    static HumanInteractionManager& Instance();
    static bool ValidOwner(std::string_view owner);
    static std::string NewId();

    std::optional<std::string> Request(InteractionScope scope, std::string origin, InteractionResource resource,
        std::chrono::seconds lifetime = std::chrono::minutes(5));
    std::vector<HumanInteraction> List(std::string_view owner);
    std::optional<HumanInteraction> Inspect(std::string_view owner, std::string_view id);
    bool Claim(std::string_view owner, std::string_view id, std::string controller);
    bool Release(std::string_view owner, std::string_view id, std::string_view controller);
    bool Cancel(std::string_view owner, std::string_view id);
    void Finish(std::string_view id, HumanInteractionState state);
    std::optional<std::string> Frame(std::string_view owner, std::string_view id, std::string_view controller);
    bool Input(std::string_view owner, std::string_view id, std::string_view controller, const Json::Value& event);
    static bool Active(HumanInteractionState state);

private:
    struct Entry {
        HumanInteraction status;
        InteractionResource resource;
        std::string controller;
        std::chrono::steady_clock::time_point lastFrame{};
        std::chrono::steady_clock::time_point lastInput{};
    };
    void Expire();
    std::mutex mutex_;
    std::unordered_map<std::string, Entry> entries_;
};

std::string_view InteractionStateName(HumanInteractionState state);

}
