#include "RedditSearch.h"
#include "RedditReadiness.h"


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

bool RedditAccessConfigured(std::string_view accessMethod)
{
    if (accessMethod == "public_web") return true;
    return accessMethod == "official_api" &&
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
    return [](const SearchRequest& search, AnalysisDeadline deadline, std::stop_token stop) mutable {
        if (!RedditAccessConfigured(search.accessMethod)) throw std::runtime_error("Reddit Official API credentials are not configured.");
        if (!Word(search.subreddit, 21) || (!search.author.empty() && !Word(search.author, 32)))
            throw std::runtime_error("Invalid subreddit or Reddit author.");
        const auto now = AnalysisClock::now();
        const auto seconds = std::chrono::duration<double>(deadline - now).count();
        if (seconds <= 0)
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

        const bool api = search.accessMethod == "official_api";
        RetrieverRequest request;
        request.url = std::string(api ? "https://oauth.reddit.com" : "https://www.reddit.com") +
            "/r/" + search.subreddit + "/search/?q=" + EncodeQuery(query) +
            "&restrict_sr=on&type=link&limit=25&sort=relevance";
        request.deadline = std::min(deadline, now + std::chrono::seconds(12));
        request.cancellation = stop;
        request.maxBytes = 1024 * 1024;
        request.headers.emplace_back("Accept", api ? "application/json" : "text/html");
        if (!RedditUsesBrowserReadiness(search.retriever))
            request.headers.emplace_back("User-Agent", api ? Credentials("SCRIPTORIUM_REDDIT_USER_AGENT") : "Scriptorium/0.1 (authorized discovery)");
        if (api) request.headers.emplace_back("Authorization", "Bearer " + Credentials("SCRIPTORIUM_REDDIT_ACCESS_TOKEN"));
        if (RedditUsesBrowserReadiness(search.retriever))
        {
            if (api)
                throw RetrieverFailure({RetrievalCode::UnsupportedCapability, "Use an HTTP retriever for the Reddit Official API."});
            request.readiness = RedditSearchReadiness();
            request.inspectDocument = [](const RetrieverResponse& response) -> std::optional<RetrieverError> {
                try { (void)ParseRedditWeb(response.body); }
                catch (const RetrieverFailure& failure)
                {
                    auto error = failure.Error();
                    error.status = response.status;
                    return error;
                }
                catch (const std::runtime_error&) {}
                return std::nullopt;
            };
        }
        if (!search.retrieve) throw std::runtime_error("Selected retriever unavailable.");
        const auto result = search.retrieve(request);
        if (const auto* error = std::get_if<RetrieverError>(&result)) throw RetrieverFailure(*error);
        const auto& reply = std::get<RetrieverResponse>(result);
        if (!api)
        {
            std::string contentType = "(missing)";
            for (const auto& [name, value] : reply.headers)
                if (name == "content-type")
                {
                    const auto semicolon = value.find(';');
                    const auto type = value.substr(0, semicolon);
                    if (type.size() < 80 && type.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789/.-+") == std::string::npos)
                        contentType = type;
                }
            try { return ParseRedditWeb(reply.renderedHtml ? *reply.renderedHtml : reply.body); }
            catch (const RetrieverFailure& error)
            {
                throw RetrieverFailure({error.Error().code,
                    std::string(error.what()) + " HTTP=" + std::to_string(reply.status) + "; content-type=" + contentType + ".",
                    reply.status});
            }
            catch (const std::exception& error)
            {
                throw std::runtime_error(std::string(error.what()) + " HTTP=" +
                    std::to_string(reply.status) + "; content-type=" + contentType + ".");
            }
        }
        Json::Value json;
        Json::Reader reader;
        if (!reader.parse(reply.body, json, false)) throw std::runtime_error("Invalid Reddit response.");
        return ParseRedditListing(json);
    };
}

} // namespace Scriptorium
