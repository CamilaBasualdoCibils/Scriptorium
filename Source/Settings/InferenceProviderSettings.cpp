#include "InferenceProviderSettings.h"

#include <algorithm>
#include <charconv>
#include <regex>
#include <stdexcept>
#include <string_view>
#include <unordered_set>

namespace Scriptorium {
namespace {

bool IsText(const Json::Value& value, std::size_t maximum)
{
    if (!value.isString()) return false;
    const auto text = value.asString();
    return text.size() <= maximum && text.find_first_not_of(' ') != std::string::npos &&
        std::ranges::none_of(text, [](unsigned char c) { return c < 32 || c == 127; });
}

bool IsEndpoint(const Json::Value& endpoint)
{
    if (!IsText(endpoint, 512)) return false;
    // Accept absolute HTTP(S) server URLs, including bracketed IPv6 and a base path.
    static const std::regex pattern(
        R"(https?://(?:[a-zA-Z0-9.-]+|\[[0-9a-fA-F:.]+\])(?::([0-9]{1,5}))?(?:/[^\s?#\\]*)?)");
    const auto url = endpoint.asString();
    std::smatch parts;
    if (!std::regex_match(url, parts, pattern)) return false;
    if (!parts[1].matched) return true;
    const auto portText = parts[1].str();
    int port{};
    const auto result = std::from_chars(portText.data(), portText.data() + portText.size(), port);
    return result.ec == std::errc{} && port >= 1 && port <= 65535;
}

bool InRange(const Json::Value& value, int maximum)
{
    return value.isInt() && value.asInt() >= 1 && value.asInt() <= maximum;
}

} // namespace

void ValidateInferenceProviderSettings(const Json::Value& settings)
{
    if (!settings.isObject() || !settings["revision"].isInt64() || settings["revision"].asInt64() < 0 ||
        !settings["providers"].isArray() || settings["providers"].size() > 100)
        throw std::invalid_argument("Expected a settings revision and up to 100 providers.");

    std::unordered_set<std::string> ids;
    for (const auto& provider : settings["providers"])
    {
        if (!provider.isObject() || provider.size() != (provider.isMember("storyModel") ? 10u : 9u) || !IsText(provider["id"], 64) ||
            !provider["type"].isString() || !provider["enabled"].isBool())
            throw std::invalid_argument("Invalid provider fields.");
        const auto& tasks = provider["tasks"];
        if (!tasks.isArray() || tasks.size() > 2)
            throw std::invalid_argument("Invalid inference task permissions.");
        std::unordered_set<std::string> permissions;
        for (const auto& task : tasks)
            if ((task != "searching" && task != "story_analysis") || !permissions.insert(task.asString()).second)
                throw std::invalid_argument("Invalid inference task permissions.");
        if (provider.isMember("storyModel") && (!provider["storyModel"].isString() ||
            (!provider["storyModel"].asString().empty() && !IsText(provider["storyModel"], 150))))
            throw std::invalid_argument("Invalid story analysis model.");
        const auto& model = provider["searchModel"];
        if (!model.isString() || (!model.asString().empty() && !IsText(model, 150)))
            throw std::invalid_argument("Invalid search model.");
        if (!ids.insert(provider["id"].asString()).second)
            throw std::invalid_argument("Duplicate provider ID.");
        const auto type = provider["type"].asString();
        if (type != "ollama" && type != "llama-cpp" && type != "openai-compatible")
            throw std::invalid_argument("Unknown inference provider type.");
        if (!IsText(provider["name"], 200))
            throw std::invalid_argument("Each provider needs a name of up to 200 UTF-8 bytes.");
        if (!IsEndpoint(provider["endpoint"]))
            throw std::invalid_argument("Enter an HTTP(S) server endpoint with no credentials, query or fragment.");
        if (!InRange(provider["timeoutSeconds"], 3600) || !InRange(provider["maxConcurrentRequests"], 100))
            throw std::invalid_argument("Timeout must be 1–3600 seconds and concurrency must be 1–100.");
    }
}

} // namespace Scriptorium
