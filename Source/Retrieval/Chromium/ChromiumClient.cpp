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
    if (!error_) { error_ = std::move(error); PublishDocument(*error_); }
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
    if (!origin || origin->Base() != origin_ || request->GetMethod() != "GET" || request->GetResourceType() == RT_FAVICON)
    {
        if (main) Fail({Scriptorium::RetrievalCode::AccessDenied, "Browser navigation is outside the allowed scope."});
        return RV_CANCEL;
    }
    if (++requests_ > request_.maxRequests)
    {
        if (main) Fail({Scriptorium::RetrievalCode::RequestBudgetExceeded, "Browser request budget exhausted."});
        return RV_CANCEL;
    }
    if (activeRequests_.insert(request->GetIdentifier()).second) ++pending_;
    ++resourceRevision_;
    if (main)
    {
        std::lock_guard lock(responseMutex_);
        document_ = {};
        document_.effectiveUrl = request->GetURL().ToString();
        for (const auto& [name, value] : request_.headers)
            if (name == "Accept" || name == "accept") request->SetHeaderByName(name, value, true);
    }
    return RV_CONTINUE;
}

bool ChromiumClient::OnResourceResponse(CefRefPtr<CefBrowser>, CefRefPtr<CefFrame>,
    CefRefPtr<CefRequest> request, CefRefPtr<CefResponse> response)
{
    if (request->GetResourceType() != RT_MAIN_FRAME) return false;
    std::lock_guard lock(responseMutex_);
    document_.effectiveUrl = request->GetURL().ToString();
    document_.status = response->GetStatus();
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
            while (std::chrono::steady_clock::now() < self->request_.deadline)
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
    return !frame->IsMain() || request->GetMethod() != "GET" ||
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
                    auto matched = MatchSelectors(markup, client->selectors_);
                    CefPostTask(TID_UI, base::BindOnce(&ChromiumClient::ObserveMarkup,
                        client, page, generation, std::move(markup), std::move(matched)));
                }, owner, current, document, html.ToString()));
        }, CefRefPtr<ChromiumClient>(this), browser, generation)));
}

void ChromiumClient::ObserveMarkup(CefRefPtr<CefBrowser> browser, std::uint64_t generation,
    std::string markup, std::unordered_set<std::string> matched)
{
    if (generation != readiness_.Generation()) return;
    const auto revision = resourceRevision_.load();
    const bool networkBusy = pending_.load() || observedRevision_ != revision;
    observedRevision_ = revision;
    if (!readiness_.Observe(generation, markup, networkBusy, Scriptorium::PageReadinessTracker::Clock::now(),
        [&](std::string_view selector) { return matched.contains(std::string(selector)); }))
    {
        CefPostDelayedTask(TID_UI, base::BindOnce(&ChromiumClient::CaptureWhenReady,
            CefRefPtr<ChromiumClient>(this), browser, generation), 100);
        return;
    }
    {
        std::lock_guard lock(responseMutex_);
        if (error_) return;
        auto result = Scriptorium::EncodeResult(document_);
        result["renderedHtml"] = std::move(markup);
        std::cout << Json::writeString(Json::StreamWriterBuilder{}, result) << std::flush;
        succeeded_ = static_cast<bool>(std::cout);
    }
    browser->GetHost()->CloseBrowser(true);
}

void ChromiumClient::OnBeforeClose(CefRefPtr<CefBrowser>)
{
    CefQuitMessageLoop();
}
