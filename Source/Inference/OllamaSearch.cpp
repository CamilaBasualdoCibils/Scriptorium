#include "OllamaSearch.h"
#include "Network/DiscoveryHttp.h"

#include <spdlog/spdlog.h>

#include <drogon/HttpClient.h>
#include <algorithm>
#include <regex>
#include <stdexcept>
#include <utility>

namespace Scriptorium {

std::optional<SearchModel> ResolveSearchModel(const Json::Value& providers, std::string& reason)
{
    std::optional<SearchModel> selected;
    bool missingModel = false;
    static const std::regex localEndpoint(R"(^http://(?:127\.0\.0\.1|\[::1\])(?::[0-9]{1,5})?/?$)");
    static const std::regex localTag(R"(^[A-Za-z0-9_.:/-]{1,150}$)");
    if (providers.isArray())
        for (const auto& item : providers)
        {
            if (!item.isObject() || item["enabled"] != true || item["type"] != "ollama" ||
                !item["tasks"].isArray() || item["tasks"].size() != 1 || item["tasks"][0] != "searching" ||
                !item["endpoint"].isString() || !item["searchModel"].isString() || !item["timeoutSeconds"].isUInt())
                continue;
            auto endpoint = item["endpoint"].asString();
            auto model = item["searchModel"].asString();
            if (model.empty()) missingModel = true;
            if (!std::regex_match(endpoint, localEndpoint) || !std::regex_match(model, localTag) ||
                model.ends_with("-cloud") || model.ends_with(":cloud") || model.ends_with("-remote")) continue;
            if (selected)
            {
                reason = "More than one local Ollama provider permits Searching. Enable exactly one.";
                return std::nullopt;
            }
            if (endpoint.ends_with('/')) endpoint.pop_back();
            selected = SearchModel{std::move(endpoint), std::move(model), item["timeoutSeconds"].asUInt()};
        }
    if (!selected) reason = missingModel
        ? "The Searching-enabled Ollama provider has no Search model. Enter a model tag in Settings → Inference and save."
        : "Configure one enabled local Ollama provider with Searching permission and a local model tag.";
    return selected;
}

bool IsOllamaSearchModelReady(const SearchModel& settings, std::stop_token stop)
{
    Json::Value body;
    body["model"] = settings.model;
    auto client = drogon::HttpClient::newHttpClient(settings.endpoint);
    auto request = drogon::HttpRequest::newHttpJsonRequest(body);
    request->setMethod(drogon::Post);
    request->setPath("/api/show");
    spdlog::debug("Checking Ollama search model readiness");
    const auto [status, reply] = WaitForDiscoveryHttp(client, request, std::min(5u, settings.timeoutSeconds), stop);
    if (status != drogon::ReqResult::Ok || !reply || reply->statusCode() != drogon::k200OK ||
        reply->body().size() > 1024 * 1024) return false;
    const auto json = reply->getJsonObject();
    if (!json || !json->isObject()) return false;
    const auto& model = std::as_const(*json);
    const auto remote = [](const Json::Value& field) {
        return !field.isNull() && (!field.isString() || !field.asString().empty());
    };
    if (!model["capabilities"].isArray() || remote(model["remote_host"]) || remote(model["remote_model"])) return false;
    for (const auto& capability : model["capabilities"])
        if (capability == "tools") return true;
    return false;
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
