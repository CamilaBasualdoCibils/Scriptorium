#include "ChromiumClient.hpp"
#include "ChromiumNetwork.hpp"
#include "include/cef_response_filter.h"

#include "include/cef_app.h"
#include "include/wrapper/cef_closure_task.h"
#include "include/base/cef_bind.h"
#include "include/base/cef_callback.h"
#include <iostream>
#include <fstream>
#include <thread>
#include <cstring>
#include "Retrieval/RetrieverWire.h"
#include "Retrieval/RetrievalLogging.h"
#include <spdlog/spdlog.h>
#include "Retrieval/PageReadinessWire.h"
#include <libxml/HTMLparser.h>
#include <libxml/xpath.h>
#include "include/cef_resource_handler.h"

namespace {
class Capture final : public CefStringVisitor
{
public:
    explicit Capture(base::OnceCallback<void(const CefString&)> callback) : callback_(std::move(callback)) {}
    void Visit(const CefString& value) override { std::move(callback_).Run(value); }
private:
    base::OnceCallback<void(const CefString&)> callback_;
    IMPLEMENT_REFCOUNTING(Capture);
};
}

namespace {
class NativeResponseFilter final : public CefResponseFilter {
public:
    using Observe = std::function<bool(std::string_view)>;
    explicit NativeResponseFilter(Observe observer, std::function<bool()> approve = {})
        : observe_(std::move(observer)), approve_(std::move(approve)) {}
    bool InitFilter() override { return true; }
    FilterStatus Filter(void* input, size_t size, size_t& read, void* output, size_t capacity, size_t& written) override
    {
        if (approve_)
        {
            read = size;
            written = 0;
            if (size)
            {
                if (!observe_({static_cast<const char*>(input), size})) return RESPONSE_FILTER_ERROR;
                buffer_.append(static_cast<const char*>(input), size);
                return RESPONSE_FILTER_NEED_MORE_DATA;
            }
            if (!approved_)
            {
                if (!approve_()) return RESPONSE_FILTER_ERROR;
                approved_ = true;
            }
            written = std::min(capacity, buffer_.size() - offset_);
            std::memcpy(output, buffer_.data() + offset_, written);
            offset_ += written;
            return offset_ == buffer_.size() ? RESPONSE_FILTER_DONE : RESPONSE_FILTER_NEED_MORE_DATA;
        }
        read = written = std::min(size, capacity);
        if (!read) return RESPONSE_FILTER_DONE;
        if (!observe_({static_cast<const char*>(input), read})) return RESPONSE_FILTER_ERROR;
        std::memcpy(output, input, read);
        return read == size ? RESPONSE_FILTER_DONE : RESPONSE_FILTER_NEED_MORE_DATA;
    }
private:
    Observe observe_;
    std::function<bool()> approve_;
    bool approved_{};
    std::string buffer_;
    std::size_t offset_{};
    IMPLEMENT_REFCOUNTING(NativeResponseFilter);
};
}

namespace {
std::vector<std::string> Selectors(const Scriptorium::PageReadinessPolicy& policy)
{
    std::vector<std::string> result;
    for (const auto& group : policy.groups)
        for (const auto& condition : group.conditions)
            if (!condition.selector.empty()) result.push_back(condition.selector);
    return result;
}

std::unordered_set<std::string> MatchSelectors(const std::string& markup, const std::vector<std::string>& selectors)
{
    std::unordered_set<std::string> matched;
    if (selectors.empty()) return matched;
    const std::unique_ptr<xmlDoc, decltype(&xmlFreeDoc)> document(
        htmlReadMemory(markup.data(), static_cast<int>(markup.size()), nullptr, "UTF-8",
            HTML_PARSE_NONET | HTML_PARSE_NOERROR | HTML_PARSE_NOWARNING), xmlFreeDoc);
    if (!document) return matched;
    const std::unique_ptr<xmlXPathContext, decltype(&xmlXPathFreeContext)> context(
        xmlXPathNewContext(document.get()), xmlXPathFreeContext);
    if (!context) return matched;
    for (const auto& selector : selectors)
    {
        const auto xpath = Scriptorium::SelectorXPath(selector);
        if (!xpath) continue;
        const std::unique_ptr<xmlXPathObject, decltype(&xmlXPathFreeObject)> result(
            xmlXPathEvalExpression(BAD_CAST xpath->c_str(), context.get()), xmlXPathFreeObject);
        if (result && result->nodesetval && result->nodesetval->nodeNr > 0) matched.insert(selector);
    }
    return matched;
}
}

ChromiumClient::ChromiumClient(Scriptorium::RetrieverRequest request, std::filesystem::path profile,
    Scriptorium::PageReadinessPolicy policy, bool inspect)
    : request_(std::move(request)), inspect_(inspect), profile_(std::move(profile)), selectors_(Selectors(policy)), readiness_(std::move(policy))
{
    if (const auto origin = Scriptorium::BrowserNetwork::ParseOrigin(request_.url)) origin_ = origin->Base();
}

void ChromiumClient::PublishDocument(const Scriptorium::RetrieverResult& result)
{
    const auto staged = profile_ / "native-document-staged";
    std::ofstream output(staged, std::ios::binary);
    output << Json::writeString(Json::StreamWriterBuilder{}, Scriptorium::EncodeResult(result));
    output.close();
    std::error_code ignored;
    std::filesystem::rename(staged, profile_ / "document", ignored);
}

void ChromiumClient::Fail(Scriptorium::RetrieverError error)
{
    std::lock_guard lock(responseMutex_);
    if (!error_)
    {
        error.requestsUsed = requests_.load();
        error.responseBytes = bytes_.load();
        error_ = std::move(error);
        PublishDocument(*error_);
    }
}

CefRefPtr<CefResourceRequestHandler> ChromiumClient::GetResourceRequestHandler(CefRefPtr<CefBrowser>,
    CefRefPtr<CefFrame>, CefRefPtr<CefRequest>, bool, bool, const CefString&, bool& disableDefault)
{
    disableDefault = false;
    return this;
}

CefResourceRequestHandler::ReturnValue ChromiumClient::OnBeforeResourceLoad(CefRefPtr<CefBrowser>,
    CefRefPtr<CefFrame>, CefRefPtr<CefRequest> request, CefRefPtr<CefCallback>)
{
    const auto origin = Scriptorium::BrowserNetwork::ParseOrigin(request->GetURL().ToString());
    const bool main = request->GetResourceType() == RT_MAIN_FRAME;
    if (request_.documentOnly && !main) return RV_CANCEL;
    if (request_.documentOnly && request->GetURL().ToString() != request_.url)
    {
        Fail({Scriptorium::RetrievalCode::RedirectDenied, "Browser navigation is outside the approved document."});
        return RV_CANCEL;
    }
    if (request_.documentOnly && requests_.load() != 0)
    {
        Fail({Scriptorium::RetrievalCode::RequestBudgetExceeded, "Browser document request budget exhausted."});
        return RV_CANCEL;
    }
    if (!origin || origin->Base() != origin_ || request->GetMethod() != "GET" || request->GetResourceType() == RT_FAVICON)
    {
        if (main) Fail({Scriptorium::RetrievalCode::AccessDenied, "Browser navigation is outside the allowed scope."});
        return RV_CANCEL;
    }
    if (requests_.load() >= request_.maxRequests)
    {
        if (main) Fail({Scriptorium::RetrievalCode::RequestBudgetExceeded, "Browser request budget exhausted."});
        return RV_CANCEL;
    }
    ++requests_;
    spdlog::log(main ? spdlog::level::info : spdlog::level::trace,
                "Chromium {} {} (request {}/{}, {})", request->GetMethod().ToString(),
                Scriptorium::RetrievalLogUrl(request->GetURL().ToString()), requests_.load(),
                request_.maxRequests, main ? "main document" : "subresource");
    const auto stagedCount = profile_ / "requests-used-staged";
    {
        std::ofstream output(stagedCount);
        output << requests_.load();
    }
    std::error_code countError;
    std::filesystem::rename(stagedCount, profile_ / "requests-used", countError);
    if (activeRequests_.insert(request->GetIdentifier()).second) ++pending_;
    ++resourceRevision_;
    if (main)
    {
        std::lock_guard lock(responseMutex_);
        document_ = {};
        document_.requestsUsed = requests_.load();
        document_.effectiveUrl = request->GetURL().ToString();
        for (const auto& [name, value] : request_.headers)
            if (name == "Accept" || name == "accept") request->SetHeaderByName(name, value, true);
    }
    return RV_CONTINUE;
}

void ChromiumClient::OnResourceRedirect(CefRefPtr<CefBrowser>, CefRefPtr<CefFrame>,
    CefRefPtr<CefRequest> request, CefRefPtr<CefResponse> response, CefString& newUrl)
{
    if (!request_.documentOnly || request->GetResourceType() != RT_MAIN_FRAME) return;
    Scriptorium::RetrieverError error{Scriptorium::RetrievalCode::RequestBudgetExceeded,
        "Document redirect requires parent approval.", response->GetStatus()};
    error.requestsUsed = requests_.load();
    error.redirectTarget = newUrl.ToString();
    Fail(std::move(error));
}

bool ChromiumClient::OnResourceResponse(CefRefPtr<CefBrowser>, CefRefPtr<CefFrame>,
    CefRefPtr<CefRequest> request, CefRefPtr<CefResponse> response)
{
    if (request->GetResourceType() != RT_MAIN_FRAME) return false;
    std::lock_guard lock(responseMutex_);
    document_.effectiveUrl = request->GetURL().ToString();
    document_.status = response->GetStatus();
    document_.requestsUsed = requests_.load();
    document_.headers.clear();
    CefResponse::HeaderMap headers;
    response->GetHeaderMap(headers);
    for (const auto& [name, value] : headers)
    {
        auto key = name.ToString();
        std::ranges::transform(key, key.begin(), [](unsigned char c) { return std::tolower(c); });
        document_.headers.emplace_back(std::move(key), value.ToString());
    }
    if (document_.status >= 400) PublishDocument(document_);
    return false;
}

CefRefPtr<CefResponseFilter> ChromiumClient::GetResourceResponseFilter(CefRefPtr<CefBrowser>, CefRefPtr<CefFrame>,
    CefRefPtr<CefRequest> request, CefRefPtr<CefResponse> response)
{
    const bool main = request->GetResourceType() == RT_MAIN_FRAME;
    const auto id = request->GetURL().ToString();
    CefRefPtr<ChromiumClient> self(this);
    std::function<bool()> approval;
    if (main && inspect_)
    {
        approval = [self] {
            {
                std::lock_guard lock(self->responseMutex_);
                self->PublishDocument(self->document_);
            }
            const auto decision = self->profile_ / "document-approved";
            while (std::chrono::steady_clock::now() < self->InteractionDeadline())
            {
                std::error_code error;
                if (std::filesystem::remove(decision, error)) return true;
                std::this_thread::sleep_for(std::chrono::milliseconds(5));
            }
            return false;
        };
    }
    return new NativeResponseFilter([self, main, id](std::string_view chunk) {
        if (self->bytes_.fetch_add(chunk.size()) + chunk.size() > self->request_.maxBytes)
        {
            self->Fail({Scriptorium::RetrievalCode::ResponseTooLarge, "Native browser response exceeded its byte budget."});
            return false;
        }
        if (main)
        {
            std::lock_guard lock(self->responseMutex_);
            if (self->document_.effectiveUrl == id) self->document_.body.append(chunk);
        }
        return true;
    }, std::move(approval));
}

void ChromiumClient::OnResourceLoadComplete(CefRefPtr<CefBrowser>, CefRefPtr<CefFrame>, CefRefPtr<CefRequest> request,
    CefRefPtr<CefResponse> response, URLRequestStatus status, int64_t)
{
    if (activeRequests_.erase(request->GetIdentifier())) --pending_;
    ++resourceRevision_;
    if (request->GetResourceType() == RT_MAIN_FRAME && status == UR_SUCCESS)
    {
        std::lock_guard lock(responseMutex_);
        if (document_.effectiveUrl == request->GetURL().ToString())
        {
            document_.status = response->GetStatus();
            document_.requestsUsed = requests_;
            if (!inspect_) PublishDocument(document_);
        }
    }
}

void ChromiumClient::OnLoadError(CefRefPtr<CefBrowser>, CefRefPtr<CefFrame> frame, ErrorCode code,
    const CefString&, const CefString&)
{
    if (!frame->IsMain() || code == ERR_ABORTED) return;
    {
        std::lock_guard lock(responseMutex_);
        if (document_.status >= 400) { PublishDocument(document_); return; }
    }
    auto mapped = code == ERR_NAME_NOT_RESOLVED ? Scriptorium::RetrievalCode::DnsFailure :
        code == ERR_CERT_AUTHORITY_INVALID || code == ERR_CERT_COMMON_NAME_INVALID || code == ERR_CERT_DATE_INVALID
            ? Scriptorium::RetrievalCode::TlsFailure : Scriptorium::RetrievalCode::ConnectionFailure;
    Fail({mapped, "Native Chromium navigation failed (" + std::to_string(code) + ")."});
}

void ChromiumClient::GetViewRect(CefRefPtr<CefBrowser>, CefRect& rect)
{
    rect = CefRect(0, 0, 800, 600);
}

bool ChromiumClient::OnBeforeBrowse(CefRefPtr<CefBrowser>, CefRefPtr<CefFrame> frame,
    CefRefPtr<CefRequest> request, bool, bool)
{
    const auto url = request->GetURL().ToString();
    return (request_.documentOnly && url != request_.url) || !frame->IsMain() || request->GetMethod() != "GET" ||
        (request->GetTransitionType() & TT_SOURCE_MASK) == TT_FORM_SUBMIT ||
        (!url.starts_with("https://") && !url.starts_with("http://"));
}

void ChromiumClient::OnLoadStart(CefRefPtr<CefBrowser>, CefRefPtr<CefFrame> frame, TransitionType)
{
    if (!frame->IsMain()) return;
    readiness_.BeginDocument();
    captureScheduled_ = false;
}

void ChromiumClient::OnDocumentAvailableInMainFrame(CefRefPtr<CefBrowser>)
{
    readiness_.DOMContentLoaded(Scriptorium::PageReadinessTracker::Clock::now());
}

void ChromiumClient::OnLoadEnd(CefRefPtr<CefBrowser> browser, CefRefPtr<CefFrame> frame, int)
{
    if (!frame->IsMain() || captureScheduled_) return;
    captureScheduled_ = true;
    readiness_.LoadComplete(Scriptorium::PageReadinessTracker::Clock::now());
    CaptureWhenReady(browser, readiness_.Generation());
}

std::optional<Scriptorium::RetrieverError> ChromiumClient::InspectSnapshot(const std::string& markup)
{
    if (!inspect_) return {};
    std::lock_guard serial(snapshotMutex_);
    Json::Value snapshot;
    {
        std::lock_guard lock(responseMutex_);
        document_.requestsUsed = requests_.load();
        snapshot = Scriptorium::EncodeResult(document_);
    }
    snapshot["renderedHtml"] = markup;
    const auto staged = profile_ / "snapshot-staged";
    const auto inbound = profile_ / "snapshot";
    const auto decision = profile_ / "snapshot-decision";
    const Scriptorium::RetrieverError failure{Scriptorium::RetrievalCode::InvalidResponse, "Browser snapshot classification failed."};
    {
        std::ofstream output(staged, std::ios::binary);
        if (!(output << Json::writeString(Json::StreamWriterBuilder{}, snapshot))) return failure;
    }
    std::error_code error;
    std::filesystem::rename(staged, inbound, error);
    if (error) return failure;
    while (std::chrono::steady_clock::now() < InteractionDeadline())
    {
        if (std::ifstream input(decision, std::ios::binary); input)
        {
            Json::Value message;
            const bool parsed = Json::Reader().parse(input, message, false);
            input.close();
            std::filesystem::remove(decision, error);
            if (!parsed || error) return failure;
            if (message.isNull()) return {};
            if (message["waiting"] == true)
            {
                // A pending classification is not a terminal failure. A
                // deferred snapshot continues until the provider clears it.
                return Scriptorium::RetrieverError{Scriptorium::RetrievalCode::VerificationRequired,
                    "Human interaction pending."};
            }
            try
            {
                auto result = Scriptorium::DecodeResult(message);
                if (auto* denied = std::get_if<Scriptorium::RetrieverError>(&result)) return *denied;
            }
            catch (const std::exception&) {}
            return failure;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    return Scriptorium::RetrieverError{Scriptorium::RetrievalCode::Timeout, "Browser snapshot classification timed out."};
}

void ChromiumClient::CaptureWhenReady(CefRefPtr<CefBrowser> browser, std::uint64_t generation)
{
    if (generation != readiness_.Generation()) return;
    browser->GetMainFrame()->GetSource(new Capture(base::BindOnce(
        [](CefRefPtr<ChromiumClient> owner, CefRefPtr<CefBrowser> current, std::uint64_t document, const CefString& html) {
            if (document != owner->readiness_.Generation()) return;
            if (html.length() > 16 * 1024 * 1024)
            {
                current->GetHost()->CloseBrowser(true);
                return;
            }
            CefPostTask(TID_FILE_USER_VISIBLE, base::BindOnce(
                [](CefRefPtr<ChromiumClient> client, CefRefPtr<CefBrowser> page,
                    std::uint64_t generation, std::string markup) {
                    auto classification = client->InspectSnapshot(markup);
                    auto matched = MatchSelectors(markup, client->selectors_);
                    CefPostTask(TID_UI, base::BindOnce(&ChromiumClient::ObserveMarkup,
                        client, page, generation, std::move(markup), std::move(matched), std::move(classification)));
                }, owner, current, document, html.ToString()));
        }, CefRefPtr<ChromiumClient>(this), browser, generation)));
}

void ChromiumClient::ObserveMarkup(CefRefPtr<CefBrowser> browser, std::uint64_t generation,
    std::string markup, std::unordered_set<std::string> matched,
    std::optional<Scriptorium::RetrieverError> classification)
{
    if (generation != readiness_.Generation()) return;
    const auto revision = resourceRevision_.load();
    const bool networkBusy = pending_.load() || observedRevision_ != revision;
    observedRevision_ = revision;
    const auto matches = [&](std::string_view selector) { return matched.contains(std::string(selector)); };
    if (classification && classification->code == Scriptorium::RetrievalCode::VerificationRequired &&
        std::filesystem::exists(profile_ / "interactive") && classification->message == "Human interaction pending.")
    {
        CefPostDelayedTask(TID_UI, base::BindOnce(&ChromiumClient::CaptureWhenReady,
            CefRefPtr<ChromiumClient>(this), browser, generation), 150);
        return;
    }
    if (classification)
    {
        std::cout << Json::writeString(Json::StreamWriterBuilder{}, Scriptorium::EncodeResult(*classification)) << std::flush;
        succeeded_ = static_cast<bool>(std::cout);
        browser->GetHost()->CloseBrowser(true);
        return;
    }
    if (!readiness_.Observe(generation, markup, networkBusy, Scriptorium::PageReadinessTracker::Clock::now(), matches))
    {
        CefPostDelayedTask(TID_UI, base::BindOnce(&ChromiumClient::CaptureWhenReady,
            CefRefPtr<ChromiumClient>(this), browser, generation), 100);
        return;
    }
    {
        std::lock_guard lock(responseMutex_);
        if (error_) return;
        document_.requestsUsed = requests_.load();
        auto result = Scriptorium::EncodeResult(document_);
        result["renderedHtml"] = std::move(markup);
        std::cout << Json::writeString(Json::StreamWriterBuilder{}, result) << std::flush;
        succeeded_ = static_cast<bool>(std::cout);
    }
    browser->GetHost()->CloseBrowser(true);
}

std::chrono::steady_clock::time_point ChromiumClient::InteractionDeadline() const
{
    std::int64_t ticks{};
    if (std::ifstream input(profile_ / "interaction-deadline"); input >> ticks)
        return std::chrono::steady_clock::time_point(std::chrono::steady_clock::duration(ticks));
    return request_.deadline;
}

void ChromiumClient::OnPaint(CefRefPtr<CefBrowser>, PaintElementType type, const RectList&,
    const void* buffer, int width, int height)
{
    if (type != PET_VIEW || width != 800 || height != 600 || !std::filesystem::exists(profile_ / "interactive")) return;
    const auto now = std::chrono::steady_clock::now();
    if (now - lastFrame_ < std::chrono::milliseconds(150)) return;
    lastFrame_ = now;
    // BMP is a bounded, lossless snapshot of actual CEF offscreen pixels.
    const auto staged = profile_ / "frame-staged";
    std::ofstream output(staged, std::ios::binary);
    const auto write32 = [&](std::uint32_t value) {
        for (unsigned shift = 0; shift < 32; shift += 8) output.put(static_cast<char>(value >> shift));
    };
    output.put('B'); output.put('M'); write32(54 + width * height * 4); write32(0); write32(54);
    write32(40); write32(width); write32(static_cast<std::uint32_t>(-height));
    output.put(1); output.put(0); output.put(32); output.put(0);
    write32(0); write32(width * height * 4);
    write32(0); write32(0); write32(0); write32(0);
    output.write(static_cast<const char*>(buffer), width * height * 4);
    output.close();
    std::error_code ignored;
    std::filesystem::rename(staged, profile_ / "frame.bmp", ignored);
}

void ChromiumClient::OnAfterCreated(CefRefPtr<CefBrowser> browser)
{
    if (std::filesystem::exists(profile_ / "interaction-enabled")) PollInput(browser);
}

void ChromiumClient::PollInput(CefRefPtr<CefBrowser> browser)
{
    if (closing_) return;
    if (std::filesystem::exists(profile_ / "interactive"))
    {
        const auto path = profile_ / "input-event";
        if (std::ifstream file(path); file)
        {
            Json::Value event;
            const bool parsed = Json::Reader().parse(file, event, false);
            file.close();
            std::error_code ignored;
            std::filesystem::remove(path, ignored);
            auto host = browser->GetHost();
            if (parsed)
            {
                host->SetFocus(true);
                const auto kind = event["kind"].asString();
                if (kind == "click" || kind == "scroll")
                {
                    CefMouseEvent mouse;
                    mouse.x = event["x"].asInt();
                    mouse.y = event["y"].asInt();
                    if (kind == "click")
                    {
                        host->SendMouseClickEvent(mouse, MBT_LEFT, false, 1);
                        host->SendMouseClickEvent(mouse, MBT_LEFT, true, 1);
                    }
                    else host->SendMouseWheelEvent(mouse, 0, event["delta"].asInt());
                }
                else if (kind == "key")
                {
                    const auto key = event["key"].asString();
                    if (key.size() == 1 && static_cast<unsigned char>(key[0]) < 128)
                    {
                        CefKeyEvent input;
                        input.type = KEYEVENT_CHAR;
                        input.character = key[0];
                        input.windows_key_code = key[0];
                        host->SendKeyEvent(input);
                    }
                    else
                    {
                        const int code = key == "Enter" ? 13 : key == "Backspace" ? 8 : key == "Tab" ? 9 : 0;
                        if (code)
                        {
                            CefKeyEvent input;
                            input.type = KEYEVENT_RAWKEYDOWN;
                            input.windows_key_code = code;
                            host->SendKeyEvent(input);
                            input.type = KEYEVENT_KEYUP;
                            host->SendKeyEvent(input);
                        }
                    }
                }
            }
        }
        browser->GetHost()->Invalidate(PET_VIEW);
    }
    CefPostDelayedTask(TID_UI, base::BindOnce(&ChromiumClient::PollInput,
        CefRefPtr<ChromiumClient>(this), browser), 100);
}

void ChromiumClient::OnBeforeClose(CefRefPtr<CefBrowser>)
{
    closing_ = true;
    CefQuitMessageLoop();
}
