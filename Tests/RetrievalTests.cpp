#include "Providers/Reddit/RedditReadiness.h"
#include "Retrieval/Retriever.h"
#include "Retrieval/RobotsPolicyService.h"
#include "Retrieval/RetrievalLogging.h"
#include "Retrieval/PageReadiness.h"
#include "Retrieval/PageReadinessWire.h"
#include "Providers/SourceProviderRegistry.h"
#include "Providers/Ao3/Ao3SourceProvider.h"
#include "Retrieval/Chromium/ChromiumRetriever.hpp"
#include "Discovery/Reddit/RedditSearch.h"
#include "RedditStoryTestSupport.h"
#include "Providers/Reddit/RedditDevvitClient.h"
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
#include <fstream>


namespace Scriptorium::Tests {

RetrieverError ExpectBrowserError(RetrieverResult result, const std::string& label)
{
    if (auto* error = std::get_if<RetrieverError>(&result)) return *error;
    throw std::runtime_error("Expected browser failure: " + label);
}

void Loopback(bool impersonate, bool chromium = false)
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
    std::ifstream workFile(std::filesystem::path(__FILE__).parent_path() / "Fixtures/Ao3/work.html");
    std::string ao3Html{std::istreambuf_iterator<char>(workFile), {}};
    Require(!ao3Html.empty(), "Could not load AO3 HTTP fixture");
    for (std::size_t at = 0; (at = ao3Html.find("WORK_ID", at)) != std::string::npos;)
        ao3Html.replace(at, 7, "64099456");
    std::atomic_uint forbiddenRequests{}, documentFinalRequests{}, chapterRequests{}, parentRequests{};
    std::atomic_bool slowStarted{};
    std::atomic_bool subresourceRequested{};
    std::atomic_bool nativeBrowserRequest{};
    std::atomic_bool challengeProbe{};
    unsigned retryRequests = 0;
    std::jthread server([listener, &slowStarted, &subresourceRequested, &nativeBrowserRequest, &challengeProbe, &retryRequests, &forbiddenRequests, &documentFinalRequests, &chapterRequests, &parentRequests, &ao3Html, port = ntohs(address.sin_port)](std::stop_token stop) {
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
            else if (input.starts_with("GET /chain ") || input.starts_with("GET /loop ") ||
                input.starts_with("GET /missing-location "))
            {
                reply = "HTTP/1.1 302 Found\r\nContent-Length: 0\r\nConnection: close\r\n";
                if (input.starts_with("GET /chain ")) reply += "Location: redirect\r\n";
                if (input.starts_with("GET /loop ")) reply += "Location: /loop\r\n";
                reply += "\r\n";
            }
            else if (input.starts_with("GET /retry "))
            {
                reply = ++retryRequests == 1
                    ? "HTTP/1.1 502 Temporary\r\nContent-Length: 0\r\nConnection: close\r\n\r\n"
                    : "HTTP/1.1 200 OK\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
            }
            else if (input.starts_with("GET /render "))
            {
                nativeBrowserRequest = input.find("User-Agent: Mozilla/5.0") != std::string::npos &&
                    input.find("Chrome/") != std::string::npos &&
                    input.find("Sec-Fetch-Mode: navigate") != std::string::npos;
                const std::string html = "<html><body><img src='http://localhost:" + std::to_string(port) +
                    "/browser-subresource'><script src='/render.js'></script></body></html>";
                reply = "HTTP/1.1 200 OK\r\nContent-Type: text/html\r\nContent-Length: " +
                    std::to_string(html.size()) + "\r\nConnection: close\r\n\r\n" + html;
            }
            else if (input.starts_with("GET /challenge-fixture "))
            {
                const std::string html = "<html><title>Reddit</title><form hidden>"
                    "<input name='solution'><input name='js_challenge'><input name='jsc_token'></form>"
                    "<script>fetch('/challenge-probe')</script></html>";
                reply = "HTTP/1.1 200 OK\r\nContent-Type: text/html\r\nContent-Length: " +
                    std::to_string(html.size()) + "\r\nConnection: close\r\n\r\n" + html;
            }
            else if (input.starts_with("GET /challenge-probe "))
            {
                challengeProbe = true;
                reply = "HTTP/1.1 403 Forbidden\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
            }
            else if (input.starts_with("GET /render.js ") || input.starts_with("GET /render-data "))
            {
                const bool script = input.starts_with("GET /render.js ");
                const std::string body = script
                    ? "setTimeout(async () => { const reply = await fetch('/render-data'); const el = document.createElement('main');"
                      "el.id='generated'; el.textContent=await reply.text(); document.body.append(el); }, 100);"
                    : "Rendered HTML";
                reply = std::string("HTTP/1.1 200 OK\r\nContent-Type: ") +
                    (script ? "application/javascript" : "text/plain") +
                    "\r\nContent-Length: " + std::to_string(body.size()) + "\r\nConnection: close\r\n\r\n" + body;
            }
            else if (input.starts_with("GET /render-nav ") || input.starts_with("GET /render-final "))
            {
                const auto html = input.starts_with("GET /render-nav ")
                    ? "<html><script>setTimeout(() => location.assign('/render-final'), 50);</script></html>"
                    : "<html><main id='final'>Second document</main></html>";
                reply = "HTTP/1.1 200 OK\r\nContent-Type: text/html\r\nContent-Length: " +
                    std::to_string(std::string_view(html).size()) + "\r\nConnection: close\r\n\r\n" + html;
            }
            else if (input.starts_with("GET /render-empty ") || input.starts_with("GET /render-mutating ") ||
                     input.starts_with("GET /render-background "))
            {
                std::string html;
                if (input.starts_with("GET /render-empty "))
                    html = "<html><body><script>setTimeout(() => { const el = document.createElement('div');"
                           "el.setAttribute('data-testid', 'search-no-results'); document.body.append(el); }, 300);</script></body></html>";
                else if (input.starts_with("GET /render-mutating "))
                    html = "<html><body><main id='target'></main><script>let n=0; setInterval(() => {"
                           "document.getElementById('target').textContent=String(++n); }, 25);</script></body></html>";
                else
                    html = "<html><body><main id='target'>Ready</main><script>fetch('/render-stream');</script></body></html>";
                reply = "HTTP/1.1 200 OK\r\nContent-Type: text/html\r\nContent-Length: " +
                    std::to_string(html.size()) + "\r\nConnection: close\r\n\r\n" + html;
            }
            else if (input.starts_with("GET /render-stream "))
            {
                constexpr std::string_view partial = "HTTP/1.1 200 OK\r\nContent-Length: 100\r\nConnection: close\r\n\r\nx";
                send(connection, partial.data(), partial.size(), MSG_NOSIGNAL);
                std::this_thread::sleep_for(std::chrono::seconds(3));
            }
            else if (input.starts_with("GET /generic-terminal "))
            {
                const std::string html = "<html><main id='content'>Fixture</main><script>"
                    "const el=document.createElement('div'); el.id='session-expired'; document.body.append(el);"
                    "</script></html>";
                reply = "HTTP/1.1 200 OK\r\nContent-Type: text/html\r\nContent-Length: " +
                    std::to_string(html.size()) + "\r\nConnection: close\r\n\r\n" + html;
            }
            else if (input.starts_with("GET /interactive-fixture "))
            {
                const std::string html = "<html><body><button id='needs-human' style='position:absolute;left:20px;top:20px;width:200px;height:70px' "
                    "onclick=\"this.remove();document.body.append(Object.assign(document.createElement('main'),{id:'verified-content',textContent:'Human completed fixture'}))\">Continue</button></body></html>";
                reply = "HTTP/1.1 200 OK\r\nContent-Type: text/html\r\nContent-Length: " +
                    std::to_string(html.size()) + "\r\nConnection: close\r\n\r\n" + html;
            }
            else if (input.starts_with("GET /render-hang "))
            {
                const std::string html = "<html><script>for (;;) {}</script></html>";
                reply = "HTTP/1.1 200 OK\r\nContent-Type: text/html\r\nContent-Length: " +
                    std::to_string(html.size()) + "\r\nConnection: close\r\n\r\n" + html;
            }
            else if (input.starts_with("GET /browser-subresource "))
            {
                subresourceRequested = true;
                reply = "HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
            }
            else if (input.starts_with("GET /slow "))
            {
                slowStarted = true;
                std::this_thread::sleep_for(std::chrono::milliseconds(250));
                reply = "HTTP/1.1 200 OK\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
            }
            else if (input.starts_with("GET /works/64099456/chapters/164463898 "))
            {
                ++chapterRequests;
                reply = "HTTP/1.1 200 OK\r\nContent-Type: text/html\r\nContent-Length: " +
                    std::to_string(ao3Html.size()) + "\r\nConnection: close\r\n\r\n" + ao3Html;
            }
            else if (input.starts_with("GET /works/64099456 "))
            {
                ++parentRequests;
                reply = "HTTP/1.1 302 Found\r\nLocation: /works/64099456/chapters/164463898\r\n"
                    "Content-Length: 0\r\nConnection: close\r\n\r\n";
            }
            else if (input.starts_with("GET /document-redirect "))
                reply = "HTTP/1.1 302 Found\r\nLocation: /document-final\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
            else if (input.starts_with("GET /document-final "))
            {
                ++documentFinalRequests;
                const std::string body = "<html><body><p>Scoped document</p></body></html>";
                reply = "HTTP/1.1 200 OK\r\nContent-Type: text/html\r\nContent-Length: " + std::to_string(body.size()) +
                    "\r\nConnection: close\r\n\r\n" + body;
            }
            else if (input.starts_with("GET /redirect "))
                reply = "HTTP/1.1 302 Found\r\nLocation: /binary\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
            else if (input.starts_with("GET /forbidden ") || input.starts_with("GET /robots.txt "))
            {
                ++forbiddenRequests;
                reply = "HTTP/1.1 403 Forbidden\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
            }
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
    const auto checkAo3Chapter = [&](const Retrieve& native) {
        constexpr std::string_view ao3Origin = "https://archiveofourown.org";
        constexpr std::string_view submitted = "https://archiveofourown.org/works/64099456/chapters/164463898";
        const auto work = DetectAo3Work(std::string(submitted));
        Require(work && work->retrievalUrl == submitted &&
                work->canonicalUrl == "https://archiveofourown.org/works/64099456", "Incorrect chapter identity");
        Ao3SourceProvider provider([](const RetrieverRequest& policy) -> RetrieverResult {
            return RetrieverResponse{200, {}, "User-agent: *\nDisallow: /private\n", policy.url};
        });
        RetrievalOptions options;
        options.maxHTTPRequests = 1;
        options.maxRedirects = 0;
        options.maxAttempts = 1;
        options.timeoutMs = 300000;
        options.maxResponseMiB = 3;
        RetrieverOptions transports;
        transports.curl.connectTimeoutMs = 300000;
        transports.impersonate.connectTimeoutMs = 300000;
        const auto mapped = [&](const RetrieverRequest& approved) -> RetrieverResult {
            Require(approved.url.starts_with(ao3Origin), "Fixture received an unapproved origin");
            Require(approved.deadline > std::chrono::steady_clock::now() + std::chrono::seconds(290) &&
                    approved.deadline <= std::chrono::steady_clock::now() + std::chrono::minutes(5) &&
                    (chromium || approved.connectTimeout.count() == 300000),
                    "Five-minute timeout settings did not reach the native retrieval");
            auto local = approved;
            local.url = origin + approved.url.substr(ao3Origin.size());
            local.allowRedirect = {};
            // Only the controlled fixture endpoint is contacted.
            auto result = native(local);
            if (auto* response = std::get_if<RetrieverResponse>(&result))
                response->effectiveUrl = std::string(ao3Origin) + response->effectiveUrl.substr(origin.size());
            return result;
        };
        const auto metadata = provider.Analyze(*work,
            ConfigureRetriever(mapped, chromium ? "chromium" : impersonate ? "curl-impersonate" : "curl", options, transports),
            {}, options);
        Require(metadata.canonicalUrl == work->canonicalUrl && metadata.title == "Orbit of Paper" &&
                chapterRequests == 1 && parentRequests == 0,
                "Controlled HTTP chapter metadata retrieval requested its parent or lost identity");
    };
    if (chromium)
    {
        const ChromiumRetriever browser(true);
        const ChromiumRetriever productionBrowser;
        auto privateRequest = request;
        privateRequest.url = "http://127.0.0.2:" + std::to_string(ntohs(address.sin_port)) + "/private";
        Require(ExpectBrowserError(productionBrowser.Retrieve(privateRequest), privateRequest.url).code ==
            RetrievalCode::AccessDenied, "Native browser accepted a private destination outside fixture mode");
        RetrieverRequest policy;
        policy.url = origin + "/robots.txt";
        policy.documentOnly = true;
        policy.maxRequests = 1;
        policy.deadline = std::chrono::steady_clock::now() + std::chrono::seconds(8);
        policy.headers = {{"Accept", "text/plain"}, {"User-Agent", std::string(MetadataCrawlerUserAgent)}};
        const auto realDenied = ExpectBrowserError(browser.Retrieve(policy), "robots 403");
        Require(realDenied.code == RetrievalCode::AccessDenied && realDenied.status == 403 &&
                realDenied.requestsUsed == 1 && forbiddenRequests == 1,
                "Real HTTP 403 did not preserve one admitted request");
        policy.maxRequests = 0;
        const auto localDenied = ExpectBrowserError(browser.Retrieve(policy), "zero budget");
        Require(localDenied.code == RetrievalCode::RequestBudgetExceeded && !localDenied.status &&
                localDenied.requestsUsed == 0 && forbiddenRequests == 1,
                "Local zero budget was reported as upstream denial or contacted fixture");
        RetrieverRequest scoped;
        scoped.url = origin + "/document-redirect";
        scoped.documentOnly = true;
        scoped.deadline = std::chrono::steady_clock::now() + std::chrono::seconds(12);
        scoped.headers = {{"Accept", "text/html"}, {"User-Agent", "Scriptorium fixture"}};
        scoped.allowRedirect = [&](std::string_view target) { return target == origin + "/document-final"; };
        scoped.maxRequests = 1;
        const auto exhausted = ExpectBrowserError(RetrieveRestrictedDocument(
            [&](const RetrieverRequest& hop) { return browser.Retrieve(hop); }, scoped), "one request budget");
        Require(exhausted.code == RetrievalCode::RequestBudgetExceeded && exhausted.status == 302 &&
                exhausted.requestsUsed == 1 && documentFinalRequests == 0,
                "Redirect budget contacted its target or invented a 403");
        auto normalBudget = scoped;
        normalBudget.documentOnly = false;
        normalBudget.allowRedirect = {};
        normalBudget.headers.clear();
        const auto normalExhausted = ExpectBrowserError(browser.Retrieve(normalBudget), "full-page redirect budget");
        Require(normalExhausted.code == RetrievalCode::RequestBudgetExceeded && !normalExhausted.status &&
                normalExhausted.requestsUsed == 1 && documentFinalRequests == 0,
                "Full-page redirect escaped the browser request budget");
        scoped.maxRequests = 4;
        RetrievalOptions browserOptions;
        browserOptions.maxHTTPRequests = 4;
        browserOptions.maxRedirects = 0;
        browserOptions.maxAttempts = 1;
        browserOptions.requestIntervalMs = 2000;
        browserOptions.timeoutMs = 10000;
        const Retrieve navigate = [&](const RetrieverRequest& logical) {
            return RetrieveRestrictedDocument([&](const RetrieverRequest& hop) {
                Require(hop.maxRequests == 1 && hop.maxAttempts == 1 && hop.maxRedirects == 0 &&
                        hop.deadline <= logical.deadline, "Chromium navigation escaped parent logical limits");
                return browser.Retrieve(hop);
            }, logical);
        };
        std::this_thread::sleep_for(std::chrono::milliseconds(2100)); // New source interval applies to previous admitted request too.
        scoped.deadline = std::chrono::steady_clock::now() + std::chrono::seconds(12);
        const auto disabledRedirect = ExpectBrowserError(ConfigureRetriever(navigate, "chromium", browserOptions, {})(scoped),
                                                        "configured zero redirects");
        Require(disabledRedirect.code == RetrievalCode::RedirectLimitExceeded &&
            disabledRedirect.requestsUsed == 1 && documentFinalRequests == 0, "Chromium ignored configured redirect limit");
        std::this_thread::sleep_for(std::chrono::milliseconds(2100));
        browserOptions.maxRedirects = 1;
        scoped.deadline = std::chrono::steady_clock::now() + std::chrono::seconds(12);
        const auto document = ConfigureRetriever(navigate, "chromium", browserOptions, {})(scoped);
        if (const auto* error = std::get_if<RetrieverError>(&document)) throw std::runtime_error(error->message);
        Require(std::get<RetrieverResponse>(document).body.find("Scoped document") != std::string::npos &&
                std::get<RetrieverResponse>(document).requestsUsed == 2, "Scoped Chromium navigation failed");
        std::this_thread::sleep_for(std::chrono::milliseconds(2100));
        request.url = origin + "/render";
        request.readiness = PageReadinessPolicy{{{false, {
            {ReadinessKind::ElementPresent, {}, "main[id=generated]"},
            {ReadinessKind::ElementAbsent, {}, "[id=loading]"},
        }}}};
        request.deadline = std::chrono::steady_clock::now() + std::chrono::seconds(12);
        const auto result = browser.Retrieve(request);
        if (const auto* error = std::get_if<RetrieverError>(&result)) throw std::runtime_error(error->message);
        const auto& reply = std::get<RetrieverResponse>(result);
        Require(reply.status == 200 && reply.effectiveUrl == request.url &&
            reply.body.find("<main") == std::string::npos && reply.renderedHtml &&
            reply.renderedHtml->find("<main id=\"generated\">Rendered HTML</main>") != std::string::npos,
            "CEF did not render asynchronous JavaScript or altered the raw response metadata");
        Require(nativeBrowserRequest, "The main document did not use Chromium-native navigation headers");
        Require(!subresourceRequested, "Chromium escaped the network namespace");
        request.url = origin + "/forbidden";
        const auto denied = ExpectBrowserError(browser.Retrieve(request), request.url);
        Require(denied.code == RetrievalCode::AccessDenied && denied.status == 403 && denied.requestsUsed == 1 && forbiddenRequests == 2,
            "Chromium did not preserve the main HTTP denial");
        request.url = origin + "/render";
        request.method = "POST";
        Require(ExpectBrowserError(browser.Retrieve(request), request.url).code == RetrievalCode::UnsupportedCapability,
            "Chromium accepted POST");
        request.method = "GET";
        std::stop_source cancel;
        request.cancellation = cancel.get_token();
        std::promise<void> received;
        request.inspectDocument = [&](const RetrieverResponse& response) -> std::optional<RetrieverError> {
            if (!response.renderedHtml) received.set_value();
            return std::nullopt;
        };
        auto cancelled = std::async(std::launch::async, [&] { return browser.Retrieve(request); });
        Require(received.get_future().wait_for(std::chrono::seconds(4)) == std::future_status::ready,
            "Chromium cancellation fixture did not reach the render phase");
        auto competing = request;
        competing.inspectDocument = {};
        competing.cancellation = {};
        Require(ExpectBrowserError(browser.Retrieve(competing), competing.url).code == RetrievalCode::RateLimited,
            "Concurrent browser use interfered with an active session");
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        cancel.request_stop();
        Require(ExpectBrowserError(cancelled.get(), "cancelled").code == RetrievalCode::Cancelled,
            "Chromium ignored cancellation during rendering");
        request.inspectDocument = {};
        request.cancellation = {};
        request.deadline = std::chrono::steady_clock::now() + std::chrono::seconds(12);
        Require(std::holds_alternative<RetrieverResponse>(browser.Retrieve(request)),
            "Chromium could not render after cancelling and cleaning up its preceding session");
        request.readiness = PageReadinessPolicy{{{false, {
            {ReadinessKind::ElementPresent, {}, "[id=never-present]"},
        }}}};
        request.deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
        Require(ExpectBrowserError(browser.Retrieve(request), request.url).code == RetrievalCode::Timeout,
            "Missing mandatory readiness condition returned successful HTML");
        request.url = origin + "/render-nav";
        request.readiness = PageReadinessPolicy{{{false, {
            {ReadinessKind::ElementPresent, {}, "[id=final]"},
        }}}};
        request.deadline = std::chrono::steady_clock::now() + std::chrono::seconds(8);
        const auto navigated = browser.Retrieve(request);
        if (const auto* error = std::get_if<RetrieverError>(&navigated)) throw std::runtime_error(error->message);
        const auto& finalPage = std::get<RetrieverResponse>(navigated);
        Require(finalPage.effectiveUrl == origin + "/render-final" && finalPage.body.find("Second document") != std::string::npos &&
            finalPage.renderedHtml && finalPage.renderedHtml->find("Second document") != std::string::npos,
            "Browser navigation returned stale metadata or rendered HTML");
        request.url = origin + "/render-empty";
        request.readiness = PageReadinessPolicy{{{true, {
            {ReadinessKind::ElementPresent, {}, "shreddit-post"},
            {ReadinessKind::ElementPresent, {}, "[data-testid=search-no-results]"},
        }}}};
        request.deadline = std::chrono::steady_clock::now() + std::chrono::seconds(6);
        const auto emptyResult = browser.Retrieve(request);
        if (const auto* error = std::get_if<RetrieverError>(&emptyResult)) throw std::runtime_error(error->message);
        Require(ParseRedditWeb(*std::get<RetrieverResponse>(emptyResult).renderedHtml).empty(),
            "Delayed empty result was not recognized");
        request.readiness.reset();
        request.url = origin + "/challenge-fixture";
        request.inspectDocument = ClassifyRedditDocument;
        request.deadline = std::chrono::steady_clock::now() + std::chrono::seconds(6);
        Require(ExpectBrowserError(browser.Retrieve(request), request.url).code == RetrievalCode::VerificationRequired &&
            !challengeProbe, "Native Chromium executed a known verification page before inspection");
        request.inspectDocument = {};
        request.url = origin + "/generic-terminal";
        request.readiness = PageReadinessPolicy{{{false, {
            {ReadinessKind::ElementPresent, {}, "[id=never-ready]"},
        }}}};
        request.inspectDocument = [](const RetrieverResponse& response) -> std::optional<RetrieverError> {
            if (response.renderedHtml && response.renderedHtml->find("id=\"session-expired\"") != std::string::npos)
                return RetrieverError{RetrievalCode::AuthenticationRequired, "Fixture requires authentication.", response.status};
            return {};
        };
        request.deadline = std::chrono::steady_clock::now() + std::chrono::seconds(6);
        const auto terminal = ExpectBrowserError(browser.Retrieve(request), request.url);
        Require(terminal.code == RetrievalCode::AuthenticationRequired && terminal.status == 200,
            "Provider classification waited for an impossible readiness condition");
        request.inspectDocument = {};
        request.readiness.reset();
        request.url = origin + "/interactive-fixture";
        const auto owner = HumanInteractionManager::NewId();
        const auto operation = HumanInteractionManager::NewId();
        const auto controller = HumanInteractionManager::NewId();
        request.interactionScope = InteractionScope{owner, operation, "Controlled fixture"};
        request.inspectDocument = [](const RetrieverResponse& response) -> std::optional<RetrieverError> {
            const auto& html = response.renderedHtml ? *response.renderedHtml : response.body;
            if (html.find("id='needs-human'") != std::string::npos || html.find("id=\"needs-human\"") != std::string::npos)
                return RetrieverError{RetrievalCode::VerificationRequired, "Fixture requires human input.", response.status};
            return {};
        };
        request.readiness = PageReadinessPolicy{{{false, {{ReadinessKind::ElementPresent, {}, "[id=verified-content]"}}}}};
        request.deadline = std::chrono::steady_clock::now() + std::chrono::seconds(12);
        std::stop_source interactionStop;
        request.cancellation = interactionStop.get_token();
        auto waiting = std::async(std::launch::async, [&] { return browser.Retrieve(request); });
        auto& manager = HumanInteractionManager::Instance();
        std::string interactionId;
        try
        {
            for (unsigned i = 0; i < 150 && interactionId.empty(); ++i)
            {
                const auto entries = manager.List(owner);
                if (!entries.empty()) interactionId = entries.front().id;
                else std::this_thread::sleep_for(std::chrono::milliseconds(20));
            }
            Require(!interactionId.empty(), "Browser did not request human assistance");
            Require(!manager.Claim(HumanInteractionManager::NewId(), interactionId, controller), "Another owner claimed interaction");
            Require(manager.Claim(owner, interactionId, controller), "Could not claim fixture browser");
            Require(!manager.Claim(owner, interactionId, HumanInteractionManager::NewId()), "Second controller claimed browser");
            std::optional<std::string> pixels;
            for (unsigned i = 0; i < 100 && !pixels; ++i)
            {
                pixels = manager.Frame(owner, interactionId, controller);
                if (!pixels) std::this_thread::sleep_for(std::chrono::milliseconds(100));
            }
            Require(pixels && pixels->starts_with("BM") && pixels->size() == 54 + 800 * 600 * 4, "No real CEF offscreen frame was delivered");
            Json::Value event;
            event["kind"] = "click"; event["x"] = 100; event["y"] = 50;
            Require(manager.Input(owner, interactionId, controller, event), "Fixture click was not relayed");
            Require(waiting.wait_for(std::chrono::seconds(8)) == std::future_status::ready, "Interactive retrieval did not resume");
            const auto result = waiting.get();
            if (auto* failure = std::get_if<RetrieverError>(&result)) throw std::runtime_error(failure->message);
            const auto& response = std::get<RetrieverResponse>(result);
            Require(response.renderedHtml && response.renderedHtml->find("Human completed fixture") != std::string::npos &&
                manager.Inspect(owner, interactionId)->state == HumanInteractionState::Completed,
                "Browser did not return the actual post-interaction document");
        }
        catch (...)
        {
            interactionStop.request_stop();
            if (!interactionId.empty()) manager.Cancel(owner, interactionId);
            throw;
        }
        request.interactionScope.reset();
        request.inspectDocument = {};
        request.readiness.reset();
        request.cancellation = {};
        request.url = origin + "/render-mutating";
        request.deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
        Require(ExpectBrowserError(browser.Retrieve(request), request.url).code == RetrievalCode::Timeout,
            "Continuously mutating document was incorrectly deemed stable");
        request.url = origin + "/render-background";
        request.deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
        Require(ExpectBrowserError(browser.Retrieve(request), request.url).code == RetrievalCode::Timeout,
            "Long-lived background request escaped the absolute deadline");
        std::this_thread::sleep_for(std::chrono::milliseconds(1200));
        request.url = origin + "/render-hang";
        request.deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
        Require(ExpectBrowserError(browser.Retrieve(request), request.url).code == RetrievalCode::Timeout,
            "Hung Chromium page ignored the request deadline");
        checkAo3Chapter([&](const RetrieverRequest& hop) { return browser.Retrieve(hop); });
        return;
    }
    auto scoped = request;
    scoped.url = origin + "/document-redirect";
    scoped.documentOnly = true;
    scoped.deadline = std::chrono::steady_clock::now() + std::chrono::seconds(8);
    scoped.allowRedirect = [&](std::string_view target) { return target == origin + "/document-final"; };
    const auto document = retrieve(scoped);
    if (const auto* error = std::get_if<RetrieverError>(&document)) throw std::runtime_error(error->message);
    Require(std::get<RetrieverResponse>(document).requestsUsed == 2, "Scoped HTTP redirect count incorrect");
    request.deadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
    auto classificationRequest = request;
    classificationRequest.url = origin + "/challenge-fixture";
    classificationRequest.inspectDocument = ClassifyRedditDocument;
    const auto classified = ExpectBrowserError(retrieve(classificationRequest), classificationRequest.url);
    Require(classified.code == RetrievalCode::VerificationRequired && classified.status == 200,
        "HTTP retriever did not execute the shared provider classification");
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
    Require(std::get<RetrieverError>(retrieve(request)).code == RetrievalCode::RedirectDenied, "External-origin redirect accepted");
    request.url = origin + "/binary";
    request.maxBytes = 2;
    Require(std::get<RetrieverError>(retrieve(request)).code == RetrievalCode::ResponseTooLarge, "Response bound ignored");
    request.url = origin + "/redirect";
    request.maxRequests = 1;
    Require(std::get<RetrieverError>(retrieve(request)).code == RetrievalCode::RequestBudgetExceeded, "Redirect budget ignored");
    request.maxRequests = 3;
    request.maxBytes = 1024;
    request.url = origin + "/chain";
    request.maxRedirects = 1;
    const auto hopLimit = std::get<RetrieverError>(retrieve(request));
    Require(hopLimit.code == RetrievalCode::RedirectLimitExceeded && hopLimit.requestsUsed == 2 &&
            hopLimit.status == 302, "Redirect hops were not counted separately");
    request.maxRedirects = 2;
    Require(std::get<RetrieverResponse>(retrieve(request)).requestsUsed == 3, "Multi-hop redirect count was wrong");
    request.url = origin + "/loop";
    const auto loop = std::get<RetrieverError>(retrieve(request));
    Require(loop.code == RetrievalCode::RedirectLoop && loop.requestsUsed == 1, "Redirect loop was sent twice");
    request.url = origin + "/missing-location";
    Require(std::get<RetrieverError>(retrieve(request)).code == RetrievalCode::InvalidResponse, "Missing Location accepted");
    request.url = origin + "/retry";
    request.maxAttempts = 2;
    Require(std::get<RetrieverResponse>(retrieve(request)).requestsUsed == 2, "Transient GET did not retry exactly once");
    request.maxAttempts = 1;
    if (!impersonate)
    {
        request.url = origin + "/redirect";
        request.allowRedirect = [](std::string_view) { return false; };
        const auto denied = std::get<RetrieverError>(retrieve(request));
        Require(denied.code == RetrievalCode::RedirectDenied && denied.requestsUsed == 1,
                "Request was sent before navigation policy approval");
        request.allowRedirect = {};
    }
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
    checkAo3Chapter(retrieve);

}

void Run()
{
    using namespace std::chrono_literals;
    auto& interactions = HumanInteractionManager::Instance();
    const auto owner = HumanInteractionManager::NewId();
    const auto other = HumanInteractionManager::NewId();
    const auto id = interactions.Request({owner, HumanInteractionManager::NewId(), "Fixture"}, "http://fixture",
        {[] { return std::optional<std::string>("frame"); }, [](const Json::Value&) { return true; }});
    Require(id && !interactions.Inspect(other, *id), "Interaction ownership was not isolated");
    Require(interactions.Claim(owner, *id, owner) && !interactions.Claim(owner, *id, other), "Interaction controller was not exclusive");
    Require(interactions.Cancel(owner, *id) && interactions.Cancel(owner, *id), "Cancellation was not idempotent");
    Require(!interactions.Frame(owner, *id, owner), "Cancelled resource remained accessible");

    const auto completed = interactions.Request({owner, HumanInteractionManager::NewId(), "Fixture"}, "http://fixture",
        {[] { return std::optional<std::string>("frame"); }, [](const Json::Value&) { return true; }});
    Require(completed && interactions.Claim(owner, *completed, owner), "Cannot claim completion fixture");
    interactions.Finish(*completed, HumanInteractionState::Completed);
    interactions.Finish(*completed, HumanInteractionState::Failed);
    Require(interactions.Inspect(owner, *completed)->state == HumanInteractionState::Completed &&
        !interactions.Cancel(owner, *completed), "Terminal state was overwritten");
    HumanInteractionManager restarted;
    Require(!restarted.Inspect(owner, *completed), "A new manager recovered an invalid browser session");
    const auto expires = interactions.Request({owner, HumanInteractionManager::NewId(), "Fixture"}, "http://fixture",
        {[] { return std::optional<std::string>("frame"); }, [](const Json::Value&) { return true; }}, 1s);
    Require(expires && interactions.Claim(owner, *expires, owner), "Cannot claim expiry fixture");
    std::this_thread::sleep_for(1s);
    Require(interactions.Inspect(owner, *expires)->state == HumanInteractionState::Expired &&
        !interactions.Frame(owner, *expires, owner), "Expired interaction retained its resource");

    PageReadinessTracker readiness;
    const auto start = PageReadinessTracker::Clock::time_point{};
    readiness.BeginDocument();
    const auto initial = readiness.Generation();
    Require(!readiness.Observe(initial, "<p>Loading</p>", false, start), "Ready before load");
    readiness.LoadComplete(start);
    Require(!readiness.Observe(initial, "<p>Loading</p>", false, start), "Ready without stability");
    Require(!readiness.Observe(initial, "<p>Results</p>", false, start + 300ms), "Mutation did not reset stability");
    Require(!readiness.Observe(initial, "<p>Results</p>", true, start + 500ms), "Ready while fetching");
    Require(readiness.Observe(initial, "<p>Results</p>", false, start + 700ms), "Stable document did not become ready");
    readiness.BeginDocument();
    readiness.LoadComplete(start + 1s);
    Require(!readiness.Observe(initial, "<p>Old</p>", false, start + 2s), "Stale document was accepted");

    PageReadinessPolicy genericPolicy{{{true, {{ReadinessKind::ElementPresent, {}, "[id=content]"}}}}};
    const auto decodedPolicy = DecodePageReadiness(EncodePageReadiness(genericPolicy));
    Require(decodedPolicy && decodedPolicy->groups.size() == 1, "Readiness policy was not preserved across the helper boundary");
    genericPolicy.groups[0].conditions[0].selector = "script:invalid(";
    Require(!DecodePageReadiness(EncodePageReadiness(genericPolicy)), "Invalid provider selector accepted");

    const auto* reddit = FindSourceProvider("reddit");
    const auto* curlDescriptor = FindRetriever("curl");
    const auto* chromiumDescriptor = FindRetriever("chromium");
    Require(reddit && curlDescriptor && chromiumDescriptor, "Missing source or retriever descriptor");
    const auto publicWeb = reddit->Requirements("public_web");
    const auto official = reddit->Requirements("official_api");
    Require(publicWeb && official && curlDescriptor->Supports(*publicWeb) &&
        chromiumDescriptor->Supports(*publicWeb) && curlDescriptor->Supports(*official) &&
        !chromiumDescriptor->Supports(*official), "Reddit access modes expose the wrong compatible retrievers");
    const auto* ao3 = FindSourceProvider("ao3");
    const auto* royalRoad = FindSourceProvider("royalroad");
    const auto* impersonateDescriptor = FindRetriever("curl-impersonate");
    Require(ao3 && royalRoad && impersonateDescriptor, "Missing provider or retriever descriptor");
    for (const auto* retriever : {curlDescriptor, impersonateDescriptor, chromiumDescriptor})
        Require(ao3->SupportsRetriever("public_web", *retriever) &&
                royalRoad->SupportsRetriever("public_web", *retriever), "Public source excluded a compatible retriever");
    RetrieverDescriptor future = *chromiumDescriptor;
    future.id = "future";
    future.sessions = true;
    Require(ao3->SupportsRetriever("public_web", future), "Extra capabilities excluded a future retriever");
    future.documentOnly = false;
    Require(!ao3->SupportsRetriever("public_web", future) &&
            royalRoad->SupportsRetriever("public_web", future), "Missing required capability accepted");
    Require(reddit->SupportsRetriever("devvit", *curlDescriptor) &&
            !reddit->SupportsRetriever("devvit", *impersonateDescriptor), "Devvit access policy changed");
    RetrievalOptions configured;
    configured.maxHTTPRequests = 6;
    configured.maxRedirects = 0;
    configured.maxAttempts = 2;
    configured.timeoutMs = 750;
    configured.maxResponseMiB = 1;
    RetrieverOptions transport;
    transport.curl.connectTimeoutMs = 450;
    transport.impersonate.connectTimeoutMs = 100;
    RetrieverRequest constrained;
    constrained.maxRequests = 2;
    constrained.deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
    const auto originalDeadline = constrained.deadline;
    const auto check = [&](const RetrieverRequest& outbound) -> RetrieverResult {
        Require(outbound.maxRequests == 2 && outbound.maxAttempts == 2 && outbound.maxRedirects == 0 &&
                outbound.maxBytes == 1024 * 1024 && outbound.connectTimeout.count() == 450 &&
                outbound.deadline < originalDeadline, "Source configuration did not compose with provider limits");
        return RetrieverResponse{};
    };
    ConfigureRetriever(check, "curl", configured, transport)(constrained);
    configured.requestIntervalMs = 2500;
    constrained.documentOnly = true;
    ConfigureRetriever([&](const RetrieverRequest& outbound) -> RetrieverResult {
        Require(outbound.maxRequests == 2 && outbound.maxAttempts == 2 &&
            outbound.maxRedirects == 0 && outbound.maxBytes == 1024 * 1024 &&
            outbound.requestInterval.count() == 2500 && outbound.connectTimeout.count() == 0 &&
            outbound.deadline < originalDeadline, "Chromium document retrieval ignored configured options");
        return RetrieverResponse{};
    }, "chromium", configured, transport)(constrained);
    ConfigureRetriever([&](const RetrieverRequest& outbound) -> RetrieverResult {
        Require(outbound.connectTimeout.count() == 100 && outbound.requestInterval.count() == 2500,
                "cURL Impersonate selected the wrong transport settings");
        return RetrieverResponse{};
    }, "curl-impersonate", configured, transport)(constrained);
    RetrieverRequest browserOnly;
    browserOnly.readiness = PageReadinessPolicy{};
    Require(std::get<RetrieverError>(MakeCurlRetriever()(browserOnly)).code == RetrievalCode::UnsupportedCapability,
        "HTTP retriever ignored explicitly required browser readiness");
    browserOnly.readiness.reset();
    browserOnly.requireRenderedDom = true;
    Require(std::get<RetrieverError>(MakeCurlRetriever()(browserOnly)).code == RetrievalCode::JavaScriptRequired,
        "HTTP retriever failed to identify missing rendering capability");
    const RetrievalRequirements rendered{.javascript = true, .renderedDom = true};
    Require(!curlDescriptor->Supports(rendered) && chromiumDescriptor->Supports(rendered),
        "Rendered content was not restricted to capable retrievers");

    Require(RetrievalLogUrl("https://archiveofourown.org/works/64099456") ==
                "https://archiveofourown.org/works/64099456" &&
            RetrievalLogUrl("https://example.org:8443/path?token=secret#fragment") ==
                "https://example.org:8443/path?[redacted]" &&
            RetrievalLogUrl("https://user:secret@example.org/path").find("secret") == std::string::npos &&
            RetrievalLogUrl("https://example.org/path\nsecret") == "[invalid URL]",
            "Retrieval URL diagnostics exposed sensitive fields or modified a public path");
    const RobotsPolicy rules("User-agent: *\nDisallow: /private\n"
        "User-agent: OtherBot\nDisallow: /\n"
        "User-agent: sCrIpToRiUm\nDisallow: /works/*?*secret\nDisallow: /encoded/%7Euser\n"
        "User-agent: Scriptorium\nDisallow: /blocked\nAllow: /blocked/public\n"
        "Disallow: /tie\nAllow: /tie\nDisallow: /exact$\n");
    Require(rules.Allows(MetadataCrawlerToken, "/private") &&
            !rules.Allows(MetadataCrawlerToken, "/works/1?secret") &&
            !rules.Allows(MetadataCrawlerToken, "/encoded/~user") &&
            !rules.Allows(MetadataCrawlerToken, "/blocked") &&
            rules.Allows(MetadataCrawlerToken, "/blocked/public") &&
            rules.Allows(MetadataCrawlerToken, "/tie") &&
            !rules.Allows(MetadataCrawlerToken, "/exact") &&
            rules.Allows(MetadataCrawlerToken, "/exactly") &&
            !rules.Allows("DifferentCrawler", "/private"), "Robots group matching or path precedence failed");
    unsigned policyRequests = 0;
    RobotsPolicyService policies([&](const RetrieverRequest& outbound) -> RetrieverResult {
        ++policyRequests;
        Require(outbound.maxRequests == 1 && outbound.maxRedirects == 0 &&
                !outbound.documentOnly && outbound.headers.back().second == MetadataCrawlerUserAgent,
                "Robots retrieval did not use independent bounded HTTP settings");
        if (outbound.url == "https://limited.example/robots.txt")
            return MapHttpResponse({429, {{"retry-after", "1"}}, {}, outbound.url}, false);
        if (outbound.url == "https://denied.example/robots.txt")
        {
            RetrieverError failure{RetrievalCode::AccessDenied, "Fixture denial", 403};
            failure.requestsUsed = 1;
            return failure;
        }
        return RetrieverResponse{200, {}, "User-agent: *\nDisallow: /private\n", outbound.url};
    });
    const auto policyDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    const auto first = policies.Get("https://fixture.example", policyDeadline, {});
    const auto cached = policies.Get("https://fixture.example", policyDeadline, {});
    Require(first.requestsUsed == 1 && cached.requestsUsed == 0 && first.policy == cached.policy &&
            policyRequests == 1 && !cached.policy->Allows(MetadataCrawlerToken, "/private"),
            "Robots service did not share its policy cache");
    for (const bool cachedFailure : {false, true})
    {
        try { policies.Get("https://denied.example", policyDeadline, {}); throw std::runtime_error("Robots 403 allowed"); }
        catch (const RetrieverFailure& error)
        {
            Require(error.Error().code == RetrievalCode::AccessDenied &&
                    error.Error().requestsUsed == (cachedFailure ? 0u : 1u) &&
                    error.Error().status == (cachedFailure ? std::nullopt : std::optional<long>(403)),
                    "Robots denial lost status or confused a cached failure with a fresh response");
        }
    }
    Require(policyRequests == 2, "Cached robots denial triggered another HTTP request");
    for (const bool cachedFailure : {false, true})
    {
        try { policies.Get("https://limited.example", policyDeadline, {}); throw std::runtime_error("Robots 429 allowed"); }
        catch (const RetrieverFailure& error)
        {
            Require(error.Error().code == RetrievalCode::RateLimited && error.Error().retryAfter == std::chrono::seconds(1) &&
                    error.Error().status == (cachedFailure ? std::nullopt : std::optional<long>(429)),
                    "Robots 429 did not honor short Retry-After or report cached cooldown");
        }
    }
    Require(policyRequests == 3, "Cached robots 429 triggered another HTTP request");
    std::this_thread::sleep_for(std::chrono::milliseconds(1100));
    try { policies.Get("https://limited.example", policyDeadline, {}); throw std::runtime_error("Robots 429 allowed"); }
    catch (const RetrieverFailure& error)
    {
        Require(error.Error().status == 429 && policyRequests == 4, "Robots 429 cache outlasted upstream Retry-After");
    }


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
                error.retryAfter == std::chrono::seconds(15) && error.requestsUsed == 1, "HTTP mapping lost error metadata");
    }
    const auto pastRetryDate = std::get<RetrieverError>(MapHttpResponse(
        {429, {{"retry-after", "Wed, 21 Oct 2015 07:28:00 GMT"}}}, false));
    Require(pastRetryDate.retryAfter == std::chrono::seconds(0), "Expired Retry-After date should have no remaining delay");
    const auto invalidRetry = std::get<RetrieverError>(MapHttpResponse({429, {{"retry-after", "invalid"}}}, false));
    Require(!invalidRetry.retryAfter, "Malformed Retry-After was treated as a valid duration");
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
    unsigned calls = 0;
    const std::string narrative = "Mira climbed the orbital stairs while below her the last lights of the city winked out.";
    const auto publicationHtml = "<html><shreddit-post id='t3_abc' author='ExampleAuthor' "
        "permalink='/r/HFY/comments/abc/frontier/' post-title='The Glass Frontier'>"
        "<div slot='text-body'><p>" + narrative + "</p><p>Author note: thank you.</p></div>"
        "<shreddit-comment><p>Outside post body.</p></shreddit-comment></shreddit-post></html>";
    std::string returned = publicationHtml;
    search.retrieve = [&](const RetrieverRequest& outbound) -> RetrieverResult {
        ++calls;
        return RetrieverResponse{200, {{"content-type", "text/html"}}, calls == 1 ? std::string(html) : returned, outbound.url};
    };
    const auto discovered = DiscoverReddit(search, MakeRedditTransport(), analysis, {});
    Require(discovered.hits.size() == 1, "Story fixture did not discover a publication");
    const auto& publication = discovered.hits[0];
    const auto storyModel = [&](const auto& messages, const auto&, const auto&, auto) {
        const auto& input = messages[1]["content"].asString();
        Require(input.find(narrative) != std::string::npos && input.find("Outside post body") == std::string::npos,
            "Story parser did not receive exactly the observed post scope");
        Json::Value response;
        response["content"] = R"({"publicationId":"abc","classification":"story","workMatch":true,"confidence":"certain","evidence":[1]})";
        return response;
    };
    const auto verified = VerifyDiscoveredRedditStory(search, publication, storyModel, {});
    const auto& story = std::get<StoryVerification>(verified);
    Require(story.classification == StoryClassification::Story && story.narrativeBytes == narrative.size() &&
        story.evidence == std::vector<unsigned>{1} && calls == 2, "Actual publication evidence did not verify");
    SearchRequest devvit = search;
    devvit.accessMethod = "devvit";
    devvit.author = "ExampleAuthor";
    devvit.matchMode = "exact";
    devvit.publishedAfter = 99;
    devvit.publishedBefore = 101;
    devvit.devvit = {"https://scriptoriumbot-fixture-external.devvit.net", "devvit_at_fixture"};
    unsigned companionCalls{};
    devvit.retrieve = [&](const RetrieverRequest& outbound) -> RetrieverResult {
        ++companionCalls;
        Require(outbound.method == "POST" && outbound.maxRequests == 1 &&
            outbound.url.starts_with(devvit.devvit.endpoint + "/external/v1/") &&
            std::ranges::find(outbound.headers, std::pair<std::string, std::string>{"Authorization", "Bearer devvit_at_fixture"}) != outbound.headers.end(),
            "Devvit request did not use scoped HTTPS bearer contract");
        Json::Value input;
        Require(Json::Reader().parse(outbound.body, input, false), "Invalid Devvit request body");
        Json::Value post;
        Require(Json::Reader().parse(R"({"id":"abc","subreddit":"HFY","title":"The Glass Frontier","author":"ExampleAuthor","permalink":"https://www.reddit.com/r/HFY/comments/abc/frontier/","createdUtc":100,"flair":"Story"})", post, false), "Invalid fixture");
        Json::Value reply;
        reply["version"] = 1; reply["count"] = 1; reply["partial"] = false;
        if (outbound.url.ends_with("/search"))
        {
            Require(input["query"] == devvit.query && input["subreddit"] == "HFY" && input["limit"] == 25 &&
                input["author"] == "ExampleAuthor" && input["matchMode"] == "exact" && input["publishedAfter"] == 99 &&
                input["publishedBefore"] == 101, "Devvit query scope changed");
            post["quality"] = "exact"; post["relevance"] = 100; post["strategies"].append("author_listing");
            reply["partial"] = true; reply["posts"].append(post); reply["cursor"] = Json::Value{};
        }
        else
        {
            Require(outbound.url.ends_with("/post") && input["id"] == "t3_abc" && input["search"]["subreddit"] == "HFY", "Devvit post scope changed");
            post["body"] = narrative + "\n\nAuthor note: thank you.";
            post["links"] = Json::Value(Json::arrayValue);
            reply["post"] = post;
        }
        return RetrieverResponse{200, {}, CompactJson(reply), outbound.url};
    };
    const auto devvitPage = DiscoverReddit(devvit, MakeRedditTransport(), [&](const auto& messages, const auto& tools, const auto& schema, auto deadline) {
        const auto prompt = messages[1]["content"].asString();
        Require(prompt.find("author_listing") != std::string::npos && prompt.find("matchQuality") != std::string::npos,
            "Devvit match provenance was not available to inference");
        return analysis(messages, tools, schema, deadline);
    }, {});
    Require(devvitPage.hits.size() == 1 && !devvitPage.warning.empty() && devvitPage.hits[0].canonicalUrl.ends_with("/frontier/"), "Devvit metadata did not reach fake inference");
    const auto devvitStory = VerifyDiscoveredRedditStory(devvit, devvitPage.hits[0], storyModel, {});
    Require(std::get<StoryVerification>(devvitStory).classification == StoryClassification::Story &&
        std::get<StoryVerification>(devvitStory).narrativeBytes == narrative.size() && companionCalls == 2, "Devvit publication evidence did not verify");
    devvit.retrieve = [](const RetrieverRequest&) -> RetrieverResult { return RetrieverError{RetrievalCode::RateLimited, "Fixture rate limit", 429}; };
    Require(std::get<RetrieverError>(VerifyDiscoveredRedditStory(devvit, devvitPage.hits[0], storyModel, {})).code == RetrievalCode::RateLimited,
        "Devvit typed rate limit was discarded");
    auto offline = devvit;
    offline.accessMethod = "offline";
    offline.retrieve = [](const RetrieverRequest&) -> RetrieverResult { throw std::logic_error("Offline source performed a network request"); };
    Reject([&]{ MakeRedditTransport()(offline, AnalysisClock::now() + std::chrono::seconds(10), {}); }, "Offline accepted live retrieval");
    for (const auto* verdict : {
        R"({"publicationId":"abc","classification":"story","workMatch":true,"confidence":"certain","evidence":[99]})",
        R"({"publicationId":"other","classification":"story","workMatch":true,"confidence":"certain","evidence":[1]})",
        R"({"publicationId":"abc","classification":"story","workMatch":true,"confidence":"uncertain","evidence":[1]})",
        R"({"publicationId":"abc","classification":"story","workMatch":true,"confidence":"certain","evidence":[]})"})
    {
        const auto classification = VerifyDiscoveredRedditStory(search, publication, [verdict](const auto&, const auto&, const auto&, auto) {
            Json::Value response;
            response["content"] = verdict;
            return response;
        }, {});
        Require(std::get<StoryVerification>(classification).classification == StoryClassification::Uncertain,
            "Uncertain or fabricated narrative evidence was accepted");
    }
    returned = "<html><shreddit-post id='t3_abc' author='ExampleAuthor' permalink='/r/HFY/comments/abc/' "
        "post-title='The Glass Frontier'><div slot='text-body'><p>Does anyone recommend this story?</p></div>"
        "</shreddit-post></html>";
    const auto discussion = VerifyDiscoveredRedditStory(search, publication, [](const auto&, const auto&, const auto&, auto) {
        Json::Value response;
        response["content"] = R"({"publicationId":"abc","classification":"not_story","workMatch":true,"confidence":"certain","evidence":[]})";
        return response;
    }, {});
    Require(std::get<StoryVerification>(discussion).classification == StoryClassification::NotStory &&
        std::get<StoryVerification>(discussion).narrativeBytes == 0, "Discussion was accepted as narrative");
    returned = "<html><title>The Glass Frontier</title><p>Recommendation only</p></html>";
    Require(std::get<StoryVerification>(VerifyDiscoveredRedditStory(search, publication, storyModel, {})).classification ==
        StoryClassification::Uncertain, "Title and surrounding discussion counted as post evidence");
    returned = "<html><title>Reddit</title><form hidden><input name='solution'><input name='js_challenge'>"
        "<input name='jsc_token'></form></html>";
    Require(std::get<RetrieverError>(VerifyDiscoveredRedditStory(search, publication, storyModel, {})).code ==
        RetrievalCode::VerificationRequired, "Verification interstitial was interpreted as a story");
    returned = publicationHtml + returned;
    Require(std::get<RetrieverError>(VerifyDiscoveredRedditStory(search, publication, storyModel, {})).code ==
        RetrievalCode::VerificationRequired, "Verification form mixed with post markup was accepted");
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
    catch (const RetrieverFailure& error)
    {
        Require(error.Error().code == RetrievalCode::VerificationRequired, "Verification was not typed");
        const std::string message = error.what();
        Require(message.find("verification page") != std::string::npos &&
                message.find("Verify you are human") != std::string::npos &&
                message.find("HTTP=200") != std::string::npos &&
                message.find("content-type=text/html") != std::string::npos &&
                message.find("private body fixture") == std::string::npos,
                "Reddit retrieval diagnostics lost response metadata or exposed the body");
    }

    const std::string challenge = "<html><head><title>Reddit</title></head><body><img alt='loading logo'>"
        "<form hidden><input name='solution' value='synthetic'><input name='js_challenge' value='synthetic'>"
        "<input name='jsc_token' value='synthetic'></form><script>/* inert */</script></body></html>";
    try
    {
        (void)ParseRedditWeb(challenge);
        throw std::logic_error("Expected verification fixture failure");
    }
    catch (const RetrieverFailure& error)
    {
        Require(error.Error().code == RetrievalCode::VerificationRequired, "Generic-title challenge was not classified");
        Require(std::string(error.what()).find("synthetic") == std::string::npos,
            "Challenge token escaped diagnostic");
    }
    const std::string unrelatedForm = std::string(html).replace(std::string(html).find("</body>"), 0,
        "<form><input name='solution'></form>");
    Require(ParseRedditWeb(unrelatedForm).size() == 1, "Unrelated form obscured valid results");
    Require(ParseRedditWeb("<html><head><title>Reddit</title></head><body><form><input name='solution'></form>"
        "<div data-testid='search-no-results'></div></body></html>").empty(), "Unrelated form was treated as verification");
    Require(RetrievalCodeName(RetrievalCode::JavaScriptRequired) == "javascript_required" &&
        RetrievalCodeName(RetrievalCode::VerificationRequired) == "verification_required", "Error serialization changed");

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
            else if (std::string_view(argv[1]) == "chromium") Loopback(false, true);
            else if (std::string_view(argv[1]) == "chromium-public-smoke")
            {
                Scriptorium::RetrieverRequest request;
                request.url = "https://example.com/";
                request.deadline = std::chrono::steady_clock::now() + std::chrono::seconds(12);
                const auto result = Scriptorium::MakeRetriever("chromium")(request);
                if (const auto* error = std::get_if<Scriptorium::RetrieverError>(&result))
                    throw std::runtime_error(error->message);
                const auto& reply = std::get<Scriptorium::RetrieverResponse>(result);
                Require(reply.status == 200 && reply.renderedHtml && !reply.renderedHtml->empty(),
                    "Public HTTPS response did not render.");
                spdlog::info("Public HTTPS page rendered with status {}.", reply.status);
            }
            else Loopback(std::string_view(argv[1]) == "impersonate");
        }
        else Scriptorium::Tests::Run(); return EXIT_SUCCESS; }
    catch (const std::exception& error) { spdlog::error("{}", error.what()); return EXIT_FAILURE; }
}
