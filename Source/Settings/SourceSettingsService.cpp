#include "SourceSettingsService.h"
#include "Providers/SourceProviderRegistry.h"
#include "Retrieval/Retriever.h"
#include "Providers/Reddit/RedditDevvitClient.h"

#include <algorithm>
#include <stdexcept>

namespace Scriptorium {
namespace {

void Trim(std::string& value)
{
    constexpr auto whitespace = " \t\r\n";
    const auto start = value.find_first_not_of(whitespace);
    if (start == std::string::npos)
        value.clear();
    else
        value = value.substr(start, value.find_last_not_of(whitespace) - start + 1);
}

void ValidateText(const std::string& value, std::size_t limit, const char* message)
{
    if (value.size() > limit || std::ranges::any_of(value, [](unsigned char c) {
        return c < 32 || c == 127;
    }))
        throw std::invalid_argument(message);
}

} // namespace

void ValidateSourceSettings(SourceSettings& settings)
{
    const auto* provider = FindSourceProvider(settings.providerType);
    if (!provider) throw std::invalid_argument("Unknown source provider.");
    if (settings.providerType == "reddit" && settings.accessMethod == "public_web")
        settings.accessMethod = "offline";
    if (settings.providerType == "reddit" && settings.accessMethod == "devvit")
    {
        Trim(settings.devvit.endpoint);
        if (settings.devvit.endpoint.ends_with('/')) settings.devvit.endpoint.pop_back();
        if (!ValidDevvitEndpoint(settings.devvit.endpoint) ||
            (!settings.devvit.token.empty() && !ValidDevvitToken(settings.devvit.token)))
            throw std::invalid_argument("Enter an HTTPS Devvit external endpoint and a valid managed token.");
    }
    else if (settings.providerType != "reddit") settings.devvit = {};
    else if ((!settings.devvit.endpoint.empty() && !ValidDevvitEndpoint(settings.devvit.endpoint)) ||
             (!settings.devvit.token.empty() && !ValidDevvitToken(settings.devvit.token)))
        throw std::invalid_argument("Invalid Devvit connection settings.");
    const auto requirements = provider->Requirements(settings.accessMethod);
    if (!requirements) throw std::invalid_argument("Invalid access method.");
    const auto* retriever = FindRetriever(settings.retriever);
    if (!retriever) throw std::invalid_argument("Unknown retriever.");
    if (!provider->SupportsRetriever(settings.accessMethod, *retriever))
        throw std::invalid_argument("The selected retriever does not support this source access method.");
    if (!retriever->available && settings.enabled && settings.accessMethod != "offline")
        throw std::invalid_argument("The selected retriever is unavailable.");
    if (settings.retrieval.maxAttempts && settings.retrieval.maxHTTPRequests &&
        *settings.retrieval.maxAttempts > *settings.retrieval.maxHTTPRequests)
        throw std::invalid_argument("Maximum attempts cannot exceed maximum HTTP requests.");
    Trim(settings.name);
    if (settings.name.empty()) throw std::invalid_argument("Source name is required.");
    ValidateText(settings.name, 200, "Source name must be at most 200 UTF-8 bytes with no control characters.");


}

} // namespace Scriptorium
