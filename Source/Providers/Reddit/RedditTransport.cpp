#include "Catalog/ImportProvider.h"
#include "RedditAccess.h"
#include "RedditStory.h"
#include <algorithm>
#include <cstdlib>
#include <regex>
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

} // namespace

bool RedditAccessConfigured(std::string_view accessMethod)
{
    if (accessMethod == "public_web") return true;
    return accessMethod == "official_api" &&
        !Credentials("SCRIPTORIUM_REDDIT_ACCESS_TOKEN").empty() &&
        !Credentials("SCRIPTORIUM_REDDIT_USER_AGENT").empty();
}

std::vector<std::pair<std::string, std::string>> RedditApiHeaders()
{
    return {{"Accept", "application/json"},
        {"Authorization", "Bearer " + Credentials("SCRIPTORIUM_REDDIT_ACCESS_TOKEN")},
        {"User-Agent", Credentials("SCRIPTORIUM_REDDIT_USER_AGENT")}};
}

namespace {
const std::regex RedditPublicationUrl(R"(https://(?:www\.)?reddit\.com/r/([a-z0-9_]{3,21})/comments/([a-z0-9]{1,12})(?:/[a-z0-9_-]+)?/?(?:[?#].*)?)", std::regex::icase);
std::string LowerImport(std::string value)
{
    std::ranges::transform(value, value.begin(), [](unsigned char c) { return std::tolower(c); });
    return value;
}
}

ImportProvider MakeRedditImportProvider()
{
    return {"reddit", "Reddit", [](auto host, const auto& url) {
        if (host != "reddit.com" && host != "www.reddit.com") return UrlMatch::None;
        return std::regex_match(url, RedditPublicationUrl) ? UrlMatch::Supported : UrlMatch::PlatformOnly;
    }, [](const std::string& url, const Retrieve& retrieve, std::stop_token stop, const ImportAnalysisContext& context) {
        if (!RedditAccessConfigured("official_api"))
            throw RetrieverFailure({RetrievalCode::AuthenticationRequired, "Configure authorized Reddit API credentials."});
        std::smatch match;
        if (!std::regex_match(url, match, RedditPublicationUrl))
            throw ImportFailure("unsupported_resource", "Enter a Reddit post URL.");
        const auto subreddit = LowerImport(match[1].str());
        const auto id = LowerImport(match[2].str());
        RetrieverRequest request;
        request.url = "https://oauth.reddit.com/api/info?id=t3_" + id;
        request.headers = RedditApiHeaders();
        request.deadline = std::chrono::steady_clock::now() + std::chrono::seconds(12);
        request.cancellation = stop;
        request.maxBytes = 1024 * 1024;
        request.maxRequests = 1;
        request.maxRedirects = 0;
        auto response = retrieve(request);
        if (const auto* failure = std::get_if<RetrieverError>(&response)) throw RetrieverFailure(*failure);
        Json::Value json;
        if (!Json::Reader().parse(std::get<RetrieverResponse>(response).body, json, false) ||
            !json.isObject() || !json["data"].isObject() || !json["data"]["children"].isArray())
            throw RetrieverFailure({RetrievalCode::InvalidResponse, "Could not read Reddit publication metadata."});
        for (const auto& entry : json["data"]["children"])
        {
            if (!entry.isObject() || entry["kind"] != "t3" || !entry["data"].isObject()) continue;
            const auto& post = entry["data"];
            if (post["id"] != id || !post["subreddit"].isString() || LowerImport(post["subreddit"].asString()) != subreddit ||
                post["subreddit_type"] != "public" || post["over_18"] != false || !post["removed_by_category"].isNull() ||
                !post["title"].isString() || post["title"].asString().empty() || !post["author"].isString() ||
                post["author"].asString().empty() || post["author"] == "[deleted]") continue;
            PublicationMetadata result;
            result.providerType = "reddit";
            result.externalId = id;
            result.canonicalUrl = "https://www.reddit.com/r/" + subreddit + "/comments/" + id + "/";
            result.title = post["title"].asString();
            result.authors.push_back(post["author"].asString());
            if (context.model)
            {
                RedditStoryRequest story{id, result.canonicalUrl, subreddit, result.title, result.authors.front()};
                const auto blocks = post["selftext"].isString()
                    ? RedditNarrativeBlocks(post["selftext"].asString()) : std::vector<std::string>{};
                const auto verdict = ClassifyRedditStory(story, result.title, Json::Value(Json::arrayValue),
                    blocks, context.model, context.limits, stop);
                if (stop.stop_requested()) throw RetrieverFailure({RetrievalCode::Cancelled, "Story analysis cancelled."});
                if (verdict.classification != StoryClassification::Story)
                    throw ImportFailure("story_not_verified", "The configured model could not verify narrative fiction in this post.");
            }
            return result;
        }
        throw RetrieverFailure({RetrievalCode::NotFound, "Reddit did not return matching public post metadata."});
    }, [](const SourceSettings& settings) { return settings.accessMethod == "official_api" || settings.accessMethod == "devvit"; }};
}

} // namespace Scriptorium
