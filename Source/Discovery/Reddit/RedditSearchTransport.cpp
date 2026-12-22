#include "RedditSearch.h"
#include "Providers/Reddit/RedditReadiness.h"
#include "Providers/Reddit/RedditDevvitClient.h"

#include <algorithm>
#include <stdexcept>
#include <regex>

namespace Scriptorium {
namespace {

bool Word(std::string_view text, std::size_t limit)
{
    return !text.empty() && text.size() <= limit && std::ranges::all_of(text, [](unsigned char c) {
        return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
               (c >= '0' && c <= '9') || c == '_' || c == '-';
    });
}

} // namespace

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

Json::Value DevvitSearchCriteria(const SearchRequest& search)
{
    static const std::regex subredditPattern("^[A-Za-z0-9_]{3,21}$");
    static const std::regex authorPattern("^[A-Za-z0-9_-]{1,32}$");
    if (!std::regex_match(search.subreddit, subredditPattern) || search.query.size() > 300 ||
        (search.query.empty() && search.author.empty()) || (!search.author.empty() && !std::regex_match(search.author, authorPattern)) ||
        std::ranges::any_of(search.query, [](unsigned char c) { return c < 32 || c == 127; }) ||
        (search.matchMode != "auto" && search.matchMode != "exact" && search.matchMode != "loose") ||
        (search.publishedAfter && (*search.publishedAfter < 0 || *search.publishedAfter > 4102444800LL)) ||
        (search.publishedBefore && (*search.publishedBefore < 0 || *search.publishedBefore > 4102444800LL)) ||
        (search.publishedAfter && search.publishedBefore && *search.publishedAfter > *search.publishedBefore))
        throw RetrieverFailure({RetrievalCode::InvalidRequest, "Invalid Devvit query or subreddit scope."});
    Json::Value input;
    input["query"] = search.query;
    input["subreddit"] = search.subreddit;
    if (!search.author.empty()) input["author"] = search.author;
    input["limit"] = static_cast<unsigned>(std::min<std::size_t>(search.limit, 25));
    input["matchMode"] = search.matchMode;
    if (search.publishedAfter) input["publishedAfter"] = Json::Int64(*search.publishedAfter);
    if (search.publishedBefore) input["publishedBefore"] = Json::Int64(*search.publishedBefore);
    return input;
}
RedditSearchCandidates SearchDevvit(const SearchRequest& search, AnalysisDeadline deadline, std::stop_token stop)
{
    const auto response = CallRedditDevvit(search.devvit, search.retriever, search.retrieve, "/external/v1/search", DevvitSearchCriteria(search), deadline, stop);
    if (!response["posts"].isArray() || response["posts"].size() > 25 || !response["count"].isUInt() || response["count"].asUInt() != response["posts"].size() || !response["partial"].isBool()) throw RetrieverFailure({RetrievalCode::InvalidResponse, "Invalid Devvit search response."});
    std::vector<RedditPost> posts;
    for (const auto& value : response["posts"]) posts.push_back(ReadDevvitPost(value, search.subreddit));
    const bool partial = response["partial"].asBool();
    std::string warning = partial ? "Devvit search coverage is incomplete." : "";
    if (partial && response["failure"].isString())
    {
        const auto failure = response["failure"].asString();
        if (failure == "rate_limited" || failure == "timeout" || failure == "upstream_unavailable" || failure == "unsupported_filter" || failure == "invalid_response")
            warning += " " + failure + ".";
    }
    return {std::move(posts), std::move(warning)};
}
RedditTransport MakeRedditTransport()
{
    return [](const SearchRequest& search, AnalysisDeadline deadline, std::stop_token stop) -> RedditSearchCandidates {
        if (search.accessMethod == "offline") throw RetrieverFailure({RetrievalCode::Unavailable, "Reddit is offline."});
        if (search.accessMethod == "devvit") return SearchDevvit(search, deadline, stop);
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
        if (api) request.headers = RedditApiHeaders();
        else
        {
            request.headers.emplace_back("Accept", "text/html");
            if (!RedditUsesBrowserReadiness(search.retriever))
                request.headers.emplace_back("User-Agent", "Scriptorium/0.1 (authorized discovery)");
        }
        if (RedditUsesBrowserReadiness(search.retriever))
        {
            if (api)
                throw RetrieverFailure({RetrievalCode::UnsupportedCapability, "Use an HTTP retriever for the Reddit Official API."});
            request.readiness = RedditSearchReadiness();
            request.interactionScope = search.interactionScope;
            request.onHumanWait = search.onHumanWait;
        }
        if (!api) request.inspectDocument = ClassifyRedditDocument;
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
