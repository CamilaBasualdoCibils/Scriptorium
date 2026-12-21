#include "RedditDiscovery.h"
#include "RedditSearch.h"
#include "Inference/OllamaSearch.h"
#include "Persistence/InferenceSettingsRepository.h"

#include <spdlog/spdlog.h>
#include <algorithm>
#include <condition_variable>
#include <mutex>
#include <thread>

namespace Scriptorium {
namespace {

class RedditWorker {
public:
    RedditWorker() : worker_([this](std::stop_token stop) { Run(stop); }) {}

    bool Submit(std::function<void(std::stop_token)> job)
    {
        std::lock_guard lock(mutex_);
        if (busy_) return false;
        busy_ = true;
        job_ = std::move(job);
        ready_.notify_one();
        return true;
    }

    RedditTransport transport = MakeRedditTransport();

private:
    void Run(std::stop_token stop)
    {
        while (!stop.stop_requested())
        {
            std::unique_lock lock(mutex_);
            if (!ready_.wait(lock, stop, [this] { return static_cast<bool>(job_); })) return;
            auto job = std::move(job_);
            job_ = {};
            lock.unlock();
            job(stop);
            lock.lock();
            busy_ = false;
        }
    }

    std::mutex mutex_;
    std::condition_variable_any ready_;
    std::function<void(std::stop_token)> job_;
    bool busy_{};
    std::jthread worker_;
};

} // namespace

ProviderSearchOperation MakeRedditDiscovery(drogon::orm::DbClient& client)
{
    auto worker = std::make_shared<RedditWorker>();
    auto inferenceWorker = std::make_shared<RedditWorker>();
    return [settings = InferenceSettingsRepository(client), worker, inferenceWorker](const SearchRequest& request, ProviderSearchCompletion complete) {
        if (request.accessMethod == "offline" || request.accessMethod == "public_web")
            return complete(ProviderSearchPage{{}, false, "Reddit is offline; configure an approved access mode.", true}, {});
        if (request.accessMethod != "devvit" && !RedditAccessConfigured(request.accessMethod))
            return complete(ProviderSearchPage{{}, false, "Reddit Official API credentials are not configured.", true}, {});
        settings.Get(
            [worker, inferenceWorker, request, complete](const drogon::orm::Result& rows) {
                Json::Value providers;
                Json::Reader reader;
                std::string reason;
                if (rows.empty() || !reader.parse(rows[0]["providers"].as<std::string>(), providers, false))
                    return complete(std::nullopt, "Could not read inference settings.");
                auto model = ResolveSearchModel(providers, reason);
                if (!model) return complete(ProviderSearchPage{{}, false, std::move(reason), true}, {});
                auto* executor = worker.get();
                if (!worker->Submit([executor, inferenceWorker, request, complete, model = std::move(*model)](std::stop_token stop) {
                    std::stop_source cancellation;
                    auto cancel = [&] { cancellation.request_stop(); };
                    const std::stop_callback shutdown(stop, cancel);
                    const std::stop_callback disconnected(request.cancellation, cancel);
                    const auto token = cancellation.get_token();
                    try
                    {
                        AnalysisLimits limits;
                        limits.timeout = std::chrono::seconds(std::min(120u, model.timeoutSeconds));
                        const auto started = AnalysisClock::now();
                        if (!IsOllamaSearchModelReady(model, token))
                            return complete(ProviderSearchPage{{}, false,
                                "The local Ollama model is unavailable or does not support tools.", true}, {});
                        auto scoped = request;
                        std::chrono::milliseconds humanWait{};
                        scoped.onHumanWait = [&](auto duration) { humanWait += duration; };
                        auto posts = executor->transport(scoped, started + limits.timeout, token);
                        limits.timeout -= std::chrono::ceil<std::chrono::seconds>(
                            AnalysisClock::now() - started - humanWait);
                        if (token.stop_requested()) return complete(std::nullopt, "Reddit search cancelled.");
                        if (!inferenceWorker->Submit([request, complete, model, limits, posts = std::move(posts)](std::stop_token inferenceStop) {
                            std::stop_source cancellation;
                            const auto cancelInference = [&] { cancellation.request_stop(); };
                            const std::stop_callback shutdownInference(inferenceStop, cancelInference);
                            const std::stop_callback disconnectedInference(request.cancellation, cancelInference);
                            const auto token = cancellation.get_token();
                            try
                            {
                                auto transport = [&posts](const SearchRequest&, AnalysisDeadline, std::stop_token) { return posts; };
                                complete(DiscoverReddit(request, transport, MakeOllamaAnalysisModel(model, token), limits, token), {});
                            }
                            catch (const std::exception&)
                            {
                                complete(std::nullopt, "Reddit analysis failed.");
                            }
                        })) complete(std::nullopt, "A Reddit analysis is already running. Try again shortly.");
                        return;
                    }
                    catch (const RetrieverFailure& error)
                    {
                        spdlog::warn("Reddit discovery failed ({}): {}", RetrievalCodeName(error.Error().code), error.what());
                        ProviderSearchPage failure;
                        failure.warning = error.what();
                        failure.errorCode = RetrievalCodeName(error.Error().code);
                        return complete(std::move(failure), {});
                    }
                    catch (const std::exception& error)
                    {
                        spdlog::warn("Reddit discovery failed: {}", error.what());
                        return complete(std::nullopt, error.what());
                    }
                })) complete(std::nullopt, "A Reddit search is already running. Try again shortly.");
            },
            [complete](const drogon::orm::DrogonDbException&) {
                complete(std::nullopt, "Could not read inference settings.");
            });
    };
}

} // namespace Scriptorium
