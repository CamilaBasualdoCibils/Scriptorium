#include "RobotsPolicyService.h"

#include <spdlog/spdlog.h>

#include <algorithm>
#include <charconv>
#include <regex>
#include <sstream>

namespace Scriptorium {
namespace {
using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;

std::string Trim(std::string text)
{
    const auto start = text.find_first_not_of(" \r\t\n");
    return start == std::string::npos ? std::string{} :
        text.substr(start, text.find_last_not_of(" \r\t\n") - start + 1);
}

std::string Lower(std::string value)
{
    for (auto& c : value) if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
    return value;
}

bool Unreserved(unsigned char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
        (c >= '0' && c <= '9') || c == '-' || c == '.' || c == '_' || c == '~';
}

// Compare percent-encoded reserved octets distinctly from literal delimiters.
std::string Normalize(std::string_view input)
{
    constexpr std::string_view hex = "0123456789ABCDEF";
    std::string output;
    for (std::size_t i = 0; i < input.size(); ++i)
    {
        unsigned char c = input[i];
        bool encoded = false;
        if (c == '%' && i + 2 < input.size())
        {
            unsigned value{};
            const auto decoded = std::from_chars(input.data() + i + 1, input.data() + i + 3, value, 16);
            if (decoded.ec == std::errc{} && decoded.ptr == input.data() + i + 3)
            {
                c = static_cast<unsigned char>(value);
                i += 2;
                encoded = true;
            }
        }
        if (c >= 128 || (encoded && !Unreserved(c)))
        {
            output += '%';
            output += hex[c >> 4];
            output += hex[c & 15];
        }
        else output += static_cast<char>(c);
    }
    return output;
}

bool MatchesRobotsPath(std::string_view rule, std::string_view path)
{
    const bool endAnchored = rule.ends_with('$');
    if (endAnchored) rule.remove_suffix(1);
    std::size_t pattern = 0, cursor = 0, star = std::string_view::npos, retry = 0;
    while (cursor < path.size())
    {
        if (pattern == rule.size() && !endAnchored) return true;
        if (pattern < rule.size() && rule[pattern] == '*') { star = pattern++; retry = cursor; }
        else if (pattern < rule.size() && rule[pattern] == path[cursor]) { ++pattern; ++cursor; }
        else if (star != std::string_view::npos) { pattern = star + 1; cursor = ++retry; }
        else return false;
    }
    while (pattern < rule.size() && rule[pattern] == '*') ++pattern;
    return pattern == rule.size();
}

} // namespace

bool RobotsPolicy::Allows(std::string_view productToken, std::string_view pathAndQuery) const
{
    struct Match { std::size_t length{}; bool allowed{true}; };
    Match dedicated, wildcard;
    bool dedicatedGroup = false, wildcardGroup = false, hasRule = false, foundDedicated = false;
    const auto token = Lower(std::string(productToken));
    const auto path = Normalize(pathAndQuery);
    std::string rules = rules_;
    if (rules.starts_with("\xef\xbb\xbf")) rules.erase(0, 3);
    std::replace(rules.begin(), rules.end(), '\r', '\n');
    std::istringstream input(rules);
    for (std::string line; std::getline(input, line);)
    {
        if (const auto comment = line.find('#'); comment != std::string::npos) line.resize(comment);
        const auto colon = line.find(':');
        if (colon == std::string::npos) continue;
        const auto key = Lower(Trim(line.substr(0, colon)));
        const auto value = Trim(line.substr(colon + 1));
        if (key == "user-agent")
        {
            if (hasRule) dedicatedGroup = wildcardGroup = hasRule = false;
            if (Lower(value) == token) dedicatedGroup = foundDedicated = true;
            if (value == "*") wildcardGroup = true;
            continue;
        }
        if (key != "allow" && key != "disallow") continue;
        hasRule = true;
        if (!value.starts_with('/')) continue;
        const auto normalized = Normalize(value);
        if (!MatchesRobotsPath(normalized, path)) continue;
        const auto update = [&](Match& match) {
            if (normalized.size() > match.length || (normalized.size() == match.length && key == "allow"))
                match = {normalized.size(), key == "allow"};
        };
        if (dedicatedGroup) update(dedicated);
        if (wildcardGroup) update(wildcard);
    }
    return (foundDedicated ? dedicated : wildcard).allowed;
}

RobotsPolicyService::RobotsPolicyService(Retrieve http) : http_(std::move(http)) {}

RobotsPolicyService& RobotsPolicyService::Shared()
{
    static RobotsPolicyService service;
    return service;
}

RobotsPolicyLookup RobotsPolicyService::Get(const std::string& origin, Clock::time_point deadline,
                                            std::stop_token cancellation, std::chrono::milliseconds interval)
{
    // Only provider-owned HTTPS origins. The standard cURL transport also
    // verifies TLS and the resolved destination, and never follows a policy redirect.
    static const std::regex httpsOrigin(R"(https://[a-zA-Z0-9.-]+(:[0-9]{1,5})?)");
    if (origin.size() > 512 || !std::regex_match(origin, httpsOrigin))
        throw RetrieverFailure({RetrievalCode::InvalidRequest, "Invalid robots policy origin."});

    std::unique_lock lock(mutex_);
    const auto ready = [&] { return !entries_.contains(origin) || !entries_.at(origin).loading; };
    if (!changed_.wait_until(lock, cancellation, deadline, ready) || cancellation.stop_requested())
        throw RetrieverFailure({cancellation.stop_requested() ? RetrievalCode::Cancelled : RetrievalCode::Timeout,
                                "Robots policy lookup stopped."});
    if (Clock::now() >= deadline)
        throw RetrieverFailure({RetrievalCode::Timeout, "Robots policy deadline expired."});
    if (auto found = entries_.find(origin); found != entries_.end() && found->second.expires > Clock::now())
    {
        spdlog::debug("Reusing cached robots policy result");
        if (found->second.failure)
        {
            auto failure = *found->second.failure;
            failure.requestsUsed = 0;
            spdlog::debug("Cached robots failure ({}, prior upstream HTTP {})",
                          RetrievalCodeName(failure.code), failure.status.value_or(0));
            if (failure.code == RetrievalCode::RateLimited && failure.status == 429)
                failure.retryAfter = std::max(0s, std::chrono::ceil<std::chrono::seconds>(found->second.expires - Clock::now()));
            failure.status.reset();
            failure.message = "Cached robots policy denial or retrieval failure. Try again later.";
            throw RetrieverFailure(std::move(failure));
        }
        return {found->second.policy, 0};
    }
    std::erase_if(entries_, [](const auto& item) { return !item.second.loading && item.second.expires <= Clock::now(); });
    if (entries_.size() >= 128)
        throw RetrieverFailure({RetrievalCode::Unavailable, "Robots policy cache is busy."});
    entries_[origin].loading = true;
    lock.unlock();

    std::shared_ptr<const RobotsPolicy> policy;
    std::optional<RetrieverError> failure;
    unsigned requestsUsed = 0;
    try
    {
        RetrieverRequest request;
        request.url = origin + "/robots.txt";
        request.deadline = deadline;
        request.cancellation = cancellation;
        request.maxBytes = 512 * 1024;
        request.maxRequests = 1;
        request.maxRedirects = 0;
        request.connectTimeout = 5s;
        request.requestInterval = interval;
        request.headers = {{"Accept", "text/plain"}, {"User-Agent", std::string(MetadataCrawlerUserAgent)}};
        spdlog::info("Robots policy retrieval started (standard HTTP client)");
        auto result = http_(request);
        if (auto* error = std::get_if<RetrieverError>(&result)) failure = *error;
        else
        {
            auto& response = std::get<RetrieverResponse>(result);
            requestsUsed = response.requestsUsed;
            const bool html = std::ranges::any_of(response.headers, [](const auto& header) {
                return Lower(header.first) == "content-type" &&
                       (Lower(header.second).starts_with("text/html") || Lower(header.second).starts_with("application/xhtml"));
            });
            if (response.status != 200 || response.effectiveUrl != request.url || html ||
                response.body.size() > request.maxBytes || response.body.find('<') != std::string::npos)
            {
                failure = RetrieverError{RetrievalCode::InvalidResponse, "Robots policy response was not usable.",
                                         response.status >= 100 ? std::optional<long>(response.status) : std::nullopt};
                failure->requestsUsed = requestsUsed;
            }
            else policy = std::make_shared<RobotsPolicy>(std::move(response.body));
        }
    }
    catch (const std::exception&)
    {
        failure = RetrieverError{RetrievalCode::InvalidResponse, "Robots policy retrieval failed."};
    }

    lock.lock();
    auto& entry = entries_.at(origin);
    entry.loading = false;
    entry.policy = policy;
    entry.failure = failure;
    entry.expires = Clock::now() + (failure ? 60s : 30min);
    if (failure && failure->retryAfter)
    {
        const auto retryAt = Clock::now() + *failure->retryAfter;
        entry.expires = failure->status == 429 ? retryAt : std::max(entry.expires, retryAt);
    }
    if (failure && (failure->code == RetrievalCode::Cancelled || failure->code == RetrievalCode::Timeout ||
                    (failure->code == RetrievalCode::RateLimited && !failure->status)))
        entry.expires = Clock::now();
    lock.unlock();
    changed_.notify_all();
    if (failure)
    {
        if (failure->status)
            spdlog::warn("Robots policy retrieval failed ({}, upstream HTTP {}, requests {})",
                         RetrievalCodeName(failure->code), *failure->status, failure->requestsUsed);
        else
            spdlog::warn("Robots policy retrieval failed ({}, no upstream status, requests {})",
                         RetrievalCodeName(failure->code), failure->requestsUsed);
        throw RetrieverFailure(*failure);
    }
    spdlog::info("Robots policy retrieval completed (HTTP 200, {} requests)", requestsUsed);
    return {std::move(policy), requestsUsed};
}

} // namespace Scriptorium
