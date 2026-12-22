#include "Providers/Reddit/RedditPost.h"
#include "Retrieval/Retriever.h"

#include <libxml/HTMLparser.h>
#include <libxml/xpath.h>
#include <memory>
#include <regex>
#include <charconv>
#include <ctime>
#include <stdexcept>
#include <algorithm>
#include <cctype>

namespace Scriptorium {
namespace {

std::string Attr(xmlNode* node, const char* key)
{
    if (!node) return {};
    auto* value = xmlGetProp(node, BAD_CAST key);
    if (!value) return {};
    std::string text(reinterpret_cast<char*>(value));
    xmlFree(value);
    return text;
}

std::string Text(xmlNode* node)
{
    if (!node) return {};
    auto* value = xmlNodeGetContent(node);
    if (!value) return {};
    std::string text(reinterpret_cast<char*>(value));
    xmlFree(value);
    const auto first = text.find_first_not_of(" \t\r\n");
    if (first == std::string::npos) return {};
    return text.substr(first, text.find_last_not_of(" \t\r\n") - first + 1);
}

using XPathResult = std::unique_ptr<xmlXPathObject, decltype(&xmlXPathFreeObject)>;
XPathResult Select(xmlXPathContext* context, const char* expression)
{
    return {xmlXPathEvalExpression(BAD_CAST expression, context), xmlXPathFreeObject};
}

xmlNode* First(xmlXPathContext* context, const char* expression)
{
    const auto result = Select(context, expression);
    return result && result->nodesetval && result->nodesetval->nodeNr ? result->nodesetval->nodeTab[0] : nullptr;
}

std::string SafeTitle(xmlXPathContext* context)
{
    auto title = Text(First(context, "//title"));
    for (auto& c : title)
        if (static_cast<unsigned char>(c) < 32 || c == 127) c = ' ';
    if (title.size() > 120) title.resize(120);
    if (title.find("://") != std::string::npos || title.find('@') != std::string::npos ||
        title.find('=') != std::string::npos) return "(redacted)";
    return title.empty() ? "(missing)" : title;
}

std::optional<RetrieverError> ClassifyAccess(xmlXPathContext* context, std::size_t bytes)
{
    if (First(context, "//form[.//input[@name='solution'] and .//input[@name='js_challenge'] and .//input[@name='jsc_token']]"))
        return RetrieverError{RetrievalCode::VerificationRequired,
            "Reddit search response was verification page; challenge form detected; bytes=" + std::to_string(bytes) + "."};

    const auto title = SafeTitle(context);
    auto lower = title;
    std::ranges::transform(lower, lower.begin(), [](unsigned char c) { return std::tolower(c); });
    const auto cards = Select(context, "//shreddit-post | //article[@data-testid='post-container']");
    const auto count = cards && cards->nodesetval ? cards->nodesetval->nodeNr : 0;
    const bool verification = First(context, "//*[@id='challenge-form' or contains(@class,'g-recaptcha')]") ||
        (!count && (lower.find("robot") != std::string::npos || lower.find("verify") != std::string::npos));
    const bool denied = !count && (lower.find("blocked") != std::string::npos || lower.find("denied") != std::string::npos);
    if (!verification && !denied) return {};
    const std::string category = verification ? "verification page" : "access restriction";
    return RetrieverError{verification ? RetrievalCode::VerificationRequired : RetrievalCode::AccessDenied,
        "Reddit search response was " + category + "; title=\"" + title + "\"; result elements=" +
        std::to_string(count) + "; usable posts=0; bytes=" + std::to_string(bytes) + "."};
}

std::optional<std::int64_t> Date(std::string value)
{
    // Modern rendered listing metadata uses ISO UTC datetimes.
    std::tm time{};
    if (value.size() < 19) return std::nullopt;
    auto* end = strptime(value.c_str(), "%Y-%m-%dT%H:%M:%S", &time);
    if (!end || (*end != 'Z' && *end != '.' && *end != '+')) return std::nullopt;
    if (*end == '+'
        && std::string_view(end) != "+00:00") return std::nullopt;
    if (*end == '.' && !value.ends_with('Z')) return std::nullopt;
    return static_cast<std::int64_t>(timegm(&time));
}

} // namespace

std::vector<RedditPost> ParseRedditWeb(std::string_view html)
{
    if (html.empty() || html.size() > 1024 * 1024) throw std::runtime_error("Invalid Reddit HTML size.");
    const std::unique_ptr<xmlDoc, decltype(&xmlFreeDoc)> doc(
        htmlReadMemory(html.data(), static_cast<int>(html.size()), nullptr, "UTF-8",
            HTML_PARSE_NONET | HTML_PARSE_NOERROR | HTML_PARSE_NOWARNING | HTML_PARSE_RECOVER), xmlFreeDoc);
    if (!doc) throw std::runtime_error("Invalid Reddit HTML.");
    const std::unique_ptr<xmlXPathContext, decltype(&xmlXPathFreeContext)> context(
        xmlXPathNewContext(doc.get()), xmlXPathFreeContext);
    if (!context) throw std::runtime_error("Invalid Reddit HTML context.");
    if (auto failure = ClassifyAccess(context.get(), html.size())) throw RetrieverFailure(std::move(*failure));
    const auto cards = Select(context.get(), "//shreddit-post | //article[@data-testid='post-container']");
    std::vector<RedditPost> posts;
    static const std::regex path(R"(^/r/([A-Za-z0-9_]{3,21})/comments/([a-z0-9]{1,12})(?:/[^?#]*)?$)");
    if (cards && cards->nodesetval)
        for (int i = 0; i < cards->nodesetval->nodeNr && posts.size() < 25; ++i)
        {
            auto* card = cards->nodesetval->nodeTab[i];
            context->node = card;
            auto permalink = Attr(card, "permalink");
            if (permalink.empty()) permalink = Attr(First(context.get(), ".//a[contains(@href, '/comments/')]"), "href");
            std::smatch match;
            if (!std::regex_match(permalink, match, path)) continue;
            auto title = Attr(card, "post-title");
            if (title.empty()) title = Text(First(context.get(), ".//h2 | .//h3 | .//*[@slot='title']"));
            auto author = Attr(card, "author");
            if (author.empty()) author = Text(First(context.get(), ".//a[contains(@href,'/user/')]"));
            if (author.starts_with("u/")) author.erase(0, 2);
            if (author.starts_with("/u/")) author.erase(0, 3);
            auto timestamp = Date(Attr(card, "created-timestamp"));
            if (!timestamp) timestamp = Date(Attr(First(context.get(), ".//time"), "datetime"));
            if (title.empty() || author.empty() || !timestamp || Attr(card, "nsfw") == "true") continue;
            auto flair = Text(First(context.get(), ".//*[@slot='post-flair'] | .//*[@data-testid='post-flair']"));
            RedditPost post{match[2].str(), match[1].str(), std::move(title), std::move(author), std::move(flair), *timestamp};
            const auto anchors = Select(context.get(), ".//a[@rel='next' or @rel='prev' or @data-testid='chapter-navigation']");
            if (anchors && anchors->nodesetval)
                for (int j = 0; j < anchors->nodesetval->nodeNr && post.navigationIds.size() < 10; ++j)
                {
                    auto link = Attr(anchors->nodesetval->nodeTab[j], "href");
                    if (link.starts_with("https://www.reddit.com")) link.erase(0, std::string_view("https://www.reddit.com").size());
                    std::smatch navigation;
                    if (std::regex_match(link, navigation, path) && navigation[1].str() == post.subreddit &&
                        navigation[2].str() != post.id)
                        post.navigationIds.push_back(navigation[2].str());
                }
            posts.push_back(std::move(post));
        }
    if (posts.empty())
    {
        context->node = xmlDocGetRootElement(doc.get());
        if (First(context.get(), "//*[@data-testid='search-no-results' or @data-testid='search-empty-state']")) return posts;
        const auto title = SafeTitle(context.get());
        const auto count = cards && cards->nodesetval ? cards->nodesetval->nodeNr : 0;
        std::string category = count ? "result elements lacked usable post metadata" : "unsupported search markup";
        auto lower = title;
        std::ranges::transform(lower, lower.begin(), [](unsigned char c) { return std::tolower(c); });
        if (lower.find("log in") != std::string::npos || lower.find("login") != std::string::npos)
            category = "login page";
        auto message = "Reddit search response was " + category + "; title=\"" + title +
            "\"; result elements=" + std::to_string(count) + "; usable posts=0; bytes=" +
            std::to_string(html.size()) + ".";
        throw std::runtime_error(message);
    }
    return posts;
}

std::optional<RetrieverError> ClassifyRedditDocument(const RetrieverResponse& response)
{
    const auto& html = response.renderedHtml ? *response.renderedHtml : response.body;
    if (html.empty() || html.size() > 1024 * 1024) return {};
    const std::unique_ptr<xmlDoc, decltype(&xmlFreeDoc)> doc(
        htmlReadMemory(html.data(), static_cast<int>(html.size()), nullptr, "UTF-8",
            HTML_PARSE_NONET | HTML_PARSE_NOERROR | HTML_PARSE_NOWARNING | HTML_PARSE_RECOVER), xmlFreeDoc);
    if (!doc) return {};
    const std::unique_ptr<xmlXPathContext, decltype(&xmlXPathFreeContext)> context(
        xmlXPathNewContext(doc.get()), xmlXPathFreeContext);
    if (!context) return {};
    auto failure = ClassifyAccess(context.get(), html.size());
    if (failure) failure->status = response.status;
    return failure;
}

} // namespace Scriptorium
