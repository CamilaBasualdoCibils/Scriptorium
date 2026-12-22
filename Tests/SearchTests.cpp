#include "Discovery/Search.h"
#include "TestSupport.h"
#include "Discovery/RoyalRoad/RoyalRoadSearch.h"
#include "Server/SearchController.h"
#include "Persistence/DatabaseService.h"

#include <spdlog/spdlog.h>
#include <array>
#include <fstream>
#include <future>

namespace Scriptorium::Tests {

std::string Fixture(const std::filesystem::path& root, const char* name)
{
    std::ifstream file(root / "Tests/Fixtures/RoyalRoad" / name);
    Require(file.is_open(), "Could not open Royal Road fixture");
    return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
}

void Run(const std::filesystem::path& root)
{
    PublicationCandidate royalRoad;
    royalRoad.providerType = "royalroad";
    royalRoad.externalWorkId = "123";
    royalRoad.title = "Shared Title";
    royalRoad.sources = {{1, "Royal Road A"}};
    royalRoad.metrics.reportedPages = ReportedPages{42, "Royal Road pages"};

    auto duplicate = royalRoad;
    duplicate.sources = {{1, "Royal Road A"}, {2, "Royal Road B"}};
    auto other = royalRoad;
    other.externalWorkId = "124";
    auto otherProvider = royalRoad;
    otherProvider.providerType = "ao3";
    otherProvider.metrics.reportedPages.reset();
    otherProvider.metrics.reportedChapters = 7;

    const auto grouped = GroupSearchHits({royalRoad, other, otherProvider, duplicate}, 20);
    Require(grouped.size() == 3, "Same title merged distinct publications");
    Require(grouped[0].id == "royalroad:123" && grouped[1].id == "royalroad:124" &&
            grouped[2].id == "ao3:123", "Adapter relevance order or publication identity changed");
    Require(grouped[0].publications.front().sources.size() == 2, "Source provenance lost or duplicated");
    const auto& metrics = grouped[2].publications.front().metrics;
    Require(!metrics.reportedPages && metrics.reportedChapters == 7, "Page and chapter metrics were conflated");
    const auto limited = GroupSearchHits({royalRoad, other, otherProvider, duplicate}, 1);
    Require(limited.size() == 1 && limited[0].publications.front().sources.size() == 2,
            "Limit lost duplicate publication provenance");

    const std::array configured{
        DiscoverySource{1, {1, {"royalroad", "Royal Road", true}, std::nullopt}, "Entire catalog", true},
        DiscoverySource{2, {2, {"ao3", "AO3", true}, std::nullopt}, "Entire archive", true},
        DiscoverySource{3, {1, {"royalroad", "Royal Road", true}, std::nullopt}, "Disabled", false},
    };
    const SearchRequest request{"Lantern & 海", {}, 40, 1};
    const auto resolved = ResolveSearchSources(request, configured);
    Require(resolved.sourceStatuses.size() == 1 && resolved.sourceStatuses[0].id == 1,
            "Only an enabled search-included Royal Road instance should participate");
    for (const auto id : {2, 3, 99})
        Reject([&] { ResolveSearchSources({"Shared Title", {id}, 20}, configured); }, "Ineligible explicit source accepted");

    auto constrained = request;
    constrained.matchMode = "exact";
    constrained.publishedAfter = 100;
    const auto unsupported = ResolveSearchSources(constrained, configured);
    Require(unsupported.sourceStatuses.size() == 1 && unsupported.sourceStatuses[0].status == "ineligible",
        "Non-Devvit source silently ignored advanced filters");

    const auto html = Fixture(root, "results.html");
    const auto parsed = ParseRoyalRoadSearch(html);
    Require(parsed.hits.size() == 3 && parsed.hasNextPage, "Unexpected fixture result count or pagination");
    const auto& first = parsed.hits[0];
    Require(first.externalWorkId == "101" && first.canonicalUrl == "https://www.royalroad.com/fiction/101/the-lantern",
            "Canonical publication identity incorrect");
    Require(first.title == "The Lantern & the Sea" && first.author == "Sample Author" &&
            first.description == "At sea, a lantern shines. A second paragraph.", "Metadata text incorrect");
    Require(first.coverUrl.has_value() && !parsed.hits[1].coverUrl && !parsed.hits[2].coverUrl,
            "Genuine, missing or off-site cover was mishandled");
    Require(first.metrics.reportedPages && first.metrics.reportedPages->count == 1234 &&
            first.metrics.reportedChapters == 42 && first.metrics.wordCount == 123456 &&
            first.metrics.followerCount == 56 && first.metrics.favoriteCount == 8 && first.metrics.viewCount == 5678 &&
            first.metrics.rating == 4.25 && first.metrics.ratingScale == 5 &&
            first.metrics.updatedAt == "2026-01-01T20:30:00Z", "Reported metrics incorrect");
    Require(!parsed.hits[1].metrics.reportedPages && !parsed.hits[1].metrics.reportedChapters,
            "Absent metrics acquired values");
    Require(ParseRoyalRoadSearch(Fixture(root, "empty.html")).hits.empty(), "Empty search was misclassified");
    for (const auto name : {"malformed.html", "unexpected.html"})
        Reject([&] { ParseRoyalRoadSearch(Fixture(root, name)); }, "Unexpected HTML was accepted as a search page");

    int requests = 0;
    auto status = drogon::k200OK;
    auto adapter = MakeRoyalRoadSearch([&](const RetrieverRequest& outbound) -> RetrieverResult {
        ++requests;
        Require(outbound.method == "GET" && outbound.url.find("/fictions/search?title=Lantern%20%26%20%E6%B5%B7") != std::string::npos &&
                outbound.url.ends_with("&globalFilters=true&page=1"), "Wrong upstream request");
        return MapHttpResponse(RetrieverResponse{status, {}, html, outbound.url}, false);
    });

    const ProviderSearchOperations providers{{"royalroad", adapter}};
    auto twoInstances = resolved;
    twoInstances.sourceStatuses.push_back({4, "Royal Road Library", "available", {}, "royalroad"});
    RunSearch(request, twoInstances, providers, [&](SearchResponse response) {
        Require(response.nextPage == 2 && response.results.size() == 3, "Adapter did not return results and pagination");
        Require(response.results[0].publications[0].sources.size() == 2 &&
                response.sourceStatuses[0].status == "success", "Configured source provenance or status lost");
    });
    Require(requests == 1, "Duplicate upstream requests for the same search");
    status = drogon::k403Forbidden;
    RunSearch(request, resolved, providers, [](SearchResponse response) {
        Require(response.results.empty() && response.sourceStatuses[0].status == "failed",
                "Access restrictions appeared as an empty successful search");
    });

    ProviderSearchCompletion finishRoyalRoad;
    const ProviderSearchOperations twoProviders{
        {"royalroad", [&](const SearchRequest&, ProviderSearchCompletion complete) {
            finishRoyalRoad = std::move(complete);
        }},
        {"ao3", [](const SearchRequest&, ProviderSearchCompletion complete) {
            complete(std::nullopt, "Fixture failure");
        }},
    };
    auto mixed = resolved;
    mixed.sourceStatuses.push_back({2, "AO3 Fixture", "available", {}, "ao3"});
    bool completed = false;
    RunSearch(request, std::move(mixed), twoProviders, [&](SearchResponse response) {
        completed = true;
        Require(response.results.size() == 3 && response.sourceStatuses[0].status == "success" &&
                response.sourceStatuses[1].status == "failed", "A provider failure discarded another provider's results");
    });
    Require(!completed && static_cast<bool>(finishRoyalRoad), "Search completed before all providers responded");
    finishRoyalRoad(parsed, {});
    Require(completed, "Search did not finish after all providers responded");

    ProviderSearchOperations typedFailure{
        {"royalroad", [parsed](const SearchRequest&, ProviderSearchCompletion complete) {
            complete(parsed, {});
        }},
        {"ao3", [](const SearchRequest&, ProviderSearchCompletion complete) {
            ProviderSearchPage failure;
            failure.warning = "Verification interstitial";
            failure.errorCode = "verification_required";
            complete(std::move(failure), {});
        }},
    };
    auto typedSources = resolved;
    typedSources.sourceStatuses.push_back({2, "AO3 Fixture", "available", {}, "ao3"});
    RunSearch(request, std::move(typedSources), typedFailure, [](SearchResponse response) {
        Require(response.results.size() == 3 && response.sourceStatuses[0].status == "success" &&
            response.sourceStatuses[1].status == "failed" &&
            response.sourceStatuses[1].errorCode == "verification_required",
            "Typed source error discarded successful results or appeared as empty");
    });

    ProviderSearchCompletion finishWaiting;
    ProviderSearchOperations waitingProviders{
        {"royalroad", [parsed](const SearchRequest&, ProviderSearchCompletion complete) { complete(parsed, {}); }},
        {"ao3", [&](const SearchRequest& scoped, ProviderSearchCompletion complete) {
            Require(scoped.interactionScope && scoped.interactionScope->sourceIds == std::vector<std::string>{"2"},
                "Waiting source lost its owning instance identity");
            finishWaiting = std::move(complete);
        }},
    };
    auto waitingSources = resolved;
    waitingSources.sourceStatuses.push_back({2, "Waiting fixture", "available", {}, "ao3"});
    auto waitingSearch = request;
    waitingSearch.interactionScope = InteractionScope{HumanInteractionManager::NewId(), HumanInteractionManager::NewId(), {}};
    bool partialVisible = false;
    waitingSearch.progress = [&](const SearchResponse& progress) {
        if (!progress.results.empty())
            partialVisible = progress.results.size() == 3 && progress.sourceStatuses[0].status == "success" &&
                progress.sourceStatuses[1].status == "available";
    };
    bool waitingComplete = false;
    RunSearch(waitingSearch, std::move(waitingSources), waitingProviders, [&](SearchResponse response) {
        waitingComplete = true;
        Require(response.results.size() == 3 && response.sourceStatuses[1].errorCode == "verification_required",
            "Waiting source failure discarded earlier results");
    });
    Require(partialVisible && !waitingComplete && finishWaiting, "Independent successful results were unavailable during the wait");
    ProviderSearchPage waitingFailure;
    waitingFailure.errorCode = "verification_required";
    finishWaiting(std::move(waitingFailure), {});
    Require(waitingComplete, "Waiting source completion did not finish the search");

    TemporaryDirectory directory;
    DatabaseService database(directory.Path() / "search.db");
    database.Client().execSqlSync(
        "INSERT INTO source_instances(provider_type,name,enabled,searchable) VALUES (?,?,?,?)",
        std::string("royalroad"), std::string("Royal Road Fixture"), 1, 1);
    database.Client().execSqlSync(
        "INSERT INTO discovery_sources(provider_id,name,enabled) SELECT provider_id,name,1 FROM source_instances WHERE provider_type='royalroad'");
    const SearchController controller(database.Client(), providers);
    auto sendSearch = [&](const Json::Value& body) {
        auto http = drogon::HttpRequest::newHttpJsonRequest(body);
        http->setMethod(drogon::Post);
        auto received = std::make_shared<std::promise<drogon::HttpResponsePtr>>();
        auto future = received->get_future();
        controller.Handle(http, [received](const auto& reply) { received->set_value(reply); });
        Require(future.wait_for(std::chrono::seconds(5)) == std::future_status::ready, "Discovery API did not complete");
        return future.get();
    };
    const int before = requests;
    Json::Value invalid;
    invalid["query"] = "   ";
    Require(sendSearch(invalid)->statusCode() == drogon::k400BadRequest && requests == before,
            "Invalid query reached the upstream adapter");
    Json::Value query;
    query["query"] = request.query;
    query["sourceInstanceIds"].append("99");
    Require(sendSearch(query)->statusCode() == drogon::k400BadRequest && requests == before,
            "Unknown source ID reached the upstream adapter");
    query["sourceInstanceIds"][0] = "1";
    status = drogon::k200OK;
    const auto reply = sendSearch(query);
    const auto payload = reply->getJsonObject();
    Require(reply->statusCode() == drogon::k200OK && payload && requests == before + 1,
            "Discovery API failed to return fixture results");
    const auto& jsonResults = (*payload)["results"];
    Require(jsonResults.size() == 3 && jsonResults[0]["transientResultId"].asString() == "royalroad:101" &&
            jsonResults[0]["publications"][0]["sources"][0]["id"].asString() == "1" &&
            jsonResults[1]["publications"][0]["metrics"].empty() && (*payload)["nextPage"].asUInt() == 2,
            "Discovery JSON lost the API contract or optional metrics");
}

} // namespace Scriptorium::Tests

int main(int argc, char** argv)
{
    try
    {
        Scriptorium::Tests::Require(argc == 2, "Expected the repository path");
        Scriptorium::Tests::Run(argv[1]);
        return EXIT_SUCCESS;
    }
    catch (const std::exception& error) { spdlog::error("{}", error.what()); return EXIT_FAILURE; }
}
