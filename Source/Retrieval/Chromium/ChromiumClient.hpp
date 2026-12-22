#pragma once

#include "include/cef_client.h"
#include "include/cef_resource_request_handler.h"
#include "Retrieval/Retriever.h"
#include "Retrieval/PageReadiness.h"
#include <filesystem>
#include <mutex>
#include <atomic>
#include <unordered_set>
#include "include/cef_render_handler.h"
#include "include/cef_request_handler.h"

class ChromiumClient final : public CefClient, public CefRenderHandler,
    public CefLifeSpanHandler, public CefLoadHandler, public CefRequestHandler, public CefResourceRequestHandler
{
public:
    ChromiumClient(Scriptorium::RetrieverRequest request, std::filesystem::path profile, Scriptorium::PageReadinessPolicy policy, bool inspect);
    CefRefPtr<CefResourceRequestHandler> GetResourceRequestHandler(CefRefPtr<CefBrowser>, CefRefPtr<CefFrame>,
        CefRefPtr<CefRequest>, bool, bool, const CefString&, bool& disableDefault) override;
    ReturnValue OnBeforeResourceLoad(CefRefPtr<CefBrowser>, CefRefPtr<CefFrame>, CefRefPtr<CefRequest>, CefRefPtr<CefCallback>) override;
    void OnResourceRedirect(CefRefPtr<CefBrowser>, CefRefPtr<CefFrame>, CefRefPtr<CefRequest>,
        CefRefPtr<CefResponse>, CefString& newUrl) override;
    bool OnResourceResponse(CefRefPtr<CefBrowser>, CefRefPtr<CefFrame>, CefRefPtr<CefRequest>,
        CefRefPtr<CefResponse>) override;
    CefRefPtr<CefResponseFilter> GetResourceResponseFilter(CefRefPtr<CefBrowser>, CefRefPtr<CefFrame>,
        CefRefPtr<CefRequest>, CefRefPtr<CefResponse>) override;
    void OnResourceLoadComplete(CefRefPtr<CefBrowser>, CefRefPtr<CefFrame>, CefRefPtr<CefRequest>,
        CefRefPtr<CefResponse>, URLRequestStatus, int64_t) override;
    void OnLoadError(CefRefPtr<CefBrowser>, CefRefPtr<CefFrame>, ErrorCode, const CefString&, const CefString&) override;
    CefRefPtr<CefRenderHandler> GetRenderHandler() override { return this; }
    CefRefPtr<CefLifeSpanHandler> GetLifeSpanHandler() override { return this; }
    CefRefPtr<CefLoadHandler> GetLoadHandler() override { return this; }
    CefRefPtr<CefRequestHandler> GetRequestHandler() override { return this; }
    void GetViewRect(CefRefPtr<CefBrowser>, CefRect& rect) override;
    void OnPaint(CefRefPtr<CefBrowser>, PaintElementType, const RectList&, const void*, int, int) override;
    bool OnBeforeBrowse(CefRefPtr<CefBrowser>, CefRefPtr<CefFrame>, CefRefPtr<CefRequest>, bool, bool) override;
    bool OnBeforePopup(CefRefPtr<CefBrowser>, CefRefPtr<CefFrame>, int, const CefString&, const CefString&,
        CefLifeSpanHandler::WindowOpenDisposition, bool, const CefPopupFeatures&, CefWindowInfo&, CefRefPtr<CefClient>&,
        CefBrowserSettings&, CefRefPtr<CefDictionaryValue>&, bool*) override { return true; }
    void OnLoadStart(CefRefPtr<CefBrowser>, CefRefPtr<CefFrame>, TransitionType) override;
    void OnDocumentAvailableInMainFrame(CefRefPtr<CefBrowser>) override;
    void OnLoadEnd(CefRefPtr<CefBrowser>, CefRefPtr<CefFrame>, int) override;
    void OnBeforeClose(CefRefPtr<CefBrowser>) override;
    void OnAfterCreated(CefRefPtr<CefBrowser>) override;
    bool Succeeded() const { return succeeded_; }

private:
    Scriptorium::RetrieverRequest request_;
    Scriptorium::RetrieverResponse document_;
    std::string origin_;
    bool inspect_{};
    std::atomic_uint requests_{};
    std::atomic_size_t bytes_{};
    std::optional<Scriptorium::RetrieverError> error_;
    std::mutex responseMutex_;
    void PublishDocument(const Scriptorium::RetrieverResult& result);
    void Fail(Scriptorium::RetrieverError error);
    std::filesystem::path profile_;
    void CaptureWhenReady(CefRefPtr<CefBrowser> browser, std::uint64_t generation);

    std::atomic_uint pending_{};
    std::unordered_set<uint64_t> activeRequests_;
    std::atomic_uint resourceRevision_{};
    unsigned observedRevision_{};
    std::optional<Scriptorium::RetrieverError> InspectSnapshot(const std::string& markup);
    std::mutex snapshotMutex_;
    void ObserveMarkup(CefRefPtr<CefBrowser>, std::uint64_t, std::string, std::unordered_set<std::string>,
        std::optional<Scriptorium::RetrieverError>);
    std::vector<std::string> selectors_;
    Scriptorium::PageReadinessTracker readiness_;
    void PollInput(CefRefPtr<CefBrowser>);
    std::chrono::steady_clock::time_point InteractionDeadline() const;
    std::chrono::steady_clock::time_point lastFrame_{};
    bool closing_{};
    bool captureScheduled_{};
    bool succeeded_{};
    IMPLEMENT_REFCOUNTING(ChromiumClient);
};
