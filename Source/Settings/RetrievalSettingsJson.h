#pragma once

#include "Settings/SourceInstance.h"
#include <json/json.h>
#include <stdexcept>

namespace Scriptorium {

template<class Fields>
Json::Value RetrievalSchema(const Fields& fields)
{
    Json::Value result(Json::arrayValue);
    for (const auto& field : fields)
    {
        Json::Value entry;
        entry["key"] = std::string(field.key);
        entry["label"] = std::string(field.label);
        entry["min"] = field.minimum;
        entry["max"] = field.maximum;
        entry["defaultValue"] = field.defaultValue;
        result.append(std::move(entry));
    }
    return result;
}

template<class Options, class Fields>
void ReadRetrievalFields(Options& options, const Json::Value& source, const Fields& fields)
{
    if (!source.isObject()) throw std::invalid_argument("Expected retrieval settings object.");
    for (const auto& key : source.getMemberNames())
    {
        bool found = false;
        for (const auto& field : fields)
        {
            if (field.key != key) continue;
            if (!source[key].isUInt() || source[key].asUInt() < field.minimum || source[key].asUInt() > field.maximum)
                throw std::invalid_argument(std::string(field.label) + " must be a whole number from " +
                                            std::to_string(field.minimum) + " to " + std::to_string(field.maximum) + ".");
            options.*field.member = source[key].asUInt();
            found = true;
            break;
        }
        if (!found) throw std::invalid_argument("Unsupported retrieval setting.");
    }
}

template<class Options, class Fields>
Json::Value WriteRetrievalFields(const Options& options, const Fields& fields)
{
    Json::Value result(Json::objectValue);
    for (const auto& field : fields)
        if (options.*field.member) result[std::string(field.key)] = *(options.*field.member);
    return result;
}

inline void ReadTransportSettings(RetrieverOptions& options, const Json::Value& source)
{
    if (!source.isObject()) throw std::invalid_argument("Expected retriever settings object.");
    for (const auto& key : source.getMemberNames())
    {
        if (key == "curl") ReadRetrievalFields(options.curl, source[key], CurlFields);
        else if (key == "curl-impersonate") ReadRetrievalFields(options.impersonate, source[key], CurlFields);
        else if (key == "chromium" && source[key].isObject() && source[key].empty()) continue;
        else throw std::invalid_argument("This retriever has no transport-specific settings.");
    }
}

inline Json::Value WriteTransportSettings(const RetrieverOptions& options)
{
    Json::Value result(Json::objectValue);
    result["curl"] = WriteRetrievalFields(options.curl, CurlFields);
    result["curl-impersonate"] = WriteRetrievalFields(options.impersonate, CurlFields);
    return result;
}

} // namespace Scriptorium
