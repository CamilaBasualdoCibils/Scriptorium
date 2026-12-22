#include "Catalog/ImportProvider.h"
#include "Ao3SourceProvider.h"

#include <libxml/HTMLparser.h>
#include <libxml/xpath.h>
#include <spdlog/spdlog.h>

#include <algorithm>
#include <charconv>
#include <condition_variable>
#include <mutex>
#include <memory>
#include <regex>
#include <sstream>
#include <thread>

namespace Scriptorium {
namespace {

using namespace std::chrono_literals;
using Clock = std::chrono::steady_clock;
constexpr std::string_view Origin = "https://archiveofourown.org";


[[noreturn]] void Fail(RetrievalCode code, const char* message)
{
    throw RetrieverFailure({code, message});
}

std::string RateLimitMessage(std::chrono::seconds remaining)
{
    const auto hours = std::chrono::duration_cast<std::chrono::hours>(remaining);
    remaining -= hours;
    const auto minutes = std::chrono::duration_cast<std::chrono::minutes>(remaining);
    remaining -= minutes;
    return "AO3 has rate limited requests. Try again in " + std::to_string(hours.count()) + "H " +
        std::to_string(minutes.count()) + "M " + std::to_string(remaining.count()) + "S.";
}

std::string Trim(std::string text)
{
    const auto start = text.find_first_not_of(" \r\t\n");
    if (start == std::string::npos) return {};
    return text.substr(start, text.find_last_not_of(" \r\t\n") - start + 1);
}

struct FreeText { void operator()(xmlChar* value) const { xmlFree(value); } };
using XmlText = std::unique_ptr<xmlChar, FreeText>;

std::string Class(std::string_view name)
{
    return "[contains(concat(' ', normalize-space(@class), ' '), ' " + std::string(name) + " ')]";
}

class Document {
public:
    explicit Document(const std::string& html) :
        document_(htmlReadMemory(html.data(), static_cast<int>(html.size()), nullptr, "UTF-8",
                     HTML_PARSE_NONET | HTML_PARSE_NOERROR | HTML_PARSE_NOWARNING), xmlFreeDoc),
        xpath_(document_ ? xmlXPathNewContext(document_.get()) : nullptr, xmlXPathFreeContext)
    {
        if (!xpath_) Fail(RetrievalCode::InvalidResponse, "AO3 did not return readable metadata.");
    }

    std::vector<xmlNodePtr> Nodes(const std::string& selector, xmlNodePtr context = nullptr) const
    {
        xpath_->node = context ? context : xmlDocGetRootElement(document_.get());
        const std::unique_ptr<xmlXPathObject, decltype(&xmlXPathFreeObject)> result(
            xmlXPathEvalExpression(reinterpret_cast<const xmlChar*>(selector.c_str()), xpath_.get()), xmlXPathFreeObject);
        std::vector<xmlNodePtr> nodes;
        if (result && result->nodesetval)
            for (int i = 0; i < result->nodesetval->nodeNr && i < 256; ++i)
                nodes.push_back(result->nodesetval->nodeTab[i]);
        return nodes;
    }

    std::string Text(const std::string& selector, xmlNodePtr context = nullptr) const
    {
        const auto nodes = Nodes(selector, context);
        return nodes.empty() ? std::string{} : Content(nodes.front());
    }

    std::vector<std::string> Texts(const std::string& selector, xmlNodePtr context) const
    {
        std::vector<std::string> texts;
        for (auto* node : Nodes(selector, context))
            if (auto text = Content(node); !text.empty()) texts.push_back(std::move(text));
        return texts;
    }

    std::string Summary(xmlNodePtr context) const
    {
        const auto blocks = Nodes("./div" + Class("summary") + "/blockquote", context);
        if (blocks.empty()) return {};
        std::string text;
        AppendSummary(blocks.front()->children, text);
        return Trim(std::move(text));
    }

    static std::string Content(xmlNodePtr node)
    {
        const XmlText text(xmlNodeGetContent(node));
        if (!text) return {};
        auto result = Trim(reinterpret_cast<const char*>(text.get()));
        if (result.size() > 24000) Fail(RetrievalCode::InvalidResponse, "AO3 metadata exceeds its size limit.");
        return result;
    }

private:
    static void AppendSummary(xmlNodePtr node, std::string& text)
    {
        for (; node; node = node->next)
        {
            if (node->type == XML_TEXT_NODE && node->content)
                text += reinterpret_cast<const char*>(node->content);
            if (text.size() > 24000) Fail(RetrievalCode::InvalidResponse, "AO3 summary exceeds its size limit.");
            if (node->type != XML_ELEMENT_NODE) continue;
            const std::string_view tag(reinterpret_cast<const char*>(node->name));
            if (tag == "script" || tag == "style" || tag == "iframe") continue;
            AppendSummary(node->children, text);
            if (tag == "p" || tag == "div" || tag == "br" || tag == "li") text += '\n';
            if (text.size() > 24000) Fail(RetrievalCode::InvalidResponse, "AO3 summary exceeds its size limit.");
        }
    }

    std::unique_ptr<xmlDoc, decltype(&xmlFreeDoc)> document_;
    std::unique_ptr<xmlXPathContext, decltype(&xmlXPathFreeContext)> xpath_;
};

std::optional<std::string> Known(std::string value)
{
    if (value.empty()) return std::nullopt;
    return value;
}

std::optional<unsigned> Number(std::string text)
{
    if (text.empty()) return std::nullopt;
    static const std::regex formatted(R"([0-9]+|[0-9]{1,3}(,[0-9]{3})+)");
    if (text.size() > 16 || !std::regex_match(text, formatted)) return std::nullopt;
    std::erase(text, ',');
    unsigned value{};
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
    if (error != std::errc{} || end != text.data() + text.size()) return std::nullopt;
    return value;
}

std::optional<std::string> Date(std::string text)
{
    static const std::regex iso(R"([0-9]{4}-[0-9]{2}-[0-9]{2})");
    if (!std::regex_match(text, iso)) return std::nullopt;
    const auto date = std::chrono::year(std::stoi(text.substr(0, 4))) /
        std::stoi(text.substr(5, 2)) / std::stoi(text.substr(8, 2));
    return date.ok() ? Known(std::move(text)) : std::nullopt;
}

std::string Lower(std::string value)
{
    for (auto& c : value) if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
    return value;
}

RetrieverResponse Fetch(const Retrieve& retrieve, const std::string& url, std::size_t bytes,
                        Clock::time_point deadline, std::stop_token cancellation, const char* accept,
                        std::string_view stage, unsigned budget,
                        std::function<bool(std::string_view)> navigation = {})
{
    RetrieverRequest request;
    request.url = url;
    request.maxBytes = bytes;
    request.maxRequests = budget;
    request.maxRedirects = navigation ? 3 : 0;
    request.allowRedirect = std::move(navigation);
    request.documentOnly = true;
    request.deadline = deadline;
    request.cancellation = cancellation;
    request.headers = {{"Accept", accept}, {"User-Agent", std::string(MetadataCrawlerUserAgent)}};
    const auto started = Clock::now();
    spdlog::info("AO3 {} retrieval started (HTTP request cap {})", stage, budget);
    auto result = retrieve(request);
    const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - started).count();
    if (const auto* failure = std::get_if<RetrieverError>(&result))
    {
        const auto level = failure->code == RetrievalCode::Cancelled ? spdlog::level::debug : spdlog::level::warn;
        if (failure->status)
            spdlog::log(level, "AO3 {} retrieval ended after {} ms with upstream HTTP {} ({}, {} accounted requests)",
                        stage, elapsed, *failure->status, RetrievalCodeName(failure->code), failure->requestsUsed);
        else
            spdlog::log(level, "AO3 {} retrieval ended after {} ms without an upstream status ({}, {} accounted requests)",
                        stage, elapsed, RetrievalCodeName(failure->code), failure->requestsUsed);
        if (failure->retryAfter && failure->code != RetrievalCode::RateLimited)
            spdlog::debug("AO3 {} upstream Retry-After is {} seconds", stage, failure->retryAfter->count());
        auto error = *failure;
        switch (error.code)
        {
            case RetrievalCode::DnsFailure:
                error.message = "AO3 could not be resolved. Check the server's network connection."; break;
            case RetrievalCode::Timeout:
                error.message = "The AO3 retrieval deadline expired."; break;
            case RetrievalCode::AuthenticationRequired:
            case RetrievalCode::AccessDenied:
                error.message = "AO3 denied public access. Open the work on AO3 to check its access requirements."; break;
            case RetrievalCode::RedirectDenied:
                error.message = "AO3 redirected outside approved work navigation. Open the work on AO3 to check its access requirements."; break;
            case RetrievalCode::RateLimited:
                error.message = error.status ? "AO3 is rate limiting metadata access. Wait before analyzing again." :
                    "AO3's request interval has not elapsed. Wait before analyzing again."; break;
            default: break;
        }
        throw RetrieverFailure(std::move(error));
    }
    auto response = std::get<RetrieverResponse>(std::move(result));
    if (response.status != 200 || (response.effectiveUrl != url &&
        (!request.allowRedirect || !request.allowRedirect(response.effectiveUrl))))
    {
        spdlog::warn("AO3 {} retrieval received an unexpected response (HTTP {})", stage, response.status);
        Fail(RetrievalCode::AccessDenied, "AO3 returned an unexpected URL or response.");
    }
    spdlog::info("AO3 {} retrieval completed with HTTP {} in {} ms", stage, response.status, elapsed);
    spdlog::trace("AO3 {} transfer used {} HTTP requests and received {} bytes",
                  stage, response.requestsUsed, response.body.size());
    return response;
}

} // namespace

std::optional<Ao3WorkReference> DetectAo3Work(const std::string& url)
{
    if (url.size() > 2048 || std::ranges::any_of(url, [](unsigned char c) { return c <= 32 || c == 127 || c == '\\'; }))
        return std::nullopt;
    static const std::regex pattern(R"(https://archiveofourown\.org/works/([0-9]{1,18})(/chapters/[0-9]{1,18})?/?([?#].*)?)",
                                    std::regex::icase);
    std::smatch match;
    if (!std::regex_match(url, match, pattern)) return std::nullopt;
    auto id = match[1].str();
    const auto first = id.find_first_not_of('0');
    if (first == std::string::npos) return std::nullopt;
    id.erase(0, first);
    const auto canonical = std::string(Origin) + "/works/" + id;
    auto retrieval = canonical;
    if (match[2].matched)
    {
        auto chapter = match[2].str().substr(std::string_view("/chapters/").size());
        const auto firstChapter = chapter.find_first_not_of('0');
        if (firstChapter == std::string::npos) return std::nullopt;
        chapter.erase(0, firstChapter);
        retrieval += "/chapters/" + chapter;
    }
    // Query and fragment variants are accepted as identity references, but
    // never send access-gate flags or other browser navigation parameters.
    return Ao3WorkReference{id, canonical, retrieval};
}

PublicationMetadata ParseAo3Metadata(const Ao3WorkReference& work, const RetrieverResponse& page)
{
    const auto effective = DetectAo3Work(page.effectiveUrl);
    if (!effective || effective->externalId != work.externalId)
        Fail(RetrievalCode::InvalidResponse, "AO3 returned a different work URL.");
    const Document doc(page.body);
    const std::string workRoot = "//*[@id='main']/div" + Class("work");
    const auto meta = doc.Nodes(workRoot + "/div" + Class("wrapper") + "/dl" + Class("work") + Class("meta"));
    const auto header = doc.Nodes(workRoot + "/div[@id='work-skin']/div[@id='workskin']/div" +
        Class("preface") + Class("group") + "[h2" + Class("title") + Class("heading") + "]");
    if (!doc.Nodes("//*[@id='challenge-form' or @id='challenge-running']").empty())
        Fail(RetrievalCode::VerificationRequired, "AO3 requires browser verification for this page.");
    if (meta.size() != 1 || header.size() != 1)
    {
        if (!doc.Nodes("//*[@id='main']//a[contains(@href,'view_adult=true')] | "
                       "//*[@id='main']//form[contains(@action,'/users/login')]").empty())
            Fail(RetrievalCode::AccessDenied, "AO3 requires sign-in or age confirmation for this work.");
        Fail(RetrievalCode::InvalidResponse, "AO3 did not return a public work metadata page.");
    }
    if (!doc.Nodes("./h2" + Class("title") + "//img[contains(@src,'lockblue') or contains(@src,'lockred')]", header.front()).empty())
        Fail(RetrievalCode::AccessDenied, "AO3 marks this work as restricted.");

    const auto forbidsIndexing = [](std::string directives) {
        directives = Lower(std::move(directives));
        std::replace(directives.begin(), directives.end(), ',', ' ');
        std::istringstream tokens(directives);
        for (std::string token; tokens >> token;)
            if (token == "noindex" || token == "none") return true;
        return false;
    };
    for (const auto& [name, value] : page.headers)
        if (Lower(name) == "x-robots-tag" && forbidsIndexing(value))
            Fail(RetrievalCode::AccessDenied, "AO3 disallows indexing this work.");
    for (const auto& directives : doc.Texts("//head/meta[@name='robots' or @name='Scriptorium' or @name='scriptorium']/@content", nullptr))
        if (forbidsIndexing(directives))
            Fail(RetrievalCode::AccessDenied, "AO3 disallows indexing this work.");

    const auto identities = doc.Texts("//head/link[@rel='canonical']/@href | //head/meta[@property='og:url']/@content", nullptr);
    for (auto identity : identities)
    {
        if (identity.starts_with('/')) identity = std::string(Origin) + identity;
        const auto canonical = DetectAo3Work(identity);
        if (!canonical || canonical->externalId != work.externalId)
            Fail(RetrievalCode::InvalidResponse, "AO3 did not verify the requested work identity.");
    }
    const auto downloads = "/downloads/" + work.externalId + "/";
    const bool matchingDownload = !doc.Nodes(workRoot + "/ul" + Class("navigation") + "/li" + Class("download") +
        "//a[starts-with(@href,'" + downloads + "') or starts-with(@href,'" + std::string(Origin) + downloads +
        "') or starts-with(@href,'https://download.archiveofourown.org" + downloads + "')]").empty();
    const auto bookmarks = workRoot + "/div/dl" + Class("meta") + "/dd" + Class("stats") +
        "//dd" + Class("bookmarks") + "/a[@href='/works/" + work.externalId + "/bookmarks']";
    if (identities.empty() && !matchingDownload && doc.Nodes(bookmarks).empty())
        Fail(RetrievalCode::InvalidResponse, "AO3 did not verify the requested work identity.");

    PublicationMetadata metadata{"ao3", work.externalId, work.canonicalUrl};
    metadata.title = doc.Text("./h2" + Class("title"), header.front());
    metadata.authors = doc.Texts("./h3" + Class("byline") + "//a[@rel='author']", header.front());
    if (metadata.authors.empty())
    {
        const auto byline = doc.Text("./h3" + Class("byline"), header.front());
        if (byline == "Anonymous" || byline == "Unrevealed") metadata.authors.push_back(byline);
    }
    if (metadata.title.empty() || metadata.authors.empty())
        Fail(RetrievalCode::InvalidResponse, "AO3 did not return a title and author attribution.");
    metadata.description = Known(doc.Summary(header.front()));
    const auto field = [&](std::string_view name) { return "./dd" + Class(name); };
    const auto stats = [&](std::string_view name) {
        return doc.Text(field("stats") + "/dl/dd" + Class(name), meta.front());
    };
    metadata.fandoms = doc.Texts(field("fandom") + "//a" + Class("tag"), meta.front());
    metadata.tags = doc.Texts(field("freeform") + "//a" + Class("tag"), meta.front());
    metadata.characters = doc.Texts(field("character") + "//a" + Class("tag"), meta.front());
    metadata.categories = doc.Texts(field("category") + "//a" + Class("tag"), meta.front());
    metadata.characterPairings = doc.Texts(field("relationship") + "//a" + Class("tag"), meta.front());
    metadata.warnings = doc.Texts(field("warning") + "//a" + Class("tag"), meta.front());
    metadata.rating = Known(doc.Text(field("rating") + "//a" + Class("tag"), meta.front()));
    metadata.language = Known(doc.Text(field("language"), meta.front()));
    metadata.publishedAt = Date(stats("published"));
    metadata.updatedAt = Date(stats("status"));
    metadata.wordCount = Number(stats("words"));
    const auto chapters = stats("chapters");
    const auto divide = chapters.find('/');
    metadata.chapters = Number(chapters.substr(0, divide));
    if (divide != std::string::npos)
    {
        const auto total = Trim(chapters.substr(divide + 1));
        metadata.chapterTotal = Number(total);
        if (metadata.chapters && metadata.chapterTotal && *metadata.chapters == *metadata.chapterTotal)
            metadata.status = "completed";
        else if (metadata.chapters && (total == "?" || (metadata.chapterTotal && *metadata.chapterTotal > *metadata.chapters)))
            metadata.status = "ongoing";
    }
    static const std::regex seriesUrl(R"(/series/[1-9][0-9]{0,17})");
    for (auto* entry : doc.Nodes(field("series") + "//span" + Class("position"), meta.front()))
    {
        auto url = doc.Text(".//a/@href", entry);
        if (url.starts_with(Origin)) url.erase(0, Origin.size());
        const auto name = doc.Text(".//a", entry);
        const auto line = Document::Content(entry);
        std::optional<unsigned> position;
        if (line.starts_with("Part "))
            position = Number(line.substr(5, line.find(' ', 5) - 5));
        if (!name.empty() && std::regex_match(url, seriesUrl))
            metadata.series.push_back({name, std::string(Origin) + url, position});
    }
    return metadata;
}

Ao3SourceProvider::Ao3SourceProvider(Retrieve policyFixture)
    : fixtureRobots_(policyFixture ? std::make_unique<RobotsPolicyService>(std::move(policyFixture)) : nullptr),
      robots_(fixtureRobots_ ? fixtureRobots_.get() : &RobotsPolicyService::Shared())
{
}

PublicationMetadata Ao3SourceProvider::Analyze(const Ao3WorkReference& work, const Retrieve& retrieve,
                                              std::stop_token cancellation, const RetrievalOptions& options)
{
    const auto started = Clock::now();
    if (started < retryAt_)
    {
        const auto remaining = std::chrono::ceil<std::chrono::seconds>(retryAt_ - started);
        spdlog::warn("AO3 analysis deferred by upstream rate-limit cooldown (retry after {} seconds)", remaining.count());
        throw RetrieverFailure({RetrievalCode::RateLimited, RateLimitMessage(remaining), {}, remaining});
    }
    const auto deadline = started + std::chrono::milliseconds(std::min(MaximumRetrievalTimeoutMs, options.timeoutMs.value_or(15000)));
    unsigned remaining = 5;
    bool redirectedToLogin = false;
    bool redirectedToConsent = false;
    try
    {
        const auto lookup = robots_->Get(std::string(Origin), deadline, cancellation,
            std::chrono::milliseconds(options.requestIntervalMs.value_or(2000)));
        remaining -= std::min(remaining, lookup.requestsUsed);
        if (!lookup.policy->Allows(MetadataCrawlerToken, std::string_view(work.retrievalUrl).substr(Origin.size())))
            Fail(RetrievalCode::AccessDenied, "AO3 robots policy disallows indexing this work.");
        if (lookup.requestsUsed)
        {
            const auto next = Clock::now() + std::chrono::milliseconds(options.requestIntervalMs.value_or(2000));
            std::mutex mutex;
            std::unique_lock lock(mutex);
            std::condition_variable_any timer;
            timer.wait_until(lock, cancellation, std::min(next, deadline), [] { return false; });
            if (cancellation.stop_requested()) Fail(RetrievalCode::Cancelled, "AO3 analysis cancelled.");
            if (Clock::now() >= deadline) Fail(RetrievalCode::Timeout, "The AO3 retrieval deadline expired.");
        }
        const auto navigation = [&](std::string_view destination) {
            // Query-bearing redirects can signal consent or authentication.
            // Only queryless same-work navigation is approved.
            const auto reference = DetectAo3Work(std::string(destination));
            const bool sameWork = reference && reference->externalId == work.externalId;
            const auto path = destination.starts_with(Origin) && destination.size() > Origin.size() &&
                destination[Origin.size()] == '/' ? destination.substr(Origin.size()) : std::string_view{};
            redirectedToLogin = path == "/users/login" || path.starts_with("/users/login?");
            redirectedToConsent = sameWork && destination.find("view_adult=") != std::string_view::npos;
            const bool allowed = sameWork && destination.find_first_of("?#") == std::string_view::npos &&
                lookup.policy->Allows(MetadataCrawlerToken, destination.substr(Origin.size()));
            const auto classification = redirectedToLogin ? "login" : redirectedToConsent ? "consent" :
                sameWork ? "same work" : path.empty() ? "unapproved origin" : "unapproved path";
            // Only recognized, public paths can be rendered in diagnostics.
            auto publicPath = std::string_view("[redacted]");
            if (sameWork)
            {
                const auto approvedPath = destination.substr(Origin.size());
                publicPath = approvedPath.substr(0, approvedPath.find_first_of("?#"));
            }
            else if (redirectedToLogin) publicPath = "/users/login";
            spdlog::debug("AO3 redirect classification ({}, target origin {}, path {}, query present {}, allowed {})",
                          classification, sameWork || !path.empty() ? Origin : "[unapproved]", publicPath,
                          destination.find('?') != std::string_view::npos, allowed);
            return allowed;
        };
        auto response = Fetch(retrieve, work.retrievalUrl, 4 * 1024 * 1024,
                              deadline, cancellation, "text/html", "work page",
                              std::min({remaining, 4u, options.maxHTTPRequests.value_or(4)}), navigation);
        spdlog::debug("AO3 validating work identity and parsing metadata");
        return ParseAo3Metadata(work, response);
    }
    catch (const RetrieverFailure& failure)
    {
        const auto& error = failure.Error();
        if (error.code == RetrievalCode::RedirectDenied && (redirectedToLogin || redirectedToConsent))
        {
            auto classified = error;
            classified.code = redirectedToLogin ? RetrievalCode::AuthenticationRequired : RetrievalCode::AccessDenied;
            classified.message = redirectedToLogin ? "AO3 redirected to sign-in. Public import is unavailable for this work." :
                "AO3 redirected to an age or consent gate. Public import is unavailable for this work.";
            throw RetrieverFailure(std::move(classified));
        }
        if (error.code == RetrievalCode::RateLimited && (error.status == 429 || error.retryAfter))
        {
            const auto cooldown = error.retryAfter.value_or(60s);
            if (error.status == 429)
            {
                if (error.retryAfter)
                    spdlog::warn("AO3 upstream HTTP 429 Retry-After: {} seconds", error.retryAfter->count());
                else
                    spdlog::warn("AO3 upstream HTTP 429 has no valid Retry-After; using {} seconds", cooldown.count());
            }
            retryAt_ = Clock::now() + cooldown;
            spdlog::info("AO3 starting a {}-second upstream rate-limit cooldown", cooldown.count());
            auto limited = error;
            limited.retryAfter = cooldown;
            limited.message = RateLimitMessage(cooldown);
            throw RetrieverFailure(std::move(limited));
        }
        throw;
    }
}

ImportProvider MakeAo3ImportProvider(Retrieve fixture)
{
    auto provider = std::make_shared<Ao3SourceProvider>(std::move(fixture));
    return {"ao3", "Archive of Our Own", [](auto host, const auto& url) {
        if (host != "archiveofourown.org") return UrlMatch::None;
        return DetectAo3Work(url) ? UrlMatch::Supported : UrlMatch::PlatformOnly;
    }, [provider](const auto& url, const auto& retrieve, auto stop, const ImportAnalysisContext& context) {
        return provider->Analyze(*DetectAo3Work(url), retrieve, stop, context.settings.retrieval);
    }};
}

} // namespace Scriptorium
