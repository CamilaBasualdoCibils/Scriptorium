#include "RetrieverWire.h"

#include <stdexcept>

namespace Scriptorium {
namespace {

std::string Hex(std::string_view bytes)
{
    constexpr char alphabet[] = "0123456789abcdef";
    std::string result;
    result.reserve(bytes.size() * 2);
    for (unsigned char byte : bytes)
    {
        result += alphabet[byte >> 4];
        result += alphabet[byte & 15];
    }
    return result;
}

std::string Unhex(const Json::Value& json, std::size_t limit)
{
    if (!json.isString()) throw std::runtime_error("Invalid wire body");
    const auto encoded = json.asString();
    if (encoded.size() % 2 || encoded.size() > limit * 2) throw std::runtime_error("Oversized wire body");
    auto digit = [](char c) -> unsigned {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        throw std::runtime_error("Invalid wire byte");
    };
    std::string decoded;
    decoded.reserve(encoded.size() / 2);
    for (std::size_t index = 0; index < encoded.size(); index += 2)
        decoded += static_cast<char>((digit(encoded[index]) << 4) | digit(encoded[index + 1]));
    return decoded;
}

Json::Value EncodeHeaders(const Headers& headers)
{
    Json::Value result(Json::arrayValue);
    for (const auto& [name, value] : headers)
    {
        Json::Value pair(Json::arrayValue);
        pair.append(name);
        pair.append(value);
        result.append(std::move(pair));
    }
    return result;
}

Headers DecodeHeaders(const Json::Value& json)
{
    if (!json.isArray() || json.size() > 4096) throw std::runtime_error("Invalid wire headers");
    Headers result;
    std::size_t bytes{};
    for (const auto& pair : json)
    {
        if (!pair.isArray() || pair.size() != 2 || !pair[0].isString() || !pair[1].isString())
            throw std::runtime_error("Invalid wire header");
        auto name = pair[0].asString();
        auto value = pair[1].asString();
        bytes += name.size() + value.size();
        if (bytes > 65536) throw std::runtime_error("Oversized wire headers");
        result.emplace_back(std::move(name), std::move(value));
    }
    return result;
}

} // namespace

Json::Value EncodeRequest(const RetrieverRequest& request, bool fixture)
{
    Json::Value json;
    json["url"] = request.url;
    json["method"] = request.method;
    json["headers"] = EncodeHeaders(request.headers);
    json["body"] = Hex(request.body);
    // CLOCK_MONOTONIC is shared by parent and helper.
    json["deadline"] = Json::Int64(std::chrono::duration_cast<std::chrono::nanoseconds>(
        request.deadline.time_since_epoch()).count());
    json["maxBytes"] = Json::UInt64(request.maxBytes);
    json["maxRequests"] = request.maxRequests;
    json["maxAttempts"] = request.maxAttempts;
    json["maxRedirects"] = request.maxRedirects;
    json["intervalMs"] = Json::Int64(request.requestInterval.count());
    json["connectMs"] = Json::Int64(request.connectTimeout.count());
    json["documentOnly"] = request.documentOnly;
    json["revalidate"] = request.revalidate;
    json["fixture"] = fixture;
    return json;
}

RetrieverRequest DecodeRequest(const Json::Value& json)
{
    if (!json.isObject() || !json["url"].isString() || !json["method"].isString() ||
        !json["deadline"].isInt64() || !json["maxBytes"].isUInt64() || !json["maxRequests"].isUInt() ||
        !json["revalidate"].isBool() || !json["fixture"].isBool())
        throw std::runtime_error("Invalid helper request");
    RetrieverRequest request;
    request.url = json["url"].asString();
    request.method = json["method"].asString();
    request.headers = DecodeHeaders(json["headers"]);
    request.body = Unhex(json["body"], 1024 * 1024);
    request.deadline = std::chrono::steady_clock::time_point(
        std::chrono::duration_cast<std::chrono::steady_clock::duration>(
            std::chrono::nanoseconds(json["deadline"].asInt64())));
    request.maxBytes = json["maxBytes"].asUInt64();
    request.maxRequests = json["maxRequests"].asUInt();
    request.maxAttempts = json["maxAttempts"].asUInt();
    request.maxRedirects = json["maxRedirects"].asUInt();
    request.requestInterval = std::chrono::milliseconds(json["intervalMs"].asInt64());
    request.connectTimeout = std::chrono::milliseconds(json["connectMs"].asInt64());
    request.documentOnly = json["documentOnly"].asBool();
    request.revalidate = json["revalidate"].asBool();
    return request;
}

Json::Value EncodeResult(const RetrieverResult& result)
{
    Json::Value json;
    if (const auto* error = std::get_if<RetrieverError>(&result))
    {
        json["error"] = static_cast<int>(error->code);
        json["message"] = error->message;
        json["requestsUsed"] = error->requestsUsed;
        json["responseBytes"] = Json::UInt64(error->responseBytes);
        if (error->redirectTarget) json["redirectTarget"] = *error->redirectTarget;
        if (error->status) json["status"] = Json::Int64(*error->status);
        if (error->retryAfter) json["retryAfter"] = Json::Int64(error->retryAfter->count());
        return json;
    }
    const auto& response = std::get<RetrieverResponse>(result);
    json["status"] = Json::Int64(response.status);
    json["headers"] = EncodeHeaders(response.headers);
    json["body"] = Hex(response.body);
    json["url"] = response.effectiveUrl;
    json["requestsUsed"] = response.requestsUsed;
    json["elapsed"] = Json::Int64(response.elapsed.count());
    return json;
}

RetrieverResult DecodeResult(const Json::Value& json)
{
    if (!json.isObject()) throw std::runtime_error("Invalid helper response");
    if (json.isMember("error"))
    {
        if (!json["error"].isInt() || json["error"].asInt() < 0 ||
            json["error"].asInt() > static_cast<int>(RetrievalCode::RedirectDenied) ||
            !json["message"].isString() || json["message"].asString().size() > 512)
            throw std::runtime_error("Invalid helper error");
        RetrieverError error{static_cast<RetrievalCode>(json["error"].asInt()), json["message"].asString()};
        error.requestsUsed = json["requestsUsed"].asUInt();
        error.responseBytes = json["responseBytes"].asUInt64();
        if (json["redirectTarget"].isString()) error.redirectTarget = json["redirectTarget"].asString();
        if (json["status"].isInt64()) error.status = json["status"].asInt64();
        if (json["retryAfter"].isInt64()) error.retryAfter = std::chrono::seconds(json["retryAfter"].asInt64());
        return error;
    }
    if (!json["status"].isInt64() || !json["url"].isString() || !json["elapsed"].isInt64())
        throw std::runtime_error("Invalid helper result");
    return RetrieverResponse{json["status"].asInt64(), DecodeHeaders(json["headers"]),
        Unhex(json["body"], 16 * 1024 * 1024), json["url"].asString(),
        std::chrono::milliseconds(json["elapsed"].asInt64()), {}, json["requestsUsed"].asUInt()};
}

} // namespace Scriptorium
