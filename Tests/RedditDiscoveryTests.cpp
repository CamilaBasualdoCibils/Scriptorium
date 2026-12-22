#include "Providers/Reddit/RedditReadiness.h"
#include "Discovery/Search.h"
#include "Inference/OllamaSearch.h"
#include "Persistence/DatabaseService.h"
#include "Persistence/Migrations/InferenceProviders.h"
#include "Persistence/Migrations/SourceInstances.h"
#include "Server/InferenceSettingsController.h"
#include "Discovery/Reddit/RedditSearch.h"
#include "RedditStoryTestSupport.h"
#include <iostream>
#include "TestSupport.h"

#include <future>
#include <drogon/drogon.h>
#include <array>
#include <cstdlib>
#include <spdlog/spdlog.h>
#include <thread>

namespace Scriptorium::Tests {

Json::Value Json(const char* text)
{
    Json::Reader reader;
    Json::Value json;
    Require(reader.parse(text, json, false), "Invalid fixture JSON");
    return json;
}

Json::Value Tool(std::string name, const Json::Value& args)
{
    Json::Value call;
    call["function"]["name"] = std::move(name);
    call["function"]["arguments"] = args;
    return call;
}

PublicationCandidate Hit(std::string provider, std::string id, std::string title)
{
    PublicationCandidate hit;
    hit.providerType = std::move(provider);
    hit.externalWorkId = std::move(id);
    hit.canonicalUrl = "https://example.test/" + hit.externalWorkId;
    hit.title = std::move(title);
    hit.author = "ExampleAuthor";
    return hit;
}

void SessionChecks()
{
    unsigned invoked = 0;
    AnalysisTask task;
    task.validateConclusion = [](const auto& json) { return json.isObject() && json["id"] == "abc"; };
    task.tools.push_back({"observed", "Return an observed candidate", Json::Value(Json::objectValue),
        [&](const auto& args) {
            if (args["id"] != "abc") throw std::invalid_argument("Unknown post");
            ++invoked;
            return args;
        }});
    const auto args = Json(R"({"id":"abc"})");
    Json::Value answer;
    answer["content"] = R"({"id":"abc"})";
    auto step = [&](const char* name, const Json::Value& argument, unsigned count) {
        Json::Value result;
        for (unsigned i = 0; i < count; ++i) result["tool_calls"].append(Tool(name, argument));
        return result;
    };
    unsigned modelCalls = 0;
    const auto multi = RunAnalysis(task, [&](const auto& messages, const auto&, const auto&, auto) {
        ++modelCalls;
        if (modelCalls == 1) return step("observed", args, 2);
        Require(messages.size() == 5 && messages[3]["role"] == "tool" && messages[4]["role"] == "tool",
                "Tool results not appended separately");
        return answer;
    }, {});
    Require(multi.conclusion && multi.steps == 2 && multi.toolCalls == 2 && invoked == 2, "Separate budgets incorrect");

    const auto test = [&](Json::Value reply, AnalysisLimits limits = {}) {
        return RunAnalysis(task, [reply](const auto&, const auto&, const auto&, auto) { return reply; }, limits);
    };
    Require(test(step("unknown", args, 1)).reason.starts_with("Unknown"), "Unknown tool accepted");
    Require(!test(step("observed", Json(R"({"id":"invented"})"), 1)).conclusion, "Fabricated ID accepted");
    Require(!test(Json(R"({"tool_calls":{"unexpected":true}})")).conclusion, "Malformed tool schema accepted");
    Require(test(step("observed", args, 3)).reason.starts_with("Repeated"), "Repeated calls accepted");
    AnalysisLimits budget;
    budget.toolCalls = 1;
    Require(test(step("observed", args, 2), budget).toolCalls == 0, "Over-budget calls executed");
    budget.steps = 1;
    Require(!test(step("observed", args, 1), budget).conclusion, "Conclusion step ran tools");
    budget.timeout = std::chrono::seconds(0);
    Require(test(answer, budget).steps == 0, "An expired analysis invoked inference");
    std::stop_source stop;
    const auto cancelled = RunAnalysis(task, [&](const auto&, const auto&, const auto&, auto) {
        stop.request_stop();
        return answer;
    }, {}, stop.get_token());
    Require(!cancelled.conclusion && cancelled.reason.starts_with("Analysis cancelled"), "Cancellation ignored");
    Require(RunAnalysis(task, [](const auto&, const auto&, const auto&, auto) -> Json::Value {
        throw std::runtime_error("Fake provider failure");
    }, {}).reason.starts_with("Inference provider"), "Provider exception escaped");
}

PublicationCandidate RedditFixture()
{
    SearchRequest request;
    request.subreddit = "HFY";
    request.flair = "Story";
    request.author = "ExampleAuthor";
    const RedditTransport fixture = [](const auto& args, auto, auto) {
        Require(args.subreddit == "HFY" && args.author == "ExampleAuthor", "Incorrect Reddit request scope");
        return ParseRedditListing(Json(R"({"data":{"children":[
            {"kind":"t3","data":{"id":"abc","subreddit":"HFY","title":"The Glass Frontier: Part 1","author":"ExampleAuthor","link_flair_text":"Story","created_utc":100,"selftext":"Forbidden prose fixture"}},
            {"kind":"t3","data":{"id":"def","subreddit":"HFY","title":"The Glass Frontier: Part 2","author":"ExampleAuthor","link_flair_text":"Story","created_utc":101}},
            {"kind":"t3","data":{"id":"zzz","subreddit":"Other","title":"Other Subreddit","author":"ExampleAuthor","link_flair_text":"Story","created_utc":101}},
            {"kind":"t3","data":{"id":"yyy","subreddit":"HFY","title":"Recommendations?","author":"ExampleAuthor","link_flair_text":"Discussion","created_utc":102}}
        ]}})"));
    };
    unsigned steps = 0;
    const AnalysisModel model = [&](const auto& messages, const auto& tools, const auto&, auto) {
        if (++steps == 1)
        {
            Require(tools.size() == 2, "Expected two bounded tools");
            const auto corpus = messages[1]["content"].asString();
            Require(corpus.find("Other Subreddit") == std::string::npos &&
                    corpus.find("Recommendations?") == std::string::npos &&
                    corpus.find("Forbidden prose fixture") == std::string::npos, "Unrelated metadata sent to inference");
            Json::Value result;
            result["tool_calls"].append(Tool("reddit_get_author_posts",
                Json(R"({"author":"ExampleAuthor","subreddit":"HFY","after":99,"before":110,"limit":2})")));
            result["tool_calls"].append(Tool("reddit_get_post", Json(R"({"id":"abc"})")));
            return result;
        }
        Require(messages[3]["role"] == "tool" && messages[4]["role"] == "tool" &&
                Json(messages[3]["content"].asCString()).size() == 2 &&
                Json(messages[4]["content"].asCString())["id"] == "abc", "Tool output was not normalized");
        Json::Value reply;
        reply["content"] = R"({"status":"complete","works":[{"title":"The Glass Frontier","author":"ExampleAuthor","representativeId":"abc","evidence":["abc","def"]}]})";
        return reply;
    };
    auto results = DiscoverReddit(request, fixture, model, {});
    Require(results.warning.empty() && results.hits.size() == 1 && steps == 2 &&
            results.hits[0].canonicalUrl == "https://www.reddit.com/r/hfy/comments/abc/", "Reddit fixture discovery failed");

    for (const auto* filter : {
        R"({"subreddit":"Other","author":"ExampleAuthor","after":99,"before":110,"limit":2})",
        R"({"subreddit":"HFY","author":"Unknown","after":99,"before":110,"limit":2})",
        R"({"subreddit":"HFY","author":"ExampleAuthor","after":99,"before":999999999,"limit":2})",
        R"({"subreddit":"HFY","author":"ExampleAuthor","after":99,"before":110,"limit":100})"})
    {
        const auto invalid = DiscoverReddit(request, fixture, [&](const auto&, const auto&, const auto&, auto) {
            Json::Value reply;
            reply["tool_calls"].append(Tool("reddit_get_author_posts", Json(filter)));
            return reply;
        }, {});
        Require(invalid.hits.empty() && !invalid.warning.empty(), "Out-of-scope tool succeeded");
    }
    const auto fabricated = DiscoverReddit(request, fixture, [](const auto&, const auto&, const auto&, auto) {
        Json::Value reply;
        reply["content"] = R"({"status":"complete","works":[{"title":"The Glass Frontier","author":"ExampleAuthor","representativeId":"abc","evidence":["abc","zzz"]}]})";
        return reply;
    }, {});
    Require(fabricated.hits.empty() && !fabricated.warning.empty(), "Conclusion cited unseen source");
    return results.hits[0];
}

void GroupingChecks(PublicationCandidate reddit)
{
    auto rr = Hit("royalroad", "b", "The Glass Frontier");
    const SearchSourceStatus rrStatus{1, "Royal Road", "available", {}, "royalroad"};
    const SearchSourceStatus redditStatus{2, "HFY", "available", {}, "reddit", "HFY"};
    SearchResponse selected;
    selected.sourceStatuses = {rrStatus, redditStatus};
    auto check = [&](bool reverse, bool rrFails) {
        ProviderSearchCompletion finishReddit;
        ProviderSearchCompletion finishRr;
        ProviderSearchOperations operations{
            {"royalroad", [&](const auto&, auto complete) { finishRr = std::move(complete); }},
            {"reddit", [&](const auto&, auto complete) { finishReddit = std::move(complete); }},
        };
        SearchResponse response;
        RunSearch({}, selected, operations, [&](auto result) { response = std::move(result); });
        auto royalRoadReply = [&] {
            if (rrFails) finishRr(std::nullopt, "fixture failure");
            else finishRr(ProviderSearchPage{{rr, rr}}, {});
        };
        auto redditReply = [&] { finishReddit(ProviderSearchPage{{reddit, reddit}}, {}); };
        if (reverse) { redditReply(); royalRoadReply(); }
        else { royalRoadReply(); redditReply(); }
        Require(response.results.size() == 1, "Expected one literary work group");
        const auto& group = response.results[0];
        if (rrFails)
        {
            Require(group.publications.size() == 1 && group.publications[0].providerType == "reddit",
                    "Royal Road failure hid Reddit result");
        }
        else
        {
            Require(group.provisional && group.publications.size() == 2 &&
                    group.publications[0].externalWorkId == "b" && group.publications[1].externalWorkId == "abc" &&
                    group.publications[0].canonicalUrl != group.publications[1].canonicalUrl &&
                    group.publications[0].sources.size() == 1 && group.publications[1].sources.size() == 1,
                    "Distinct publications were lost, duplicated or reordered");
        }
    };
    check(false, false);
    check(true, false);
    check(true, true);
    const auto competing = Hit("royalroad", "c", "The Glass Frontier");
    Require(GroupSearchHits({reddit, rr, competing}, 40).size() == 3, "Competing same-platform identities were grouped");
    rr.author.reset();
    Require(GroupSearchHits({rr, reddit}, 40).size() == 2, "Title-only grouping occurred");
    rr.author = reddit.author;
    rr.incompatibleIdentity = true;
    Require(GroupSearchHits({rr, reddit}, 40).size() == 2, "Incompatible publications were grouped");
}

void SettingsChecks()
{
    TemporaryDirectory temporary;
    const auto path = temporary.Path() / "inference.db";
    {
        auto legacy = drogon::orm::DbClient::newSqlite3Client("filename=" + path.string(), 1);
        legacy->execSqlSync("CREATE TABLE schema_migrations (version INTEGER PRIMARY KEY, applied_at TEXT DEFAULT CURRENT_TIMESTAMP)");
        legacy->execSqlSync("INSERT INTO schema_migrations (version) VALUES (1),(2),(3)");
        legacy->execSqlSync(SourceInstancesMigration.statements.front());
        legacy->execSqlSync("INSERT INTO source_instances (provider_type,name,enabled,searchable,subreddit,flair) VALUES ('reddit','Existing API',1,1,'HFY','')");

        for (const auto& statement : InferenceProvidersMigration.statements) legacy->execSqlSync(statement);
        legacy->execSqlSync("UPDATE inference_settings SET providers=?",
            std::string(R"([{"id":"1","name":"Local","type":"ollama","endpoint":"http://127.0.0.1:11434","enabled":true,"maxConcurrentRequests":1,"timeoutSeconds":120}])"));
        legacy->closeAll();
    }
    const auto send = [](InferenceSettingsController& controller, drogon::HttpMethod method, const Json::Value& data) {
        auto request = drogon::HttpRequest::newHttpJsonRequest(data);
        request->setMethod(method);
        auto promise = std::make_shared<std::promise<drogon::HttpResponsePtr>>();
        auto reply = promise->get_future();
        controller.Handle(request, [promise](const auto& response) { promise->set_value(response); });
        Require(reply.wait_for(std::chrono::seconds(5)) == std::future_status::ready, "Inference API timed out");
        return reply.get();
    };

    {
        DatabaseService database(path);
        const auto prior = database.Client().execSqlSync("SELECT p.retriever,p.access_method FROM source_instances p JOIN discovery_sources d USING(provider_id) WHERE p.provider_type='reddit' AND d.name='Existing API'");
        Require(prior.size() == 1 && prior[0][0].as<std::string>() == "curl" &&
                prior[0][1].as<std::string>() == "official_api", "Existing API source did not migrate");
        InferenceSettingsController controller(database.Client());
        auto state = *send(controller, drogon::Get, {})->getJsonObject();
        Require(state["providers"][0]["tasks"].isArray() && state["providers"][0]["tasks"].empty(),
                "Migration granted searching automatically");
        std::string reason;
        Require(!ResolveSearchModel(state["providers"], reason) && !reason.empty(), "Missing permission was ignored");
        state["providers"][0]["tasks"].append("parsing");
        Require(send(controller, drogon::Put, state)->statusCode() == drogon::k400BadRequest, "Unknown task accepted");
        state["providers"][0]["tasks"][0] = "searching";
        state["providers"][0]["searchModel"] = "qwen3:4b-instruct";
        Require(!ResolveStoryAnalysisModel(state["providers"], "1"), "Searching incorrectly granted story analysis");
        state["providers"][0]["tasks"].append("story_analysis");
        state["providers"][0]["storyModel"] = "qwen3:4b-instruct";
        Require(ResolveStoryAnalysisModel(state["providers"], "1").has_value(), "Story analysis grant was ignored");
        Require(send(controller, drogon::Put, state)->statusCode() == drogon::k200OK, "Could not store inference permissions");
    }
    {
        DatabaseService database(path);
        InferenceSettingsController controller(database.Client());
        auto state = *send(controller, drogon::Get, {})->getJsonObject();
        std::string reason;
        Require(ResolveSearchModel(state["providers"], reason).has_value(), "Searching permission did not survive restart");
        state["providers"][0]["type"] = "openai-compatible";
        Require(!ResolveSearchModel(state["providers"], reason), "Unsupported provider selected");
        state["providers"][0]["type"] = "ollama";
        state["providers"][0]["enabled"] = false;
        Require(!ResolveSearchModel(state["providers"], reason), "Disabled provider selected");
        state["providers"][0]["tasks"] = Json::Value(Json::arrayValue);
        Require(send(controller, drogon::Put, state)->statusCode() == drogon::k200OK, "Could not clear Searching permission");
    }
    {
        DatabaseService database(path);
        InferenceSettingsController controller(database.Client());
        const auto state = send(controller, drogon::Get, {})->getJsonObject();
        Require((*state)["providers"][0]["tasks"].empty(), "Cleared permission reappeared after restart");
    }

    unsetenv("SCRIPTORIUM_REDDIT_ACCESS_TOKEN");
    unsetenv("SCRIPTORIUM_REDDIT_USER_AGENT");
    Require(RedditAccessConfigured("public_web"), "Public Web requires an unexpected environment setting");
    const std::array sources{DiscoverySource{1, {1, {"reddit", "Reddit", true, "curl", "official_api"}, std::nullopt}, "HFY", true, "HFY"}};
    const auto resolved = ResolveSearchSources({}, sources);
    Require(resolved.sourceStatuses.size() == 1 && resolved.sourceStatuses[0].status == "blocked",
            "Official API without credentials did not report a dependency");
    RunSearch({}, resolved, {}, [](auto response) {
        Require(response.results.empty() && !response.sourceStatuses[0].message.empty(), "Missing dependency status");
    });
}

// Explicitly opt-in: run the actual HTTP model adapter against local Ollama
// using only synthetic post metadata. The default CTest suite never calls it.
void OllamaSmoke()
{
    auto* loop = drogon::app().getLoop();
    std::exception_ptr failure;
    std::jthread worker([&] {
        try
        {
            SearchModel settings{"http://127.0.0.1:11434", "qwen3:4b-instruct", 120};
            Require(IsOllamaSearchModelReady(settings, {}), "Local model does not advertise tools");
            AnalysisTask task;
            task.objective = "Call lookup exactly once with id abc, then return the observed id as JSON.";
            task.input["id"] = "abc";
            unsigned calls = 0;
            task.tools.push_back({"lookup", "Retrieve synthetic metadata.",
                Json(R"({"type":"object","properties":{"id":{"type":"string"}},"required":["id"],"additionalProperties":false})"),
                [&](const Json::Value& args) {
                    Require(args.size() == 1 && args["id"] == "abc", "Unexpected model tool argument");
                    ++calls;
                    return Json(R"({"id":"abc","title":"Synthetic fixture"})");
                }});
            task.conclusionSchema = Json(R"({"type":"object","properties":{"id":{"type":"string"}},"required":["id"],"additionalProperties":false})");
            task.validateConclusion = [](const auto& conclusion) {
                return conclusion.isObject() && conclusion.size() == 1 && conclusion["id"] == "abc";
            };
            AnalysisLimits limits;
            limits.steps = 2;
            auto result = RunAnalysis(task, MakeOllamaAnalysisModel(settings, {}), limits);
            Require(result.conclusion.has_value() && calls == 1 && result.steps == 2,
                    ("Local Ollama tool round trip failed: " + result.reason).c_str());
            spdlog::info("Local Ollama native adapter tool round trip passed");
        }
        catch (...) { failure = std::current_exception(); }
        loop->queueInLoop([loop] { loop->quit(); });
    });
    loop->loop();
    worker.join();
    if (failure) std::rethrow_exception(failure);
}

// Explicit opt-in, using the caller's saved Public Web source and inference settings.
void LiveStory(std::string retriever, std::string subreddit, std::string query, bool devvit = false)
{
    Json::Value providers;
    Require(Json::Reader().parse(std::cin, providers, false), "Expected configured inference providers on stdin");
    DevvitConnection connection;
    if (devvit)
    {
        Require(providers.isObject() && providers["providers"].isArray() && providers["endpoint"].isString() && providers["token"].isString(),
            "Expected approved Devvit endpoint, token and inference providers on stdin");
        connection = {providers["endpoint"].asString(), providers["token"].asString()};
        auto configuredProviders = providers["providers"];
        providers = std::move(configuredProviders);
    }
    std::string reason;
    const auto profile = ResolveSearchModel(providers, reason);
    Require(profile.has_value(), reason.c_str());
    Require(RetrieverAvailable(retriever), "Saved Reddit retriever is unavailable");
    auto* loop = drogon::app().getLoop();
    std::exception_ptr failure;
    std::jthread worker([&] {
        try
        {
            Require(IsOllamaSearchModelReady(*profile, {}), "Configured local Ollama model is unavailable or lacks tools");
            SearchRequest request;
            request.retriever = retriever;
            request.subreddit = subreddit;
            request.query = query;
            request.accessMethod = devvit ? "devvit" : "public_web";
            request.devvit = connection;
            request.retrieve = MakeRetriever(retriever);
            AnalysisLimits limits;
            limits.timeout = std::chrono::seconds(std::min(120u, profile->timeoutSeconds));
            const auto model = MakeOllamaAnalysisModel(*profile, {});
            const auto started = AnalysisClock::now();
            const auto page = DiscoverReddit(request, MakeRedditTransport(), model, limits);
            Require(!page.hits.empty(), page.warning.empty() ?
                "Reddit returned no observed publication candidates" : page.warning.c_str());
            const auto& candidate = page.hits.front();
            limits.timeout -= std::chrono::ceil<std::chrono::seconds>(AnalysisClock::now() - started);
            const auto result = VerifyDiscoveredRedditStory(request, candidate, model, limits);
            if (const auto* error = std::get_if<RetrieverError>(&result)) throw RetrieverFailure(*error);
            const auto& story = std::get<StoryVerification>(result);
            spdlog::info("{} | source=Reddit | title={} | author={} | publication={} | url={} | narrativeBytes={} | certain={}",
                story.diagnostic, candidate.title, candidate.author.value_or(""), candidate.externalWorkId, candidate.canonicalUrl, story.narrativeBytes, story.modelCertain);
            Require(story.classification == StoryClassification::Story, "Live narrative verification was inconclusive");
        }
        catch (...) { failure = std::current_exception(); }
        loop->queueInLoop([loop] { loop->quit(); });
    });
    loop->loop();
    worker.join();
    if (failure) std::rethrow_exception(failure);
}

} // namespace Scriptorium::Tests

int main(int argc, char** argv)
{
    using namespace Scriptorium;
    using namespace Scriptorium::Tests;
    try
    {
        if (argc == 4 && std::string_view(argv[1]) == "devvit-story-live")
        {
            LiveStory("curl", argv[2], argv[3], true);
            return EXIT_SUCCESS;
        }
        if (argc == 5 && std::string_view(argv[1]) == "reddit-story-live")
        {
            LiveStory(argv[2], argv[3], argv[4]);
            return EXIT_SUCCESS;
        }
        if (argc == 2 && std::string_view(argv[1]) == "ollama-smoke")
        {
            OllamaSmoke();
            return EXIT_SUCCESS;
        }
        if (argc == 2 && std::string_view(argv[1]) == "known-collision")
        {
            const auto results = GroupSearchHits({
                Hit("reddit", "c", "The Last Horizon!"), Hit("royalroad", "d", "The Last Horizon")}, 40);
            Require(results.size() == 2 && results[0].publications.size() == 1 && results[1].publications.size() == 1,
                    "Known provisional collision: unrelated works C and D should be distinct");
            return EXIT_SUCCESS;
        }
        SessionChecks();
        GroupingChecks(RedditFixture());
        SettingsChecks();
        return EXIT_SUCCESS;
    }
    catch (const RetrieverFailure& failure)
    {
        const auto& error = failure.Error();
        spdlog::error("{} (HTTP {}): {}", RetrievalCodeName(error.code),
            error.status ? std::to_string(*error.status) : "unavailable", error.message);
        return EXIT_FAILURE;
    }
    catch (const std::exception& error) { spdlog::error("{}", error.what()); return EXIT_FAILURE; }
}
