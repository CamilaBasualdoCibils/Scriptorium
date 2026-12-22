#include "ImportService.h"

#include "Interactions/HumanInteractionManager.h"
#include "Inference/OllamaSearch.h"
#include "Providers/SourceProviderRegistry.h"

#include <spdlog/spdlog.h>

#include <algorithm>
#include <ctime>
#include <future>
#include <regex>

namespace Scriptorium {
namespace {

using namespace std::chrono_literals;

std::string UtcTimestamp()
{
    const auto now = std::time(nullptr);
    std::tm utc{};
    if (!gmtime_r(&now, &utc)) throw std::runtime_error("Could not read the current time.");
    char text[32]{};
    std::strftime(text, sizeof(text), "%Y-%m-%dT%H:%M:%SZ", &utc);
    return text;
}

} // namespace

ImportService::ImportService(drogon::orm::DbClient& client, Retrieve fixture,
                             std::function<Clock::time_point()> now, std::vector<ImportProvider> providers)
    : sources_(client), catalog_(client), inference_(client), providers_(providers.empty() ? ImportProviders(fixture) : std::move(providers)), fixture_(std::move(fixture)), now_(std::move(now))
{
}

SourceInstance ImportService::EligibleSource(const ImportProvider& provider, std::optional<SourceInstanceId> id) const
{
    auto promised = std::make_shared<std::promise<std::optional<SourceSettingsRepository::Rows>>>();
    auto pending = promised->get_future();
    const auto complete = [promised](auto rows) { promised->set_value(std::move(rows)); };
    if (id) sources_.Get(*id, complete);
    else sources_.List(complete);
    if (pending.wait_for(15s) != std::future_status::ready)
        throw std::runtime_error("Source settings read timed out.");
    const auto sources = pending.get();
    if (!sources) throw std::runtime_error("Could not read source settings.");
    std::vector<SourceInstance> matching;
    for (const auto& source : *sources)
        if (source.settings.providerType == provider.type) matching.push_back(source);
    const std::string name(provider.name);
    if (matching.empty()) throw ImportFailure("provider_not_configured", name + " is supported, but no provider has been configured.");
    if (std::ranges::any_of(matching, &SourceInstance::configurationConflict))
        throw ImportFailure("provider_configuration_conflict", "Resolve the saved " + name + " provider configurations in Settings.");
    std::erase_if(matching, [](const auto& source) { return !source.settings.enabled; });
    if (matching.empty()) throw ImportFailure("provider_disabled", name + " providers are disabled.");
    if (!provider.analyze) throw ImportFailure("import_not_supported", name + " does not support direct import with the available integration.");
    std::erase_if(matching, [](const auto& source) { return !source.settings.directImport; });
    if (matching.empty()) throw ImportFailure("import_disabled", "Direct imports are disabled for " + name + ".");
    if (provider.acceptsInstance)
    {
        std::erase_if(matching, [&](const auto& source) { return !provider.acceptsInstance(source.settings); });
        if (matching.empty()) throw ImportFailure("import_not_supported", name + " does not support direct imports with the configured access modes.");
    }
    if (matching.size() != 1)
        throw ImportFailure("ambiguous_provider", "Multiple configurations exist for " + name + ".");
    const auto& source = matching.front();
    const auto* retriever = FindRetriever(source.settings.retriever);
    const auto* descriptor = FindSourceProvider(source.settings.providerType);
    if (!retriever || !retriever->available || (descriptor && !descriptor->SupportsRetriever(source.settings.accessMethod, *retriever)))
        throw RetrieverFailure({RetrievalCode::Unavailable, "The import provider's retriever is unavailable or incompatible."});
    return source;
}

void ImportService::Expire()
{
    const auto now = now_();
    const auto expired = std::erase_if(previews_, [&](const auto& item) { return item.second.expires <= now; });
    if (expired) spdlog::trace("Expired {} catalog import previews", expired);
}

bool ImportService::Start(std::string owner, std::string operation)
{
    std::lock_guard lock(mutex_);
    Expire();
    if (analysis_ || previews_.size() >= 32) return false;
    analysis_.emplace(Analysis{std::move(owner), std::move(operation), {}});
    return true;
}

void ImportService::Cancel(const std::string& owner, const std::string& operation)
{
    std::lock_guard lock(mutex_);
    if (analysis_ && analysis_->owner == owner && analysis_->operation == operation &&
        analysis_->stop.request_stop())
        spdlog::debug("analysis cancellation requested");
    std::erase_if(previews_, [&](const auto& item) {
        return item.second.owner == owner && item.second.operation == operation;
    });
}

void ImportService::Stop()
{
    std::lock_guard lock(mutex_);
    if (analysis_ && analysis_->stop.request_stop())
        spdlog::debug("Stopping active analysis for shutdown");
}

Json::Value ImportService::Analyze(const std::string& owner, const std::string& operation, const std::string& url)
{
    std::stop_token cancellation;
    {
        std::lock_guard lock(mutex_);
        if (!analysis_ || analysis_->owner != owner || analysis_->operation != operation)
            throw std::invalid_argument("Analysis operation is no longer active.");
        cancellation = analysis_->stop.get_token();
    }
    try
    {
        static const std::regex urlPattern(R"(https://([a-z0-9.-]+)(?:[/?#][^\s\\]*)?)", std::regex::icase);
        std::smatch parsed;
        if (url.size() > 2048 || std::ranges::any_of(url, [](unsigned char c) { return c <= 32 || c == 127; }) ||
            !std::regex_match(url, parsed, urlPattern))
            throw ImportFailure("invalid_url", "Enter a valid HTTPS story URL.");
        auto host = parsed[1].str();
        std::ranges::transform(host, host.begin(), [](unsigned char c) { return std::tolower(c); });
        const ImportProvider* selected = nullptr;
        bool recognized = false;
        unsigned supported = 0;
        for (const auto& provider : providers_)
        {
            const auto match = provider.match(host, url);
            recognized |= match != UrlMatch::None;
            if (match != UrlMatch::Supported) continue;
            ++supported;
            selected = &provider;
        }
        if (supported > 1) throw ImportFailure("ambiguous_provider", "Multiple provider types support this URL.");
        if (!selected) throw ImportFailure(recognized ? "unsupported_resource" : "unsupported_website",
            recognized ? "This provider does not support that URL structure." : "No provider supports this website.");
        spdlog::info("Import analysis started ({})", selected->type);
        const auto source = EligibleSource(*selected);
        if (cancellation.stop_requested())
            throw RetrieverFailure({RetrievalCode::Cancelled, "Analysis cancelled."});
        const auto configured = ConfigureRetriever(fixture_ ? fixture_ : MakeRetriever(source.settings.retriever),
            source.settings.retriever, source.settings.retrieval, source.settings.transports);
        ImportAnalysisContext context{source.settings};
        if (source.settings.storyInferenceId)
        {
            auto promise = std::make_shared<std::promise<Json::Value>>();
            auto pending = promise->get_future();
            inference_.Get([promise](const drogon::orm::Result& rows) {
                Json::Value settings;
                if (!rows.empty()) Json::Reader().parse(rows[0]["providers"].as<std::string>(), settings, false);
                promise->set_value(std::move(settings));
            }, [promise](const drogon::orm::DrogonDbException&) { promise->set_value({}); });
            if (pending.wait_for(15s) != std::future_status::ready)
                throw ImportFailure("inference_unavailable", "Could not read story analysis settings.");
            auto model = ResolveStoryAnalysisModel(pending.get(), *source.settings.storyInferenceId);
            if (!model) throw ImportFailure("inference_unavailable", "Select an enabled local Ollama model with Story analysis permission.");
            if (!IsOllamaLocalModelReady(*model, false, cancellation))
            {
                if (cancellation.stop_requested())
                    throw RetrieverFailure({RetrievalCode::Cancelled, "Story analysis cancelled."});
                throw ImportFailure("inference_unavailable", "The selected Ollama story analysis model is unavailable locally.");
            }
            context.limits.timeout = std::chrono::seconds(std::min(model->timeoutSeconds, 120u));
            context.model = MakeOllamaAnalysisModel(std::move(*model), cancellation);
        }
        auto metadata = selected->analyze(url, configured, cancellation, context);
        if (metadata.providerType != selected->type || metadata.externalId.empty() ||
            metadata.canonicalUrl.empty() || metadata.title.empty())
            throw RetrieverFailure({RetrievalCode::InvalidResponse, "The provider returned incomplete publication metadata."});
        Json::Value result;
        result["providerName"] = std::string(selected->name);
        result["providerInstanceName"] = source.settings.name;
        result["metadata"] = SerializeMetadata(metadata);
        Json::StreamWriterBuilder writer;
        writer["indentation"] = "";
        if (Json::writeString(writer, result["metadata"]).size() > 128 * 1024)
            throw RetrieverFailure({RetrievalCode::InvalidResponse, "metadata exceeds its size limit."});
        result["previewId"] = HumanInteractionManager::NewId();
        std::lock_guard lock(mutex_);
        if (cancellation.stop_requested())
            throw RetrieverFailure({RetrievalCode::Cancelled, "Analysis cancelled."});
        previews_.emplace(result["previewId"].asString(),
            Preview{owner, operation, UtcTimestamp(), source.id, std::string(selected->type), std::move(metadata), now_() + 5min});
        analysis_.reset();
        spdlog::info("metadata preview ready for confirmation");
        return result;
    }
    catch (...)
    {
        std::lock_guard lock(mutex_);
        analysis_.reset();
        throw;
    }
}

bool ImportService::Discard(const std::string& owner, const std::string& id)
{
    std::lock_guard lock(mutex_);
    Expire();
    const auto entry = previews_.find(id);
    if (entry == previews_.end() || entry->second.owner != owner) return false;
    previews_.erase(entry);
    spdlog::debug("Catalog import preview discarded");
    return true;
}

std::optional<Json::Value> ImportService::Confirm(const std::string& owner, const std::string& id)
{
    std::optional<SourceInstanceId> source;
    std::string providerType;
    {
        std::lock_guard lock(mutex_);
        Expire();
        const auto entry = previews_.find(id);
        if (entry == previews_.end() || entry->second.owner != owner) return std::nullopt;
        source = entry->second.source;
        providerType = entry->second.providerType;
    }
    spdlog::debug("Rechecking source eligibility before catalog confirmation");
    const auto provider = std::ranges::find(providers_, providerType, &ImportProvider::type);
    if (provider == providers_.end()) return std::nullopt;
    const auto instance = EligibleSource(*provider, source);
    std::optional<Preview> candidate;
    {
        std::lock_guard lock(mutex_);
        Expire();
        const auto entry = previews_.find(id);
        if (entry == previews_.end() || entry->second.owner != owner) return std::nullopt;
        candidate = entry->second;
    }
    spdlog::info("import confirmation started");
    auto result = catalog_.Import(candidate->metadata, candidate->retrievedAt, instance.providerId);
    spdlog::info("import committed (already in library: {})", result["alreadyInLibrary"].asBool());
    return result;
}

} // namespace Scriptorium
