#pragma once

#include "Retriever.h"
#include <spdlog/spdlog.h>

#include <algorithm>
#include <chrono>
#include <string>
#include <string_view>

namespace Scriptorium {

// Preserve the actual network origin and path. Queries may contain access
// tokens or private search terms, and fragments are never sent over HTTP.
inline std::string RetrievalLogUrl(std::string_view url)
{
    if (url.size() > 8192 || std::ranges::any_of(url, [](unsigned char byte) {
        return byte <= 32 || byte == 127 || byte == '\\';
    })) return "[invalid URL]";

    const auto schemeEnd = url.find("://");
    if (schemeEnd == std::string_view::npos ||
        (url.substr(0, schemeEnd) != "https" && url.substr(0, schemeEnd) != "http"))
        return "[unsupported URL]";

    const auto authorityStart = schemeEnd + 3;
    const auto authorityEnd = url.find_first_of("/?#", authorityStart);
    const auto authority = url.substr(authorityStart, authorityEnd - authorityStart);
    if (authority.empty() || authority.find('@') != std::string_view::npos)
        return "[URL with invalid or credential-bearing authority]";

    const auto pathEnd = url.find_first_of("?#", authorityStart);
    std::string address(url.substr(0, pathEnd));
    if (pathEnd != std::string_view::npos && url[pathEnd] == '?') address += "?[redacted]";
    return address;
}

// Log the absolute deadline as wall-clock UTC epoch milliseconds and the
// remaining monotonic budget. No headers, query values or bodies are logged.
inline void LogRetrievalConfiguration(std::string_view executor, const RetrieverRequest& request,
                                      std::string_view activeUrl = {})
{
    using namespace std::chrono;
    const auto remaining = duration_cast<milliseconds>(request.deadline - steady_clock::now());
    const auto deadline = duration_cast<milliseconds>(system_clock::now().time_since_epoch() + remaining);
    spdlog::info("{} effective retrieval config for {} {} (maxRequests={}, maxAttempts={}, maxRedirects={}, "
                 "maxBytes={}, intervalMs={}, connectTimeoutMs={}, documentOnly={}, deadlineUtcMs={}, remainingMs={})",
                 executor, request.method, RetrievalLogUrl(activeUrl.empty() ? std::string_view(request.url) : activeUrl), request.maxRequests, request.maxAttempts,
                 request.maxRedirects, request.maxBytes, request.requestInterval.count(), request.connectTimeout.count(),
                 request.documentOnly, deadline.count(), remaining.count());
}

} // namespace Scriptorium
