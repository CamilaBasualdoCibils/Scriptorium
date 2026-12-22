#include "RedditDevvitClient.h"
#include "Providers/SourceProviderRegistry.h"
#include <algorithm>
#include <regex>

namespace Scriptorium {
namespace {
std::string Lower(std::string value) { std::ranges::transform(value, value.begin(), [](unsigned char c) { return std::tolower(c); }); return value; }
[[noreturn]] void Invalid() { throw RetrieverFailure({RetrievalCode::InvalidResponse, "Invalid Devvit companion response."}); }
}
Json::Value CallRedditDevvit(const DevvitConnection& connection, std::string_view retriever, const Retrieve& retrieve,
                           std::string_view route, const Json::Value& data, AnalysisDeadline deadline, std::stop_token stop)
{
    const auto* descriptor = FindRetriever(retriever);
    if (!descriptor || !FindSourceProvider("reddit")->SupportsRetriever("devvit", *descriptor) || !retrieve || !ValidDevvitEndpoint(connection.endpoint) || !ValidDevvitToken(connection.token))
        throw RetrieverFailure({RetrievalCode::AuthenticationRequired, "Approved Devvit endpoint and managed token are required."});
    RetrieverRequest request;
    request.url = connection.endpoint + std::string(route);
    request.method = "POST";
    request.headers = {{"Authorization", "Bearer " + connection.token}, {"Content-Type", "application/json"}, {"Accept", "application/json"}};
    Json::StreamWriterBuilder writer;
    request.body = Json::writeString(writer, data);
    request.deadline = std::min(deadline, AnalysisClock::now() + std::chrono::seconds(12));
    request.cancellation = stop;
    request.maxBytes = 1024 * 1024;
    request.maxRequests = 1;
    auto response = retrieve(request);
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
RedditPost ReadDevvitPost(const Json::Value& value, std::string_view subreddit)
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
bool ValidDevvitEndpoint(std::string_view value)
{
    static const std::regex pattern(R"(^https://[a-z0-9][a-z0-9-]{1,100}-external\.devvit\.net$)");
    return value.size() <= 150 && std::regex_match(value.begin(), value.end(), pattern);
}
bool ValidDevvitToken(std::string_view value)
{
    return value.starts_with("devvit_at_") && value.size() > 10 && value.size() <= 4096 && std::ranges::all_of(value, [](unsigned char c) { return std::isalnum(c) || c == '_' || c == '-'; });
}
DevvitPublication RetrieveDevvitPublication(const DevvitConnection& connection, std::string_view retriever,
    const Retrieve& retrieve, const Json::Value& observation, std::string_view subreddit,
    std::string_view id, AnalysisDeadline deadline, std::stop_token stop)
{
    Json::Value request;
    request["id"] = "t3_" + std::string(id);
    request["search"] = observation;
    const auto response = CallRedditDevvit(connection, retriever, retrieve, "/external/v1/post", request, deadline, stop);
    const auto& value = response["post"];
    auto metadata = ReadDevvitPost(value, subreddit);
    if (metadata.id != id || !value["body"].isString() || value["body"].asString().empty() || value["body"].asString().size() > 128 * 1024 || !value["links"].isArray() || value["links"].size() > 50) Invalid();
    DevvitPublication result{std::move(metadata), value["body"].asString(), {}};
    for (const auto& link : value["links"])
        if (link.isString() && link.asString().size() <= 2048 && result.body.find(link.asString()) != std::string::npos) result.links.push_back(link.asString());
    return result;
}
}
