#include "ChromiumRuntime.hpp"
#include "ChromiumClient.hpp"
#include "ChromiumNetwork.hpp"

#include "include/cef_app.h"
#include "Retrieval/RetrieverWire.h"
#include "Retrieval/RetrievalProcessLogging.h"
#include "Retrieval/PageReadinessWire.h"
#include <iostream>
#include <unistd.h>
#include <linux/capability.h>
#include <sys/syscall.h>

namespace {
class ChromiumApp final : public CefApp
{
public:
    unsigned proxyPort{};
    void OnBeforeCommandLineProcessing(const CefString&, CefRefPtr<CefCommandLine> command) override
    {
        command->AppendSwitch("disable-gpu");
        if (proxyPort)
        {
            command->AppendSwitchWithValue("proxy-server", "http://127.0.0.1:" + std::to_string(proxyPort));
            command->AppendSwitchWithValue("proxy-bypass-list", "<-loopback>");
        }
        command->AppendSwitch("disable-quic");
        command->AppendSwitch("disable-extensions");
        command->AppendSwitch("disable-background-networking");
        command->AppendSwitch("disable-setuid-sandbox");
        command->AppendSwitch("disable-dev-shm-usage");
        command->AppendSwitchWithValue("ozone-platform", "headless");
    }
    IMPLEMENT_REFCOUNTING(ChromiumApp);
};
}

int RunChromium(int argc, char** argv)
{
    CefMainArgs arguments(argc, argv);
    CefRefPtr<ChromiumApp> app = new ChromiumApp;
    const auto child = CefExecuteProcess(arguments, app, nullptr);
    if (child >= 0) return child;
    if (argc != 2 || geteuid() == 0) return 1;
    Scriptorium::ConfigureRetrievalProcessLogging();

    std::string html;
    char buffer[8192];
    while (std::cin.read(buffer, sizeof(buffer)) || std::cin.gcount())
    {
        html.append(buffer, std::cin.gcount());
        if (html.size() > 34 * 1024 * 1024) return 1;
    }
    Json::Value message;
    if (!Json::Reader().parse(html, message, false)) return 1;
    auto request = Scriptorium::DecodeRequest(message);
    auto readiness = Scriptorium::DecodePageReadiness(message["readiness"]);
    if (!readiness) return 1;
    Scriptorium::BrowserNetwork::LocalProxy proxy(std::filesystem::path(argv[1]) / "network.sock");
    if (!proxy.Port()) return 1;
    __user_cap_header_struct capability{_LINUX_CAPABILITY_VERSION_3, 0};
    __user_cap_data_struct cleared[2]{};
    if (syscall(SYS_capset, &capability, cleared) != 0) return 1;
    app->proxyPort = proxy.Port();
    const auto address = request.url;
    CefSettings settings;
    settings.windowless_rendering_enabled = true;
    settings.log_severity = LOGSEVERITY_ERROR;
    CefString(&settings.log_file) = std::string(argv[1]) + "/cef.log";
    CefString(&settings.root_cache_path) = argv[1];
    if (request.documentOnly)
        for (const auto& [name, value] : request.headers)
            if (name == "User-Agent") CefString(&settings.user_agent) = value;
    if (!CefInitialize(arguments, settings, app, nullptr)) return 1;

    CefRefPtr<ChromiumClient> client = new ChromiumClient(std::move(request), argv[1], std::move(*readiness), message["inspectDocument"].asBool());
    CefWindowInfo window;
    window.SetAsWindowless(0);
    CefBrowserSettings browserSettings;
    if (request.documentOnly) browserSettings.javascript = STATE_DISABLED;
    auto browser = CefBrowserHost::CreateBrowserSync(window, client, address, browserSettings, nullptr, nullptr);
    if (browser) CefRunMessageLoop();
    const bool succeeded = client->Succeeded();
    browser = nullptr;
    client = nullptr;
    CefShutdown();
    return succeeded ? 0 : 1;
}
