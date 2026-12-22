#include "OllamaSearch.h"
#include "Network/DiscoveryHttp.h"

#include <spdlog/spdlog.h>

#include <drogon/HttpClient.h>
#include <algorithm>
#include <regex>
#include <stdexcept>
#include <utility>

namespace Scriptorium {

namespace {

bool HasTask(const Json::Value& provider, std::string_view task)
{
    return provider["tasks"].isArray() && std::ranges::any_of(provider["tasks"], [&](const auto& entry) {
        return entry.isString() && entry.asString() == task;
    });
}

std::optional<SearchModel> LocalModel(const Json::Value& item, const char* field)
{
    static const std::regex localEndpoint(R"(^http://(?:127\.0\.0\.1|\[::1\])(?::[0-9]{1,5})?/?$)");
    static const std::regex localTag(R"(^[A-Za-z0-9_.:/-]{1,150}$)");
    if (!item.isObject() || item["enabled"] != true || item["type"] != "ollama" ||
        !item["endpoint"].isString() || !item[field].isString() || !item["timeoutSeconds"].isUInt())
        return std::nullopt;
    auto endpoint = item["endpoint"].asString();
    auto model = item[field].asString();
    if (!std::regex_match(endpoint, localEndpoint) || !std::regex_match(model, localTag) ||
        model.ends_with("-cloud") || model.ends_with(":cloud") || model.ends_with("-remote"))
        return std::nullopt;
    if (endpoint.ends_with('/')) endpoint.pop_back();
    return SearchModel{std::move(endpoint), std::move(model), item["timeoutSeconds"].asUInt(), item["id"].isString() ? item["id"].asString() : std::string{}};
}

} // namespace

std::optional<SearchModel> ResolveSearchModel(const Json::Value& providers, std::string& reason)
{
    std::optional<SearchModel> selected;
    bool missingModel = false;
    if (providers.isArray())
        for (const auto& item : providers)
        {
            if (!item.isObject() || !HasTask(item, "searching")) continue;
            if (item["enabled"] == true && item["type"] == "ollama" &&
                item["searchModel"].isString() && item["searchModel"].asString().empty()) missingModel = true;
            auto model = LocalModel(item, "searchModel");
            if (!model) continue;
            if (selected)
            {
                reason = "More than one local Ollama provider permits Searching. Enable exactly one.";
                return std::nullopt;
            }
            selected = std::move(model);
        }
    if (!selected) reason = missingModel
        ? "The Searching-enabled Ollama provider has no Search model. Enter a model tag in Settings → Inference and save."
        : "Configure one enabled local Ollama provider with Searching permission and a local model tag.";
    return selected;
}

std::optional<SearchModel> ResolveStoryAnalysisModel(const Json::Value& providers, std::string_view id)
{
    if (providers.isArray())
        for (const auto& item : providers)
            if (item.isObject() && item["id"].isString() && item["id"].asString() == id &&
                HasTask(item, "story_analysis"))
                return LocalModel(item, "storyModel");
    return std::nullopt;
}

bool IsOllamaLocalModelReady(const SearchModel& settings, bool requiresTools, std::stop_token stop)
{
    Json::Value body;
    body["model"] = settings.model;
    auto client = drogon::HttpClient::newHttpClient(settings.endpoint);
    auto request = drogon::HttpRequest::newHttpJsonRequest(body);
    request->setMethod(drogon::Post);
    request->setPath("/api/show");
    spdlog::debug("Checking local Ollama model readiness");
    const auto [status, reply] = WaitForDiscoveryHttp(client, request, std::min(5u, settings.timeoutSeconds), stop);
    if (status != drogon::ReqResult::Ok || !reply || reply->statusCode() != drogon::k200OK ||
        reply->body().size() > 1024 * 1024) return false;
    const auto json = reply->getJsonObject();
    if (!json || !json->isObject()) return false;
    const auto& model = std::as_const(*json);
    const auto remote = [](const Json::Value& field) {
        return !field.isNull() && (!field.isString() || !field.asString().empty());
    };
    if (remote(model["remote_host"]) || remote(model["remote_model"])) return false;
    if (!requiresTools) return true;
    if (!model["capabilities"].isArray()) return false;
    for (const auto& capability : model["capabilities"])
        if (capability == "tools") return true;
    return false;
}

bool IsOllamaSearchModelReady(const SearchModel& settings, std::stop_token stop)
{
    return IsOllamaLocalModelReady(settings, true, stop);
}

AnalysisModel MakeOllamaAnalysisModel(SearchModel settings, std::stop_token stop)
{
    return [settings = std::move(settings), stop](const Json::Value& messages, const Json::Value& tools,
                                   const Json::Value& format, AnalysisDeadline deadline) {
        const auto remaining = std::chrono::duration<double>(deadline - AnalysisClock::now()).count();
        if (remaining <= 0) throw std::runtime_error("Inference time budget expired");
        Json::Value body;
        body["model"] = settings.model;
        body["stream"] = false;
        body["think"] = false;
        body["options"]["num_ctx"] = 8192;
        body["options"]["temperature"] = 0.1;
        body["options"]["num_predict"] = 1000;
        body["messages"] = messages;
        if (!tools.empty()) body["tools"] = tools;
        if (!format.isNull()) body["format"] = format;
        auto client = drogon::HttpClient::newHttpClient(settings.endpoint);
        auto request = drogon::HttpRequest::newHttpJsonRequest(body);
        request->setMethod(drogon::Post);
        request->setPath("/api/chat");
        spdlog::debug("Sending Ollama analysis request ({} messages)", messages.size());
        const auto [status, reply] = WaitForDiscoveryHttp(client, request, std::min<double>(settings.timeoutSeconds, remaining), stop);
        spdlog::trace("Ollama analysis response received (transport {}, HTTP {})",
                      static_cast<int>(status), reply ? static_cast<int>(reply->statusCode()) : 0);
        if (status != drogon::ReqResult::Ok || !reply || reply->statusCode() != drogon::k200OK ||
            reply->body().size() > 32000)
            throw std::runtime_error("Ollama search request failed");
        const auto json = reply->getJsonObject();
        if (!json || !json->isObject() || !std::as_const(*json)["message"].isObject())
            throw std::runtime_error("Invalid Ollama chat response");
        return std::as_const(*json)["message"];
    };
}

} // namespace Scriptorium
