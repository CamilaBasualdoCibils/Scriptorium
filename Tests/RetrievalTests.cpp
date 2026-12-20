#include "Retrieval/Retriever.h"
#include "Providers/Reddit/RedditSearch.h"
#include "TestSupport.h"

#include <spdlog/spdlog.h>
#include <cstdlib>
#include <array>
#include <algorithm>
#include <arpa/inet.h>
#include <sys/socket.h>
#include <unistd.h>
#include <thread>
#include <poll.h>
#include <future>
#include <barrier>
#include <atomic>


namespace Scriptorium::Tests {

void Loopback(bool impersonate)
{
    const int listener = socket(AF_INET, SOCK_STREAM, 0);
    Require(listener >= 0, "Cannot open controlled HTTP test socket");
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(impersonate ? 0x7f000002 : INADDR_LOOPBACK);
    socklen_t length = sizeof(address);
    if (bind(listener, reinterpret_cast<sockaddr*>(&address), length) != 0 ||
        listen(listener, 4) != 0 ||
        getsockname(listener, reinterpret_cast<sockaddr*>(&address), &length) != 0)
    {
        close(listener);
        throw std::runtime_error("Cannot bind controlled HTTP test socket");
    }
    std::atomic_bool slowStarted{};
    std::jthread server([listener, &slowStarted](std::stop_token stop) {
        while (!stop.stop_requested())
        {
            pollfd ready{listener, POLLIN, 0};
            if (poll(&ready, 1, 50) <= 0) continue;
            const int connection = accept(listener, nullptr, nullptr);
            if (connection < 0) continue;
            char buffer[4096]{};
            std::string input;
            pollfd incoming{connection, POLLIN, 0};
            while (input.size() < 4096 && poll(&incoming, 1, 300) > 0)
            {
                const auto bytes = recv(connection, buffer, sizeof(buffer), 0);
                if (bytes <= 0) break;
                input.append(buffer, static_cast<std::size_t>(bytes));
                if (input.find("\r\n\r\n") != std::string::npos &&
                    (!input.starts_with("POST ") || input.ends_with("payload"))) break;
            }
            std::string reply;
            if (input.starts_with("GET /status/"))
            {
                const auto status = input.substr(12, 3);
                reply = "HTTP/1.1 " + status + " Fixture\r\n" +
                    (status == "429" ? "Retry-After: 2\r\n" : "") +
                    "Content-Length: 0\r\nConnection: close\r\n\r\n";
            }
            else if (input.starts_with("GET /slow "))
            {
                slowStarted = true;
                std::this_thread::sleep_for(std::chrono::milliseconds(250));
                reply = "HTTP/1.1 200 OK\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
            }
            else if (input.starts_with("GET /redirect "))
                reply = "HTTP/1.1 302 Found\r\nLocation: /binary\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
            else if (input.starts_with("GET /forbidden "))
                reply = "HTTP/1.1 403 Forbidden\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
            else if (input.starts_with("POST /echo ") && input.find("payload") != std::string_view::npos &&
                     input.find("X-Fixture: yes") != std::string_view::npos)
                reply = "HTTP/1.1 200 OK\r\nContent-Length: 2\r\nConnection: close\r\n\r\nok";
            else if (input.starts_with("GET /unsafe "))
                reply = "HTTP/1.1 302 Found\r\nLocation: http://10.0.0.1/private\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
            else
            {
                reply = "HTTP/1.1 200 OK\r\nContent-Length: 3\r\nX-Repeat: one\r\nX-Repeat: two\r\nConnection: close\r\n\r\n";
                reply.append("a\0b", 3);
            }
            send(connection, reply.data(), reply.size(), MSG_NOSIGNAL);
            close(connection);
        }
        close(listener);
    });
    RetrieverRequest request;
    const auto origin = std::string(impersonate ? "http://127.0.0.2:" : "http://127.0.0.1:") + std::to_string(ntohs(address.sin_port));
    request.deadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
    request.url = origin + "/redirect";
    const auto retrieve = impersonate ? MakeCurlImpersonateRetriever(true) : MakeCurlRetriever(true);
    const auto result = retrieve(request);
    const auto& response = std::get<RetrieverResponse>(result);
    Require(response.body == std::string("a\0b", 3) && response.effectiveUrl == origin + "/binary", "Binary response or redirect failed");
    Require(std::ranges::count_if(response.headers, [](const auto& item) { return item.first == "x-repeat"; }) == 2,
        "Repeated headers lost");
    request.url = origin + "/forbidden";
    Require(std::get<RetrieverError>(retrieve(request)).code == RetrievalCode::AccessDenied, "HTTP denial was not propagated");
    request.url = origin + "/echo";
    request.method = "POST";
    request.headers = {{"X-Fixture", "yes"}};
    request.body = "payload";
    Require(std::get<RetrieverResponse>(retrieve(request)).body == "ok", "POST data or request headers not received");
    request.method = "GET";
    request.headers.clear();
    request.body.clear();
    request.url = origin + "/unsafe";
    Require(std::get<RetrieverError>(retrieve(request)).code == RetrievalCode::AccessDenied, "External-origin redirect accepted");
    request.url = origin + "/binary";
    request.maxBytes = 2;
    Require(std::get<RetrieverError>(retrieve(request)).code == RetrievalCode::ResponseTooLarge, "Response bound ignored");
    request.url = origin + "/redirect";
    request.maxRequests = 1;
    Require(std::get<RetrieverError>(retrieve(request)).code == RetrievalCode::RequestBudgetExceeded, "Redirect budget ignored");
    request.maxRequests = 3;
    request.maxBytes = 1024;
    for (const auto& [status, code] : std::array{
        std::pair{401, RetrievalCode::AuthenticationRequired},
        std::pair{403, RetrievalCode::AccessDenied},
        std::pair{404, RetrievalCode::NotFound},
        std::pair{503, RetrievalCode::UnexpectedHttpStatus}})
    {
        request.url = origin + "/status/" + std::to_string(status);
        const auto result = retrieve(request);
        const auto& failure = std::get<RetrieverError>(result);
        Require(failure.code == code && failure.status == status, "Real HTTP failure mapping incorrect");
    }
    request.url = origin + "/slow";
    request.deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(80);
    auto waiting = std::async(std::launch::async, [&] { return retrieve(request); });
    const auto waitUntil = std::chrono::steady_clock::now() + std::chrono::seconds(1);
    while (!slowStarted && std::chrono::steady_clock::now() < waitUntil)
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    Require(slowStarted, "Controlled delayed request never reached the server");
    if (RetrieverAvailable("curl-impersonate"))
    {
        auto competing = request;
        competing.deadline = std::chrono::steady_clock::now() + std::chrono::seconds(1);
        const auto alternate = impersonate ? MakeCurlRetriever(true) : MakeCurlImpersonateRetriever(true);
        Require(std::get<RetrieverError>(alternate(competing)).code == RetrievalCode::RateLimited,
                "Domain concurrency policy was not shared across backends");
    }
    Require(std::get<RetrieverError>(waiting.get()).code == RetrievalCode::Timeout, "Active request deadline ignored");
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    request.deadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
    std::stop_source cancellation;
    request.cancellation = cancellation.get_token();
    std::jthread cancel([&] {
        std::this_thread::sleep_for(std::chrono::milliseconds(30));
        cancellation.request_stop();
    });
    Require(std::get<RetrieverError>(retrieve(request)).code == RetrievalCode::Cancelled, "Active request cancellation ignored");
    request.cancellation = {};
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    request.url = origin + "/status/429";
    const auto limited = retrieve(request);
    const auto& rateLimit = std::get<RetrieverError>(limited);
    Require(rateLimit.code == RetrievalCode::RateLimited && rateLimit.retryAfter == std::chrono::seconds(2),
            "Real Retry-After handling failed");

}

void Run()
{
    for (const auto& [status, expected] : std::array{
        std::pair{401L, RetrievalCode::AuthenticationRequired},
        std::pair{403L, RetrievalCode::AccessDenied},
        std::pair{404L, RetrievalCode::NotFound},
        std::pair{429L, RetrievalCode::RateLimited},
        std::pair{503L, RetrievalCode::UnexpectedHttpStatus}})
    {
        const auto result = MapHttpResponse({status, {{"retry-after", "15"}}, {}}, false);
        const auto& error = std::get<RetrieverError>(result);
        Require(error.code == expected && error.status == status &&
                error.retryAfter == std::chrono::seconds(15), "HTTP mapping lost error metadata");
    }
    Require(std::holds_alternative<RetrieverResponse>(MapHttpResponse({304}, true)), "Conditional 304 rejected");
    Require(std::holds_alternative<RetrieverError>(MapHttpResponse({304}, false)), "Unconditional 304 accepted");
    RetrieverRequest request;
    request.deadline = std::chrono::steady_clock::now() + std::chrono::seconds(1);
    request.url = "file:///etc/passwd";
    const auto curl = MakeRetriever("curl");
    Require(std::get<RetrieverError>(curl(request)).code == RetrievalCode::InvalidRequest, "Invalid scheme accepted");
    const auto unavailable = MakeRetriever("unknown-backend")(request);
    Require(std::get<RetrieverError>(unavailable).code == RetrievalCode::Unavailable, "Unknown backend silently fell back");
    if (RetrieverAvailable("curl-impersonate"))
        Require(std::get<RetrieverError>(MakeRetriever("curl-impersonate")(request)).code == RetrievalCode::InvalidRequest,
                "Real impersonation backend did not validate the request");
    else
    {
        auto valid = request;
        valid.url = "https://unavailable-fixture.invalid/";
        Require(std::get<RetrieverError>(MakeRetriever("curl-impersonate")(valid)).code == RetrievalCode::Unavailable,
                "Disabled impersonation backend silently used standard cURL");
    }
    request.url = "https://example.test";
    request.headers = {{"Host", "internal"}};
    Require(std::get<RetrieverError>(curl(request)).code == RetrievalCode::InvalidRequest, "Unsafe host header accepted");
    request.headers.clear();
    request.maxRequests = 0;
    Require(std::get<RetrieverError>(curl(request)).code == RetrievalCode::RequestBudgetExceeded, "Request budget ignored");
    request.maxRequests = 1;
    std::stop_source stop;
    stop.request_stop();
    request.cancellation = stop.get_token();
    Require(std::get<RetrieverError>(curl(request)).code == RetrievalCode::Cancelled, "Cancellation ignored");
    request.cancellation = {};
    request.deadline = std::chrono::steady_clock::now();
    Require(std::get<RetrieverError>(curl(request)).code == RetrievalCode::Timeout, "Expired deadline ignored");

    const auto html = R"(<html><body><shreddit-post permalink="/r/HFY/comments/abc/frontier/"
        post-title="The Glass Frontier" author="ExampleAuthor" created-timestamp="1970-01-01T00:01:40Z">
        <span slot="post-flair">Story</span></shreddit-post></body></html>)";
    const auto web = ParseRedditWeb(html);
    Json::Reader reader;
    Json::Value json;
    Require(reader.parse(R"({"data":{"children":[{"kind":"t3","data":{"id":"abc","subreddit":"HFY","title":"The Glass Frontier","author":"ExampleAuthor","link_flair_text":"Story","created_utc":100}}]}})", json), "Invalid test fixture");
    const auto api = ParseRedditListing(json);
    Require(web.size() == 1 && api.size() == 1 && web[0].title == api[0].title &&
        web[0].id == api[0].id && web[0].author == api[0].author &&
        web[0].subreddit == api[0].subreddit && web[0].timestamp == api[0].timestamp &&
        web[0].flair == api[0].flair, "Reddit adapters produced different normalized data");
    Reject([] { ParseRedditWeb("<html>Access blocked</html>"); }, "Interstitial returned success");
    try
    {
        ParseRedditWeb("<html><head><title>Access blocked</title></head><body>private body fixture</body></html>");
        throw std::logic_error("Expected parser failure");
    }
    catch (const std::runtime_error& error)
    {
        const std::string message = error.what();
        Require(message.find("access restriction") != std::string::npos &&
                message.find("Access blocked") != std::string::npos &&
                message.find("result elements=0") != std::string::npos &&
                message.find("private body fixture") == std::string::npos,
                "Reddit diagnostic lost context or exposed page body");
    }
    Require(ParseRedditWeb("<html><div data-testid='search-no-results'></div></html>").empty(), "Explicit empty result failed");
    SearchRequest search;
    search.query = "The Glass Frontier";
    search.subreddit = "HFY";
    const auto analysis = [](const auto&, const auto&, const auto&, auto) {
        Json::Value answer;
        answer["content"] = R"({"status":"complete","works":[{"title":"The Glass Frontier","author":"ExampleAuthor","representativeId":"abc","evidence":["abc"]}]})";
        return answer;
    };
    // Credentials are fixture-only. No actual network retriever is invoked.
    setenv("SCRIPTORIUM_REDDIT_ACCESS_TOKEN", "fixture-token", 1);
    setenv("SCRIPTORIUM_REDDIT_USER_AGENT", "fixture", 1);
    for (const auto* mode : {"public_web", "official_api"})
    {
        search.accessMethod = mode;
        search.retrieve = [&](const RetrieverRequest& outbound) -> RetrieverResult {
            const bool official = search.accessMethod == "official_api";
            Require(outbound.url.starts_with(official ? "https://oauth.reddit.com/r/HFY/" : "https://www.reddit.com/r/HFY/"),
                "Wrong Reddit request target");
            bool authorized = false;
            for (const auto& [name, value] : outbound.headers)
                if (name == "Authorization") authorized = value == "Bearer fixture-token";
            Require(authorized == official, "OAuth credential crossed access methods");
            return RetrieverResponse{200, {}, official ? CompactJson(json) : html, outbound.url};
        };
        const auto page = DiscoverReddit(search, MakeRedditTransport(), analysis, {});
        Require(page.hits.size() == 1 && page.hits[0].externalWorkId == "abc", "Fixture adapter did not reach inference result");
    }
    search.accessMethod = "public_web";
    search.retrieve = [](const RetrieverRequest& outbound) -> RetrieverResult {
        return RetrieverResponse{200, {{"content-type", "text/html; charset=utf-8"}},
            "<html><head><title>Verify you are human</title></head><body>private body fixture</body></html>", outbound.url};
    };
    try
    {
        MakeRedditTransport()(search, std::chrono::steady_clock::now() + std::chrono::seconds(1), {});
        throw std::logic_error("Expected a Reddit verification failure");
    }
    catch (const std::runtime_error& error)
    {
        const std::string message = error.what();
        Require(message.find("verification page") != std::string::npos &&
                message.find("Verify you are human") != std::string::npos &&
                message.find("HTTP=200") != std::string::npos &&
                message.find("content-type=text/html") != std::string::npos &&
                message.find("private body fixture") == std::string::npos,
                "Reddit retrieval diagnostics lost response metadata or exposed the body");
    }

}

} // namespace Scriptorium::Tests

int main(int argc, char** argv)
{
    try {
        if (argc == 2)
        {
            using namespace Scriptorium::Tests;
            const bool enabled = Scriptorium::RetrieverAvailable("curl-impersonate");
            if (std::string_view(argv[1]) == "both")
            {
                Require(enabled, "curl-impersonate is unavailable");
                std::barrier start(2);
                auto fork = std::async(std::launch::async, [&] { start.arrive_and_wait(); Loopback(true); });
                start.arrive_and_wait();
                Loopback(false);
                fork.get();
            }
            else Loopback(std::string_view(argv[1]) == "impersonate");
        }
        else Scriptorium::Tests::Run(); return EXIT_SUCCESS; }
    catch (const std::exception& error) { spdlog::error("{}", error.what()); return EXIT_FAILURE; }
}
