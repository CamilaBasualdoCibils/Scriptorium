#pragma once

#include "PageReadiness.h"

#include <json/json.h>
#include <regex>
#include <optional>

namespace Scriptorium {

inline std::optional<std::string> SelectorXPath(std::string_view selector)
{
    // Provider-owned subset: a tag, or a tag/element with one attribute
    // existence or exact-value test. No quotes or XPath metacharacters pass through.
    static const std::regex syntax(R"(^(?:([a-z][a-z0-9-]*))?(?:\[([a-z][a-z0-9-]*)(?:=([a-zA-Z0-9_-]+))?\])?$)");
    const std::string value(selector);
    std::smatch parts;
    if (value.empty() || value.size() > 100 || !std::regex_match(value, parts, syntax)) return std::nullopt;
    std::string query = "//" + (parts[1].matched ? parts[1].str() : "*");
    if (parts[2].matched)
    {
        query += "[@" + parts[2].str();
        if (parts[3].matched) query += "='" + parts[3].str() + "'";
        query += ']';
    }
    return query;
}

inline Json::Value EncodePageReadiness(const PageReadinessPolicy& policy)
{
    Json::Value result(Json::objectValue);
    result["groups"] = Json::Value(Json::arrayValue);
    for (const auto& group : policy.groups)
    {
        Json::Value entry;
        entry["any"] = group.any;
        for (const auto& condition : group.conditions)
        {
            Json::Value rule;
            rule["kind"] = static_cast<int>(condition.kind);
            rule["window"] = Json::Int64(condition.window.count());
            rule["selector"] = condition.selector;
            rule["after"] = static_cast<int>(condition.after);
            entry["conditions"].append(std::move(rule));
        }
        result["groups"].append(std::move(entry));
    }
    return result;
}

inline std::optional<PageReadinessPolicy> DecodePageReadiness(const Json::Value& value)
{
    if (!value.isObject() || !value["groups"].isArray() || value["groups"].size() > 8) return std::nullopt;
    PageReadinessPolicy result;
    for (const auto& entry : value["groups"])
    {
        if (!entry.isObject() || !entry["any"].isBool() || !entry["conditions"].isArray() ||
            entry["conditions"].empty() || entry["conditions"].size() > 12) return std::nullopt;
        ReadinessGroup group{entry["any"].asBool(), {}};
        for (const auto& rule : entry["conditions"])
        {
            if (!rule.isObject() || !rule["kind"].isInt() || !rule["window"].isInt64() ||
                !rule["selector"].isString() || !rule["after"].isInt()) return std::nullopt;
            const auto kind = rule["kind"].asInt();
            const auto after = rule["after"].asInt();
            const auto window = rule["window"].asInt64();
            if (kind < 0 || kind > static_cast<int>(ReadinessKind::FixedDelay) ||
                after < 0 || after > static_cast<int>(ReadinessEvent::LoadComplete) ||
                window < 0 || window > 2000) return std::nullopt;
            auto selector = rule["selector"].asString();
            if (kind == static_cast<int>(ReadinessKind::ElementPresent) || kind == static_cast<int>(ReadinessKind::ElementAbsent))
            {
                if (!SelectorXPath(selector)) return std::nullopt;
            }
            else if (!selector.empty()) return std::nullopt;
            group.conditions.push_back({static_cast<ReadinessKind>(kind), std::chrono::milliseconds(window),
                std::move(selector), static_cast<ReadinessEvent>(after)});
        }
        result.groups.push_back(std::move(group));
    }
    return result;
}

}
