#include "RoyalRoadSearch.h"

#include <libxml/HTMLparser.h>

#include <algorithm>
#include <charconv>
#include <cctype>
#include <memory>
#include <regex>
#include <stdexcept>

namespace Scriptorium {
namespace {

std::string Attribute(xmlNode* node, const char* name)
{
    if (!node) return {};
    auto* raw = xmlGetProp(node, BAD_CAST name);
    if (!raw) return {};
    std::string value(reinterpret_cast<const char*>(raw));
    xmlFree(raw);
    return value;
}

bool Tag(xmlNode* node, const char* name)
{
    return node->type == XML_ELEMENT_NODE && xmlStrEqual(node->name, BAD_CAST name);
}

bool HasClass(xmlNode* node, std::string_view name)
{
    const auto classes = Attribute(node, "class");
    std::string_view text = classes;
    while (!text.empty())
    {
        const auto start = text.find_first_not_of(" \r\n\t\f");
        if (start == std::string_view::npos) return false;
        text.remove_prefix(start);
        const auto end = text.find_first_of(" \r\n\t\f");
        if (text.substr(0, end) == name) return true;
        if (end == std::string_view::npos) return false;
        text.remove_prefix(end);
    }
    return false;
}

template <typename Visit>
void Walk(xmlNode* nodes, const Visit& visit)
{
    for (auto* node = nodes; node; node = node->next)
    {
        if (node->type != XML_ELEMENT_NODE) continue;
        if (visit(node)) Walk(node->children, visit);
    }
}

template <typename Match>
xmlNode* Find(xmlNode* nodes, const Match& match)
{
    xmlNode* found = nullptr;
    Walk(nodes, [&](xmlNode* node) {
        if (!found && match(node)) found = node;
        return found == nullptr;
    });
    return found;
}

xmlNode* FindClass(xmlNode* nodes, const char* name)
{
    return Find(nodes, [name](xmlNode* node) { return HasClass(node, name); });
}

void CollectText(xmlNode* nodes, std::string& output)
{
    for (auto* node = nodes; node && output.size() < 8192; node = node->next)
    {
        if (Tag(node, "script") || Tag(node, "style") || Tag(node, "template")) continue;
        const bool boundary = Tag(node, "p") || Tag(node, "br") || Tag(node, "div");
        if (boundary) output += ' ';
        if (node->type == XML_TEXT_NODE && node->content)
        {
            const std::string_view value(reinterpret_cast<const char*>(node->content));
            output.append(value.substr(0, 8192 - std::min<std::size_t>(8192, output.size())));
        }
        CollectText(node->children, output);
        if (boundary) output += ' ';
    }
}

std::string Text(xmlNode* node)
{
    if (!node) return {};
    std::string raw;
    CollectText(node->children, raw);
    std::string text;
    bool space = false;
    for (const auto c : raw)
    {
        if (static_cast<unsigned char>(c) <= 32)
        {
            space = !text.empty();
            continue;
        }
        if (space) text += ' ';
        space = false;
        text += c;
    }
    return text;
}

std::optional<std::string> OptionalText(xmlNode* node)
{
    auto text = Text(node);
    if (text.empty()) return std::nullopt;
    return text;
}

std::optional<std::string> Cover(std::string url)
{
    if (url.starts_with("//")) url = "https:" + url;
    else if (url.starts_with('/')) url = std::string(RoyalRoadOrigin) + url;
    static const std::regex allowed(
        R"(^https://(?:www\.royalroad\.com|(?:www\.)?royalroadcdn\.com|cdn\.royalroad\.com)/[^\s\\#]+$)",
        std::regex::icase);
    if (url.size() > 2048 || !std::regex_match(url, allowed)) return std::nullopt;
    auto lower = url;
    std::ranges::transform(lower, lower.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (lower.find("nocover") != std::string::npos || lower.find("no-cover") != std::string::npos) return std::nullopt;
    return url;
}

void RecordCount(PublicationMetrics& metrics, std::string number, std::string unit)
{
    number.erase(std::remove(number.begin(), number.end(), ','), number.end());
    unsigned count{};
    const auto end = number.data() + number.size();
    const auto parsed = std::from_chars(number.data(), end, count);
    if (parsed.ec != std::errc{} || parsed.ptr != end) return;
    std::ranges::transform(unit, unit.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (unit.starts_with("page")) metrics.reportedPages = ReportedPages{count, "Royal Road pages"};
    else if (unit.starts_with("chapter")) metrics.reportedChapters = count;
    else if (unit.starts_with("word")) metrics.wordCount = count;
    else if (unit.starts_with("follower")) metrics.followerCount = count;
    else if (unit.starts_with("favorite")) metrics.favoriteCount = count;
    else if (unit.starts_with("view")) metrics.viewCount = count;
}

void ReadMetrics(xmlNode* row, PublicationMetrics& metrics)
{
    auto* stats = FindClass(row->children, "stats");
    if (!stats) return;
    static const std::regex countPattern(
        R"(^([0-9][0-9,]*) (pages?|chapters?|words?|followers?|favorites?|views?)$)", std::regex::icase);
    static const std::regex labelPattern(
        R"(^(pages?|chapters?|words?|followers?|favorites?|views?): ?([0-9][0-9,]*)$)", std::regex::icase);
    static const std::regex ratingPattern(
        R"(^(?:Rating: )?([0-9]+(?:\.[0-9]+)?) (?:out of|/) ([0-9]+(?:\.[0-9]+)?)(?: stars?)?$)",
        std::regex::icase);
    static const std::regex datePattern(R"(^[0-9]{4}-[0-9]{2}-[0-9]{2}(?:[T ][0-9:.+Z-]+)?$)");
    Walk(stats->children, [&](xmlNode* node) {
        if (Tag(node, "time"))
        {
            const auto date = Attribute(node, "datetime");
            if (std::regex_match(date, datePattern)) metrics.updatedAt = date;
        }
        // List pages sometimes show a number next to a labeled icon.
        if (Tag(node, "i") && node->parent != stats)
        {
            const auto count = Text(node->parent);
            if (HasClass(node, "fa-eye")) RecordCount(metrics, count, "views");
            else if (HasClass(node, "fa-users")) RecordCount(metrics, count, "followers");
        }

        for (const auto& label : {Attribute(node, "aria-label"), Attribute(node, "title"), Text(node)})
        {
            std::smatch parts;
            if (std::regex_match(label, parts, countPattern))
            {
                RecordCount(metrics, parts[1].str(), parts[2].str());
            }
            else if (std::regex_match(label, parts, labelPattern))
            {
                RecordCount(metrics, parts[2].str(), parts[1].str());
            }
            else if (std::regex_match(label, parts, ratingPattern))
            {
                const auto scoreText = parts[1].str();
                const auto scaleText = parts[2].str();
                double score{}, scale{};
                if (std::from_chars(scoreText.data(), scoreText.data() + scoreText.size(), score).ec == std::errc{} &&
                    std::from_chars(scaleText.data(), scaleText.data() + scaleText.size(), scale).ec == std::errc{} &&
                    scale > 0 && score <= scale)
                {
                    metrics.rating = score;
                    metrics.ratingScale = scale;
                }
            }
        }
        return true;
    });
}

std::optional<PublicationCandidate> ReadFiction(xmlNode* row)
{
    auto* heading = FindClass(row->children, "fiction-title");
    if (!heading) return std::nullopt;
    auto* link = Tag(heading, "a") ? heading : Find(heading->children, [](xmlNode* node) { return Tag(node, "a"); });
    auto href = Attribute(link, "href");
    if (href.starts_with(RoyalRoadOrigin)) href.erase(0, std::string_view(RoyalRoadOrigin).size());
    static const std::regex pathPattern(R"(^/fiction/([1-9][0-9]{0,17})(?:/[a-zA-Z0-9_-]+)?/?(?:[?#].*)?$)");
    std::smatch parts;
    auto title = Text(link);
    if (href.size() > 1024 || !std::regex_match(href, parts, pathPattern) || title.empty()) return std::nullopt;

    PublicationCandidate hit;
    hit.providerType = "royalroad";
    hit.externalWorkId = parts[1].str();
    hit.canonicalUrl = std::string(RoyalRoadOrigin) + href.substr(0, href.find_first_of("?#"));
    hit.title = std::move(title);
    auto* author = FindClass(row->children, "fiction-author");
    if (!author) author = Find(row->children, [](xmlNode* node) {
        return Tag(node, "a") && Attribute(node, "href").starts_with("/profile/");
    });
    hit.author = OptionalText(author);
    auto* description = FindClass(row->children, "fiction-description");
    if (!description) description = FindClass(row->children, "description");
    hit.description = OptionalText(description);
    auto* figure = Find(row->children, [](xmlNode* node) { return Tag(node, "figure"); });
    auto* image = figure ? Find(figure->children, [](xmlNode* node) { return Tag(node, "img"); }) : nullptr;
    auto src = Attribute(image, "data-src");
    if (src.empty()) src = Attribute(image, "src");
    hit.coverUrl = Cover(std::move(src));
    ReadMetrics(row, hit.metrics);
    return hit;
}

} // namespace

ProviderSearchPage ParseRoyalRoadSearch(std::string_view html)
{
    if (html.empty() || html.size() > 2 * 1024 * 1024) throw std::runtime_error("Unexpected HTML response size");
    const auto flags = HTML_PARSE_RECOVER | HTML_PARSE_NONET | HTML_PARSE_NOERROR | HTML_PARSE_NOWARNING;
    const std::unique_ptr<xmlDoc, decltype(&xmlFreeDoc)> document(
        htmlReadMemory(html.data(), static_cast<int>(html.size()), nullptr, "UTF-8", flags), xmlFreeDoc);
    if (!document) throw std::runtime_error("Invalid search HTML");
    auto* root = xmlDocGetRootElement(document.get());
    auto* list = FindClass(root, "fiction-list");
    ProviderSearchPage page;
    if (list)
    {
        Walk(list->children, [&](xmlNode* node) {
            if (!HasClass(node, "fiction-list-item")) return true;
            if (page.hits.size() < 100)
                if (auto hit = ReadFiction(node)) page.hits.push_back(std::move(*hit));
            return false;
        });
    }
    if (page.hits.empty())
    {
        const auto noResults = [](xmlNode* node) {
            if (!HasClass(node, "no-results") && !HasClass(node, "alert")) return false;
            auto text = Text(node);
            std::ranges::transform(text, text.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            return text.starts_with("no fictions found") || text.starts_with("no fictions were found") ||
                   text.starts_with("no results found");
        };
        if (Find(root, noResults)) return page;
        throw std::runtime_error("Expected recognizable search results or an explicit no-results marker");
    }
    auto* pagination = FindClass(root, "pagination");
    page.hasNextPage = pagination && Find(pagination->children, [](xmlNode* node) {
        return Tag(node, "a") && !Attribute(node, "href").empty() &&
            (Attribute(node, "rel") == "next" || Attribute(node, "aria-label") == "Next" || Text(node) == "Next" ||
             HasClass(node->parent, "PagedList-skipToNext"));
    });
    return page;
}

} // namespace Scriptorium
