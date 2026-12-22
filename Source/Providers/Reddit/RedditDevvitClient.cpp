#include "RedditDevvitClient.h"
#include "Providers/SourceProviderRegistry.h"
#include <algorithm>
#include <regex>

namespace Scriptorium {
namespace {
std::string Lower(std::string value) { std::ranges::transform(value, value.begin(), [](unsigned char c) { return std::tolower(c); }); return value; }
[[noreturn]] void Invalid() { throw RetrieverFailure({RetrievalCode::InvalidResponse, "Invalid Devvit companion response."}); }
Json::Value Criteria(const SearchRequest& search)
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
Json::Value Call(const SearchRequest& search, std::string_view route, const Json::Value& data, AnalysisDeadline deadline, std::stop_token stop)
{
    const auto* descriptor = FindRetriever(search.retriever);
    if (!descriptor || !FindSourceProvider("reddit")->SupportsRetriever("devvit", *descriptor) || !search.retrieve || !ValidDevvitEndpoint(search.devvit.endpoint) || !ValidDevvitToken(search.devvit.token))
        throw RetrieverFailure({RetrievalCode::AuthenticationRequired, "Approved Devvit endpoint and managed token are required."});
    RetrieverRequest request;
    request.url = search.devvit.endpoint + std::string(route);
    request.method = "POST";
    request.headers = {{"Authorization", "Bearer " + search.devvit.token}, {"Content-Type", "application/json"}, {"Accept", "application/json"}};
    Json::StreamWriterBuilder writer;
    request.body = Json::writeString(writer, data);
    request.deadline = std::min(deadline, AnalysisClock::now() + std::chrono::seconds(12));
    request.cancellation = stop;
    request.maxBytes = 1024 * 1024;
    request.maxRequests = 1;
    auto response = search.retrieve(request);
    if (auto* error = std::get_if<RetrieverError>(&response))
    {
        if (error->status == 504 || error->status == 408) error->code = RetrievalCode::Timeout;
        if (error->status == 413) error->code = RetrievalCode::ResponseTooLarge;
        if (error->status == 502 || error->status == 503) error->code = RetrievalCode::Unavailable;
        throw RetrieverFailure(*error);
    }
    const auto& reply = std::get<RetrieverResponse>(response);
    if (reply.status != 200) throw RetrieverFailure({RetrievalCode::UnexpectedHttpStatus, "Devvit companion request failed.", reply.status});
    Json::Value result;
    if (!Json::Reader().parse(reply.body, result, false) || !result.isObject() || result["version"] != 1 || result.isMember("error")) Invalid();
    return result;
}
RedditPost Post(const Json::Value& value, std::string_view subreddit)
{
    if (!value.isObject()) Invalid();
    for (const auto* field : {"id", "subreddit", "title", "author", "permalink", "flair"})
        if (!value[field].isString() || value[field].asString().size() > 1024) Invalid();
    const auto id = value["id"].asString();
    const auto permalink = value["permalink"].asString();
    static const std::regex idPattern("^[a-z0-9]{1,12}$");
    if (!std::regex_match(id, idPattern) || Lower(value["subreddit"].asString()) != Lower(std::string(subreddit)) ||
        !Lower(permalink).starts_with("https://www.reddit.com/r/" + Lower(std::string(subreddit)) + "/comments/" + id + "/") ||
        value["title"].asString().empty() || value["author"].asString().empty() || value["author"].asString() == "[deleted]" ||
        !value["createdUtc"].isInt64() || value["createdUtc"].asInt64() < 0 || value["createdUtc"].asInt64() > 4102444800LL) Invalid();
    RedditPost post{id, value["subreddit"].asString(), value["title"].asString(), value["author"].asString(), value["flair"].asString(), value["createdUtc"].asInt64(), {}, permalink};
    if (value.isMember("quality"))
    {
        if (value["quality"] != "exact" && value["quality"] != "loose" && value["quality"] != "author_only") Invalid();
        post.matchQuality = value["quality"].asString();
        if (!value["relevance"].isUInt() || value["relevance"].asUInt() > 100 || !value["strategies"].isArray() || value["strategies"].size() > 6) Invalid();
        post.relevance = value["relevance"].asUInt();
        for (const auto& strategy : value["strategies"])
        {
            if (!strategy.isString() || (strategy != "exact_phrase" && strategy != "title_focused" && strategy != "loose_text" &&
                strategy != "reduced_query" && strategy != "reduced_keywords" && strategy != "author_text" &&
                strategy != "author_listing" && strategy != "subreddit_search")) Invalid();
            post.strategies.push_back(strategy.asString());
        }
    }
    return post;
}
}
bool ValidDevvitEndpoint(std::string_view value)
{
    static const std::regex pattern(R"(^https://[a-z0-9][a-z0-9-]{1,100}-external\.devvit\.net$)");
    return value.size() <= 150 && std::regex_match(value.begin(), value.end(), pattern);
}
bool ValidDevvitToken(std::string_view value)
{
    return value.starts_with("devvit_at_") && value.size() > 10 && value.size() <= 4096 && std::ranges::all_of(value, [](unsigned char c) { return std::isalnum(c) || c == '_' || c == '-'; });
}
RedditSearchCandidates SearchDevvit(const SearchRequest& search, AnalysisDeadline deadline, std::stop_token stop)
{
    const auto response = Call(search, "/external/v1/search", Criteria(search), deadline, stop);
    if (!response["posts"].isArray() || response["posts"].size() > 25 || !response["count"].isUInt() || response["count"].asUInt() != response["posts"].size() || !response["partial"].isBool()) Invalid();
    std::vector<RedditPost> posts;
    for (const auto& value : response["posts"]) posts.push_back(Post(value, search.subreddit));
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
DevvitPublication RetrieveDevvitPublication(const SearchRequest& search, std::string_view id, AnalysisDeadline deadline, std::stop_token stop)
{
    Json::Value request;
    request["id"] = "t3_" + std::string(id);
    request["search"] = Criteria(search);
    const auto response = Call(search, "/external/v1/post", request, deadline, stop);
    const auto& value = response["post"];
    auto metadata = Post(value, search.subreddit);
    if (metadata.id != id || !value["body"].isString() || value["body"].asString().empty() || value["body"].asString().size() > 128 * 1024 || !value["links"].isArray() || value["links"].size() > 50) Invalid();
    DevvitPublication result{std::move(metadata), value["body"].asString(), {}};
    for (const auto& link : value["links"])
        if (link.isString() && link.asString().size() <= 2048 && result.body.find(link.asString()) != std::string::npos) result.links.push_back(link.asString());
    return result;
}
}
