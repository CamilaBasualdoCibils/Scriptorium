#include "RedditSearch.h"
#include "Network/DiscoveryHttp.h"

#include <drogon/HttpClient.h>
#include <algorithm>
#include <cstdlib>
#include <stdexcept>

namespace Scriptorium {
namespace {

std::string Credentials(const char* name)
{
    const auto* value = std::getenv(name);
    if (!value) return {};
    std::string text(value);
    if (text.size() > 4096 || std::ranges::any_of(text, [](unsigned char c) { return c < 32 || c == 127; })) return {};
    return text;
}

bool Word(std::string_view text, std::size_t limit)
{
    return !text.empty() && text.size() <= limit && std::ranges::all_of(text, [](unsigned char c) {
        return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
               (c >= '0' && c <= '9') || c == '_' || c == '-';
    });
}

} // namespace

bool RedditAccessConfigured()
{
    return Credentials("SCRIPTORIUM_REDDIT_APPROVED") == "1" &&
        !Credentials("SCRIPTORIUM_REDDIT_ACCESS_TOKEN").empty() &&
        !Credentials("SCRIPTORIUM_REDDIT_USER_AGENT").empty();
}

std::vector<RedditPost> ParseRedditListing(const Json::Value& response)
{
    if (!response.isObject()) throw std::runtime_error("Invalid Reddit response.");
    const auto& listing = response["data"];
    if (!listing.isObject() || !listing["children"].isArray()) throw std::runtime_error("Expected a Reddit listing.");
    std::vector<RedditPost> posts;
    for (const auto& child : listing["children"])
    {
        if (posts.size() == 25) break;
        if (!child.isObject() || child["kind"] != "t3" || !child["data"].isObject()) continue;
        const auto& data = child["data"];
        if (!data["id"].isString() || !data["subreddit"].isString() || !data["title"].isString() ||
            !data["author"].isString() || !data["created_utc"].isNumeric()) continue;
        const auto timestamp = data["created_utc"].asDouble();
        if (timestamp < 0 || timestamp > 4102444800.0 || data["over_18"] == true) continue;
        posts.push_back({data["id"].asString(), data["subreddit"].asString(), data["title"].asString(),
            data["author"].asString(), data["link_flair_text"].isString() ? data["link_flair_text"].asString() : "",
            static_cast<std::int64_t>(timestamp)});
    }
    return posts;
}

RedditTransport MakeRedditTransport()
{
    return [lastRequest = AnalysisDeadline{}](const SearchRequest& search, AnalysisDeadline deadline, std::stop_token stop) mutable {
        if (!RedditAccessConfigured()) throw std::runtime_error("Approved Reddit API access is not configured.");
        if (!Word(search.subreddit, 21) || (!search.author.empty() && !Word(search.author, 32)))
            throw std::runtime_error("Invalid subreddit or Reddit author.");
        const auto now = AnalysisClock::now();
        const auto seconds = std::chrono::duration<double>(deadline - now).count();
        if (seconds <= 0 || now - lastRequest < std::chrono::seconds(2))
            throw std::runtime_error("Reddit search is rate limited. Try again shortly.");

        std::string query;
        for (const char c : search.query)
        {
            // Prevent the title from creating additional Reddit search operators.
            if (c == '\\' || c == '"') query += '\\';
            query += c;
        }
        query = query.empty() ? "" : "title:\"" + query + "\"";
        if (!search.author.empty()) query += (query.empty() ? "author:" : " author:") + search.author;

        auto request = drogon::HttpRequest::newHttpRequest();
        request->setMethod(drogon::Get);
        request->setPath("/r/" + search.subreddit + "/search");
        request->setParameter("q", query);
        request->setParameter("restrict_sr", "on");
        request->setParameter("type", "link");
        request->setParameter("limit", "25");
        request->setParameter("sort", "relevance");
        request->addHeader("Authorization", "Bearer " + Credentials("SCRIPTORIUM_REDDIT_ACCESS_TOKEN"));
        request->addHeader("User-Agent", Credentials("SCRIPTORIUM_REDDIT_USER_AGENT"));
        request->addHeader("Accept", "application/json");
        auto client = drogon::HttpClient::newHttpClient("https://oauth.reddit.com");
        lastRequest = now;
        const auto [status, reply] = WaitForDiscoveryHttp(client, request, std::min(12.0, seconds), stop);
        if (status != drogon::ReqResult::Ok || !reply)
            throw std::runtime_error("Reddit API did not respond.");
        if (reply->statusCode() != drogon::k200OK)
            throw std::runtime_error("Reddit API returned HTTP " + std::to_string(reply->statusCode()) + ".");
        if (reply->body().size() > 1024 * 1024)
            throw std::runtime_error("Reddit response exceeds the size limit.");
        const auto json = reply->getJsonObject();
        if (!json) throw std::runtime_error("Invalid Reddit response.");
        return ParseRedditListing(*json);
    };
}

} // namespace Scriptorium
