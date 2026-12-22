#include "ImportService.h"

#include "Interactions/HumanInteractionManager.h"
#include "Providers/SourceProviderRegistry.h"

#include <spdlog/spdlog.h>

#include <algorithm>
#include <ctime>
#include <future>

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
                             std::function<Clock::time_point()> now)
    : sources_(client), catalog_(client), ao3_(fixture), fixture_(std::move(fixture)), now_(std::move(now))
{
}

SourceInstance ImportService::EligibleSource(std::optional<SourceInstanceId> id) const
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
    for (const auto& source : *sources)
    {
        const auto& settings = source.settings;
        const auto* retriever = FindRetriever(settings.retriever);
        const auto* descriptor = FindSourceProvider(settings.providerType);
        if (settings.providerType == "ao3" && settings.enabled && descriptor && retriever && retriever->available &&
            descriptor->SupportsRetriever(settings.accessMethod, *retriever)) return source;
    }
    throw RetrieverFailure({RetrievalCode::Unavailable,
                            "Enable an Archive of Our Own source with a compatible retriever in Settings."});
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
        spdlog::debug("AO3 analysis cancellation requested");
    std::erase_if(previews_, [&](const auto& item) {
        return item.second.owner == owner && item.second.operation == operation;
    });
}

void ImportService::Stop()
{
    std::lock_guard lock(mutex_);
    if (analysis_ && analysis_->stop.request_stop())
        spdlog::debug("Stopping active AO3 analysis for shutdown");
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
        const auto work = DetectAo3Work(url);
        if (!work) throw std::invalid_argument("Enter an HTTPS Archive of Our Own work or chapter URL.");
        spdlog::info("AO3 import analysis started");
        const auto source = EligibleSource();
        spdlog::debug("AO3 import selected source instance {} using {}", source.id, source.settings.retriever);
        if (cancellation.stop_requested())
            throw RetrieverFailure({RetrievalCode::Cancelled, "Analysis cancelled."});
        const auto configured = ConfigureRetriever(fixture_ ? fixture_ : MakeRetriever(source.settings.retriever),
            source.settings.retriever, source.settings.retrieval, source.settings.transports);
        auto metadata = ao3_.Analyze(*work, configured, cancellation, source.settings.retrieval);
        Json::Value result;
        result["metadata"] = SerializeMetadata(metadata);
        Json::StreamWriterBuilder writer;
        writer["indentation"] = "";
        if (Json::writeString(writer, result["metadata"]).size() > 128 * 1024)
            throw RetrieverFailure({RetrievalCode::InvalidResponse, "AO3 metadata exceeds its size limit."});
        result["previewId"] = HumanInteractionManager::NewId();
        std::lock_guard lock(mutex_);
        if (cancellation.stop_requested())
            throw RetrieverFailure({RetrievalCode::Cancelled, "Analysis cancelled."});
        previews_.emplace(result["previewId"].asString(),
            Preview{owner, operation, UtcTimestamp(), source.id, std::move(metadata), now_() + 5min});
        analysis_.reset();
        spdlog::info("AO3 metadata preview ready for confirmation");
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
    {
        std::lock_guard lock(mutex_);
        Expire();
        const auto entry = previews_.find(id);
        if (entry == previews_.end() || entry->second.owner != owner) return std::nullopt;
        source = entry->second.source;
    }
    spdlog::debug("Rechecking source eligibility before catalog confirmation");
    EligibleSource(source);
    std::optional<Preview> candidate;
    {
        std::lock_guard lock(mutex_);
        Expire();
        const auto entry = previews_.find(id);
        if (entry == previews_.end() || entry->second.owner != owner) return std::nullopt;
        candidate = entry->second;
    }
    spdlog::info("AO3 import confirmation started");
    auto result = catalog_.Import(candidate->metadata, candidate->retrievedAt);
    spdlog::info("AO3 import committed (already in library: {})", result["alreadyInLibrary"].asBool());
    return result;
}

} // namespace Scriptorium
