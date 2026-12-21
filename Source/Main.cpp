#include <drogon/drogon.h>
#include <spdlog/spdlog.h>
#include <trantor/utils/Logger.h>

#include "Configuration.h"
#include "Persistence/ContentStore/FilesystemContentStore.h"
#include "Persistence/DatabaseService.h"
#include "Server/SourceSettingsController.h"
#include "Server/SearchController.h"
#include "Server/InteractionController.h"
#include "Providers/RoyalRoad/RoyalRoadSearch.h"
#include "Providers/Reddit/RedditDiscovery.h"
#include "Retrieval/Retriever.h"
#include "Server/InferenceSettingsController.h"

#include <cstdlib>
#include <cstdint>
#include <functional>
#include <filesystem>
#include <stdexcept>
#include <string>
#include <string_view>

namespace Scriptorium {
namespace {
namespace fs = std::filesystem;

// Drogon creates upload-cache directories during startup even when no upload
// endpoint exists. Keep them private and away from the static root.
class TemporaryDirectory {
public:
    explicit TemporaryDirectory(const fs::path& cache)
    {
        auto pattern = (cache / "scriptorium-XXXXXX").string();
        if (!::mkdtemp(pattern.data()))
            throw std::runtime_error("Cannot create Drogon temporary directory");
        path_ = pattern;
    }

    ~TemporaryDirectory()
    {
        std::error_code error;
        fs::remove_all(path_, error);
    }

    TemporaryDirectory(const TemporaryDirectory&) = delete;
    TemporaryDirectory& operator=(const TemporaryDirectory&) = delete;

    const fs::path& Path() const { return path_; }

private:
    fs::path path_;
};

bool IsApi(std::string_view path)
{
    return path == "/api" || path.starts_with("/api/");
}

bool IsFrontendRoute(std::string_view path)
{
    // Only registered frontend routes (including trailing slashes) receive the SPA.
    // Missing files, including extensionless assets, must remain 404s.
    if (path.size() > 1 && path.ends_with('/'))
        path.remove_suffix(1);
    return path == "/" || path == "/library" || path == "/activity" || path == "/settings" ||
           path == "/settings/sources" || path == "/settings/inference" || path == "/settings/retrievers";
}

drogon::HttpResponsePtr Error(drogon::HttpStatusCode status, bool api)
{
    auto response = drogon::HttpResponse::newHttpResponse();
    if (api)
    {
        Json::Value body;
        body["error"] = status == drogon::k405MethodNotAllowed ? "Method not allowed" : "Not found";
        response = drogon::HttpResponse::newHttpJsonResponse(body);
    }
    else
    {
        response->setContentTypeCode(drogon::CT_TEXT_PLAIN);
        response->setBody("Not found");
    }
    response->setStatusCode(status);
    return response;
}

} // namespace

int Run(int argc, char** argv)
{
    const auto shareDirectory = ApplicationShareDirectory(argv[0]);
    const auto configFile = SelectConfigurationFile(argc, argv, shareDirectory);
    const auto config = ApplicationConfiguration::Load(configFile, shareDirectory / "web");
    const auto& host = config.server.host;
    const auto port = config.server.port;
    const auto& webRoot = config.server.webRoot;
    spdlog::info("Loaded configuration {}", configFile.string());
    const auto index = webRoot / "index.html";
    const bool hasFrontend = fs::is_regular_file(index) && fs::is_directory(webRoot / "assets");
    if (!hasFrontend)
    {
#ifdef SCRIPTORIUM_REQUIRE_WEB
        throw std::runtime_error("Production frontend missing at " + webRoot.string() +
                                 "; build/install the web target or set SCRIPTORIUM_WEB_ROOT");
#else
        spdlog::warn("Frontend assets missing at {}; serving API only (use Vite for development).", webRoot.string());
#endif
    }

    InitializeStorageDirectories(config);
    FilesystemContentStore contentStore(config.contentStore.path);
    TemporaryDirectory temporaryDirectory(config.cachePath);
    DatabaseService database(config.database.path);
    const SourceSettingsController sourceSettings(database.Client());
    const SearchController search(database.Client(), {{"royalroad", MakeRoyalRoadSearch()},
        {"reddit", MakeRedditDiscovery(database.Client())}});
    const InferenceSettingsController inferenceSettings(database.Client());
    spdlog::info("Filesystem content store: {}; cache: {}", config.contentStore.path.string(), config.cachePath.string());
    auto& app = drogon::app();
    app.setUploadPath(temporaryDirectory.Path().string());
    app.addListener(host, port);

    app.registerHandler("/api/v1/health",
        [](const drogon::HttpRequestPtr&, std::function<void(const drogon::HttpResponsePtr&)>&& callback)
        {
            Json::Value body;
            body["status"] = "ok";
            body["service"] = "scriptorium";
            auto response = drogon::HttpResponse::newHttpJsonResponse(body);
            response->addHeader("Cache-Control", "no-store");
            callback(response);
        }, {drogon::Get});

    // Reserve the entire API namespace before Drogon can attempt static serving.
    // When running API-only, prevent its default document root from serving files.
    app.registerPreRoutingAdvice(
        [hasFrontend, &sourceSettings, &inferenceSettings, &search](const drogon::HttpRequestPtr& request,
                      drogon::AdviceCallback&& respond, drogon::AdviceChainCallback&& next)
        {
            const auto& path = request->path();
            if (IsApi(path))
            {
                if (path == "/api/v1/retrievers")
                {
                    if (request->method() != drogon::Get) return respond(Error(drogon::k405MethodNotAllowed, true));
                    Json::Value entries(Json::arrayValue);
                    for (const auto& descriptor : Retrievers())
                    {
                        Json::Value item;
                        item["id"] = std::string(descriptor.id);
                        item["name"] = std::string(descriptor.name);
                        item["available"] = descriptor.available;
                        item["http"] = descriptor.http;
                        item["category"] = std::string(descriptor.category);
                        item["javascript"] = descriptor.javascript;
                        item["renderedDom"] = descriptor.renderedDom;
                        item["pageReadiness"] = descriptor.pageReadiness;
                        item["sessions"] = descriptor.sessions;
                        entries.append(std::move(item));
                    }
                    return respond(drogon::HttpResponse::newHttpJsonResponse(entries));
                }
                if (sourceSettings.Handle(request, respond)) return;
                if (HandleInteraction(request, respond)) return;
                if (path == "/api/v1/search" || path.starts_with("/api/v1/search/")) return search.Handle(request, respond);
                if (path == "/api/v1/settings/inference") return inferenceSettings.Handle(request, respond);
                if (path != "/api/v1/health")
                    return respond(Error(drogon::k404NotFound, true));
                if (request->method() != drogon::Get)
                {
                    auto response = Error(drogon::k405MethodNotAllowed, true);
                    response->addHeader("Allow", "GET");
                    return respond(response);
                }
            }
            else if (!hasFrontend)
                return respond(Error(drogon::k404NotFound, false));
            next();
        });

    if (hasFrontend)
    {
        app.setDocumentRoot(webRoot.string());
        app.setFileTypes({"html", "js", "css", "svg", "png", "ico", "woff", "woff2", "json"});
        app.setDefaultHandler(
            [index](const drogon::HttpRequestPtr& request,
                    std::function<void(const drogon::HttpResponsePtr&)>&& callback)
            {
                if ((request->method() == drogon::Get || request->method() == drogon::Head) &&
                    IsFrontendRoute(request->path()))
                {
                    auto response = drogon::HttpResponse::newFileResponse(index.string());
                    response->addHeader("Cache-Control", "no-cache");
                    callback(response);
                }
                else
                    callback(Error(drogon::k404NotFound, IsApi(request->path())));
            });
    }

    app.registerBeginningAdvice([host, port] {
        spdlog::info("Scriptorium listening on {}:{}", host, port);
    });
    app.run();
    return EXIT_SUCCESS;
}
} // namespace Scriptorium

int main(int argc, char** argv)
{
    spdlog::set_level(spdlog::level::info);
    spdlog::flush_on(spdlog::level::err);
    trantor::Logger::enableSpdLog(spdlog::default_logger());
    trantor::Logger::setLogLevel(trantor::Logger::kInfo);
    try
    {
        return Scriptorium::Run(argc, argv);
    }
    catch (const std::exception& error)
    {
        spdlog::error("Scriptorium: {}", error.what());
        return EXIT_FAILURE;
    }
}
