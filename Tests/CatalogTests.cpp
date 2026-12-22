#include "Catalog/ImportService.h"
#include "Interactions/HumanInteractionManager.h"
#include "Persistence/DatabaseService.h"
#include "Server/CatalogController.h"
#include "TestSupport.h"

#include <spdlog/spdlog.h>
#include <trantor/utils/Logger.h>

#include <atomic>
#include <chrono>
#include <fstream>
#include <future>
#include <type_traits>
#include <thread>

namespace Scriptorium::Tests {
namespace {

using namespace std::chrono_literals;
constexpr auto Work = "https://archiveofourown.org/works/64099456";
constexpr auto Chapter = "https://archiveofourown.org/works/64099456/chapters/164463898";
constexpr auto DifferentWork = "https://archiveofourown.org/works/64099457";
constexpr auto Owner = "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa";
constexpr auto OtherOwner = "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb";

void Sources(drogon::orm::DbClient& db)
{
    db.execSqlSync("INSERT INTO source_instances(provider_type,name,enabled,searchable) VALUES ('ao3','Fixture AO3',1,0)");
    db.execSqlSync("INSERT INTO source_instances(provider_type,name,enabled,searchable) VALUES ('ao3','Second instance',1,0)");
}

Retrieve Fixture(const std::filesystem::path& root, std::atomic_int& calls)
{
    std::ifstream stream(root / "Tests/Fixtures/Ao3/work.html");
    const std::string work{std::istreambuf_iterator<char>(stream), {}};
    Require(!work.empty(), "Fixture missing");
    return [work, &calls](const RetrieverRequest& request) -> RetrieverResult {
        ++calls;
        Require(request.maxRequests <= 4 && request.maxBytes <= 4 * 1024 * 1024, "Requests must be bounded");
        if (request.cancellation.stop_requested()) return RetrieverError{RetrievalCode::Cancelled, "Cancelled fixture"};
        const auto& url = request.url;
        if (url == "https://archiveofourown.org/robots.txt")
            return RetrieverResponse{200, {}, "User-agent: *\nDisallow: /works/9001$\nDisallow: /works/64099456/chapters/999$\n", url};
        if (url.ends_with("/9002")) return RetrieverError{RetrievalCode::Timeout, "Fixture timed out"};
        if (url.ends_with("/9003")) return RetrieverResponse{200, {}, "<p>Malformed work</p>", url};
        if (url.ends_with("/9004")) return RetrieverResponse{200, {}, "<div id='main'><a href='?view_adult=true'>Continue</a></div>", url};
        if (url.ends_with("/9005")) return RetrieverResponse{200, {}, "<form id='challenge-form'></form>", url};
        if (url.ends_with("/9006")) return RetrieverError{RetrievalCode::AuthenticationRequired, "Fixture is restricted", 401};
        if (url.ends_with("/9007")) return RetrieverResponse{200, {}, work, Work};
        if (url.ends_with("/9008")) return MapHttpResponse({429, {{"retry-after", "3665"}}, {}, url}, false);
        if (url.ends_with("/9009")) return MapHttpResponse({429, {}, {}, url}, false);
        if (url.ends_with("/9010")) return MapHttpResponse({429, {{"retry-after", "1"}}, {}, url}, false);
        Require(url == Work || url == Chapter || url == DifferentWork, "Unexpected upstream URL");
        const std::string redirected = std::string(Work) + "/chapters/164463898";
        if (url == Work)
        {
            Require(request.allowRedirect && request.allowRedirect(redirected), "Same-work fixture navigation rejected");
            if (request.maxRequests < 2)
            {
                RetrieverError exhausted{RetrievalCode::RequestBudgetExceeded, "Fixture request budget exhausted", 302};
                exhausted.requestsUsed = 1;
                return exhausted;
            }
        }
        auto body = work;
        const auto id = url == Chapter ? std::string("64099456") : url.substr(url.find_last_of('/') + 1);
        for (std::size_t position = 0; (position = body.find("WORK_ID", position)) != std::string::npos;)
            body.replace(position, 7, id);
        RetrieverResponse response{200, {}, std::move(body), url == Work ? redirected : url};
        response.requestsUsed = url == Work ? 2 : 1;
        return response;
    };
}

template<class Id>
void Identity()
{
    const auto original = Id::Create();
    const auto text = original.String();
    Require(text.size() == 36 && text[14] == '7' && Id::Parse(text) == original, "UUIDv7 round trip failed");
    Require(!Id::Parse("00000000-0000-0000-0000-000000000000") && !Id::Parse("invalid") &&
            !Id::Parse(text + "0") && Id::Create() != original, "UUID validation or generation failed");
}

Json::Value Analyze(ImportService& service, const std::string& url)
{
    const auto operation = HumanInteractionManager::NewId();
    Require(service.Start(Owner, operation), "Analysis could not start");
    return service.Analyze(Owner, operation, url);
}

void Counts(drogon::orm::DbClient& db, int stories, int library)
{
    Require(db.execSqlSync("SELECT count(*) FROM stories")[0][0].as<int>() == stories, "Unexpected story count");
    Require(db.execSqlSync("SELECT count(*) FROM publications")[0][0].as<int>() == stories, "Unexpected publication count");
    Require(db.execSqlSync("SELECT count(*) FROM library_stories")[0][0].as<int>() == library, "Unexpected library count");
}

RetrieverError AnalyzeFailure(ImportService& service, std::string id, RetrievalCode code)
{
    try { Analyze(service, "https://archiveofourown.org/works/" + id); }
    catch (const RetrieverFailure& error)
    {
        Require(error.Error().code == code, "Wrong typed retrieval failure");
        return error.Error();
    }
    throw std::runtime_error("Analysis unexpectedly succeeded");
}

void Run(const std::filesystem::path& root)
{
    static_assert(!std::is_convertible_v<StoryID, PublicationID> && !std::is_convertible_v<PublicationID, StoryID>);
    Identity<StoryID>();
    Identity<PublicationID>();
    TemporaryDirectory temporary;
    const auto path = temporary.Path() / "catalog.db";
    std::string storyId, publicationId;
    std::atomic_int calls{};
    {
        DatabaseService database(path);
        auto& db = database.Client();
        CatalogRepository catalog(db);
        Sources(db);
        auto now = ImportService::Clock::now();
        ImportService imports(db, Fixture(root, calls), [&] { return now; });
        for (const auto* url : {"https://other.example/works/1", "https://archiveofourown.org@127.0.0.1/works/1",
                                "http://archiveofourown.org/works/1", "https://archiveofourown.org/works/1/../../foo"})
            Require(!DetectAo3Work(url), "Unsupported URL accepted");

        db.execSqlSync(R"sql(UPDATE source_instances SET retrieval_options = '{"maxHTTPRequests":1}')sql");
        AnalyzeFailure(imports, "64099456", RetrievalCode::RequestBudgetExceeded);
        Counts(db, 0, 0);
        const auto beforeChapter = calls.load();
        const auto direct = Analyze(imports, Chapter);
        Require(calls == beforeChapter + 1 && direct["metadata"]["canonicalUrl"].asString() == Work,
                "Valid chapter should be retrieved directly with one HTTP request");
        Require(imports.Discard(Owner, direct["previewId"].asString()), "Could not discard direct preview");
        Counts(db, 0, 0);
        db.execSqlSync(R"sql(UPDATE source_instances SET retrieval_options =
            '{"maxAttempts":2,"maxRedirects":1,"maxHTTPRequests":7,"timeoutMs":300000,"requestIntervalMs":5000,"maxResponseMiB":3}',
            retriever_configuration = '{"curl":{"connectTimeoutMs":300000},"curl-impersonate":{"connectTimeoutMs":900}}')sql");
        unsigned effectiveCalls = 0;
        const auto fixture = Fixture(root, calls);
        ImportService configuredImports(db, [&](const RetrieverRequest& request) -> RetrieverResult {
            if (request.url == Chapter)
            {
                ++effectiveCalls;
                Require(request.maxAttempts == 2 && request.maxRedirects == 1 && request.maxRequests == 4 &&
                    request.requestInterval.count() == 5000 && request.connectTimeout.count() == 300000 &&
                    request.maxBytes == 3 * 1024 * 1024 &&
                    request.deadline > ImportService::Clock::now() + std::chrono::seconds(290) &&
                    request.deadline <= ImportService::Clock::now() + std::chrono::minutes(5),
                    "Persisted source settings did not reach the effective AO3 request");
            }
            return fixture(request);
        });
        const auto configuredPreview = Analyze(configuredImports, Chapter);
        Require(effectiveCalls == 1 && configuredImports.Discard(Owner, configuredPreview["previewId"].asString()),
                "Configured import did not issue the direct chapter request");
        db.execSqlSync("UPDATE source_instances SET retrieval_options = '{}', retriever_configuration = '{}'");
        const auto reference = DetectAo3Work(std::string(Chapter) + "?view_adult=true#anchor");
        Require(reference && reference->canonicalUrl == Work && reference->retrievalUrl == Chapter,
                "Chapter retrieval and stable work identity were conflated");
        auto preview = Analyze(imports, Chapter);
        const auto metadata = preview["metadata"];
        Require(!preview.isMember("storyId") && !preview.isMember("publicationId"), "Preview contains catalog IDs");
        Require(metadata["title"].asString() == "Orbit of Paper" && metadata["authors"][0].asString() == "Élodie Díaz" &&
            metadata["canonicalUrl"].asString() == Work && metadata["externalId"].asString() == "64099456" &&
            metadata["status"].asString() == "ongoing" && metadata["chapters"].asUInt() == 3 &&
            metadata["chapterTotal"].asUInt() == 5 && metadata["wordCount"].asUInt() == 12345 &&
            metadata["description"].asString() == "A map folds into a satellite.\nJune traces its orbit." &&
            metadata["series"][0]["position"].asUInt() == 3 && metadata["series"][0]["name"].asString() == "Paper Moons" &&
            metadata["fandoms"][0].asString() == "Original Work" && metadata["characterPairings"][0].asString() == "June & Cat" &&
            metadata["warnings"][0].asString() == "No Archive Warnings Apply" && metadata["rating"].asString() == "General Audiences" &&
            metadata["language"].asString() == "English" && metadata["publishedAt"].asString() == "2025-01-01" &&
            metadata["updatedAt"].asString() == "2025-02-13", "Expected metadata did not come from the fixture");
        Counts(db, 0, 0);
        const auto no = preview["previewId"].asString();
        Require(!imports.Confirm(OtherOwner, no) && !imports.Confirm(Owner, no + "0"), "Owner or preview tampering accepted");
        Require(imports.Discard(Owner, no) && !imports.Confirm(Owner, no), "Discarded preview remained usable");
        preview = Analyze(imports, Work);
        now += 6min;
        Require(!imports.Confirm(Owner, preview["previewId"].asString()), "Expired preview accepted");
        const auto operation = HumanInteractionManager::NewId();
        Require(imports.Start(Owner, operation), "Could not start cancellable analysis");
        imports.Cancel(Owner, operation);
        Reject<RetrieverFailure>([&] { imports.Analyze(Owner, operation, Work); }, "Cancelled analysis completed");
        const auto beforeRobots = calls.load();
        Reject<RetrieverFailure>([&] { Analyze(imports, std::string(Work) + "/chapters/999"); }, "Denied chapter was accepted");
        Require(beforeRobots == calls, "Robots-denied chapter URL was fetched");
        AnalyzeFailure(imports, "9001", RetrievalCode::AccessDenied);
        Require(beforeRobots == calls, "Robots-denied work was fetched");
        AnalyzeFailure(imports, "9002", RetrievalCode::Timeout);
        AnalyzeFailure(imports, "9003", RetrievalCode::InvalidResponse);
        AnalyzeFailure(imports, "9004", RetrievalCode::AccessDenied);
        AnalyzeFailure(imports, "9005", RetrievalCode::VerificationRequired);
        AnalyzeFailure(imports, "9006", RetrievalCode::AuthenticationRequired);
        AnalyzeFailure(imports, "9007", RetrievalCode::AccessDenied);
        Counts(db, 0, 0);

        const auto a = Analyze(imports, Chapter)["previewId"].asString();
        const auto b = Analyze(imports, std::string(Work) + "?view_adult=true")["previewId"].asString();
        db.execSqlSync("UPDATE source_instances SET enabled = 0");
        Reject<RetrieverFailure>([&] { imports.Confirm(Owner, a); }, "Disabled source still eligible for confirmation");
        AnalyzeFailure(imports, "64099456", RetrievalCode::Unavailable);
        db.execSqlSync("UPDATE source_instances SET enabled = 1");
        db.execSqlSync("CREATE TRIGGER fail_library BEFORE INSERT ON library_stories BEGIN SELECT RAISE(ABORT, 'fixture'); END");
        Reject([&] { imports.Confirm(Owner, a); }, "Persistence failure reported success");
        Counts(db, 0, 0);
        db.execSqlSync("DROP TRIGGER fail_library");
        const auto indexedCalls = calls.load();
        auto first = std::async(std::launch::async, [&] { return imports.Confirm(Owner, a).value(); });
        auto parallel = std::async(std::launch::async, [&] { return imports.Confirm(Owner, b).value(); });
        auto duplicate = std::async(std::launch::async, [&] { return imports.Confirm(Owner, a).value(); });
        const auto saved = first.get();
        storyId = saved["storyId"].asString();
        publicationId = saved["publicationId"].asString();
        Require(StoryID::Parse(storyId).has_value() && PublicationID::Parse(publicationId).has_value() &&
                storyId != publicationId, "Missing independent committed IDs");
        for (const auto& result : {parallel.get(), duplicate.get()})
            Require(result["storyId"].asString() == storyId && result["publicationId"].asString() == publicationId,
                    "Concurrent confirmation duplicated identity");
        Counts(db, 1, 1);
        Require(catalog.List({.text = "ORBIT"})["stories"].size() == 1, "Title search missed");
        Require(catalog.List({.text = "élODIE DÍAZ"})["stories"].size() == 1, "Author search missed");
        Require(catalog.List({.text = "unrelated"})["stories"].empty(), "Unexpected search result");
        Require(calls == indexedCalls, "Confirmation or local search performed external retrieval");

        db.execSqlSync("DELETE FROM library_stories");
        Require(!catalog.List({.text = "orbit"})["stories"][0]["inLibrary"].asBool(), "Membership still present");
        Require(!catalog.AddToLibrary(*StoryID::Parse(storyId))->operator[]("alreadyInLibrary").asBool(), "New membership reported as duplicate");
        Require(imports.Confirm(Owner, a)->operator[]("alreadyInLibrary").asBool(), "Repeat import missed existing membership");
        const auto distinct = Analyze(imports, DifferentWork)["previewId"].asString();
        Require(imports.Confirm(Owner, distinct)->operator[]("storyId").asString() != storyId, "Equal titles were merged");
        Counts(db, 2, 2);
        const auto links = catalog.Relationships(*StoryID::Parse(storyId)).value()["links"];
        Require(links.size() == 1 && links[0]["storyId"].asString() != storyId &&
                links[0]["seriesName"].asString() == "Paper Moons", "Verified series connection missing");
        Reject([&] { db.execSqlSync("UPDATE publications SET story_id = 'missing'"); }, "Missing story accepted");
        Reject([&] {
            db.execSqlSync("INSERT INTO publications SELECT 'duplicate',story_id,provider_type,external_id,canonical_url,metadata,retrieved_at "
                           "FROM publications WHERE id=?", publicationId);
        }, "Duplicate provider identity accepted");
        Require(db.execSqlSync("SELECT count(*) FROM publications WHERE metadata LIKE '%never be persisted%'")[0][0].as<int>() == 0,
                "Incidental story body persisted");
        const auto limited = AnalyzeFailure(imports, "9008", RetrievalCode::RateLimited);
        Require(limited.retryAfter == 3665s && limited.status == 429 &&
                limited.message == "AO3 has rate limited requests. Try again in 1H 1M 5S.",
                "AO3 did not honor or format the upstream Retry-After");
        const auto limitedCalls = calls.load();
        const auto blocked = AnalyzeFailure(imports, "64099456", RetrievalCode::RateLimited);
        Require(calls == limitedCalls && blocked.retryAfter == 3665s && !blocked.status,
                "Upstream rate limit did not stop subsequent requests or report the remaining cooldown");
        ImportService fallbackImports(db, Fixture(root, calls));
        const auto fallback = AnalyzeFailure(fallbackImports, "9009", RetrievalCode::RateLimited);
        Require(fallback.retryAfter == 60s && fallback.message.ends_with("0H 1M 0S."),
                "Missing Retry-After did not use the fallback cooldown");
        ImportService shortImports(db, Fixture(root, calls));
        const auto shortLimit = AnalyzeFailure(shortImports, "9010", RetrievalCode::RateLimited);
        Require(shortLimit.retryAfter == 1s && shortLimit.message.ends_with("0H 0M 1S."),
                "Short upstream cooldown was increased");
        std::this_thread::sleep_for(1100ms);
        Require(shortImports.Discard(Owner, Analyze(shortImports, Chapter)["previewId"].asString()),
                "Analysis remained blocked after the upstream cooldown expired");
    }
    {
        DatabaseService database(path);
        CatalogRepository catalog(database.Client());
        const auto results = catalog.List({.libraryOnly = true});
        Require(results["libraryCount"].asUInt() == 2, "Library did not survive restart");
        bool persisted = false;
        for (const auto& story : results["stories"])
            if (story["storyId"].asString() == storyId)
                persisted = story["publications"][0]["publicationId"].asString() == publicationId &&
                    story["publications"][0]["metadata"]["canonicalUrl"].asString() == Work;
        Require(persisted, "Persisted identifiers or canonical URL changed");
    }
}

void Serve(const std::filesystem::path& root, const std::filesystem::path& web, const std::filesystem::path& databasePath, int port)
{
    DatabaseService database(databasePath);
    auto& db = database.Client();
    if (db.execSqlSync("SELECT count(*) FROM source_instances")[0][0].as<int>() == 0) Sources(db);
    std::atomic_int calls{};
    CatalogController catalog(db, Fixture(root, calls));
    auto& app = drogon::app();
    app.setUploadPath((databasePath.parent_path() / "uploads").string());
    app.setDocumentRoot(web.string());
    app.registerPreRoutingAdvice([&](const auto& request, auto&& respond, auto&& next) {
        if (catalog.Handle(request, respond)) return;
        if (request->path() == "/library")
            return respond(drogon::HttpResponse::newFileResponse((web / "index.html").string()));
        next();
    });
    app.addListener("127.0.0.1", port).run();
}

} // namespace
} // namespace Scriptorium::Tests

int main(int argc, char** argv)
{
    trantor::Logger::enableSpdLog(spdlog::default_logger());
    try
    {
        if (argc == 6 && std::string_view(argv[1]) == "serve")
            Scriptorium::Tests::Serve(argv[2], argv[3], argv[4], std::stoi(argv[5]));
        else if (argc == 2) Scriptorium::Tests::Run(argv[1]);
        else throw std::invalid_argument("Expected the repository root or serve arguments");
        return 0;
    }
    catch (const std::exception& error)
    {
        spdlog::error("Catalog test failed: {}", error.what());
        return 1;
    }
}
