#pragma once

#include <array>
#include <optional>
#include <string_view>

namespace Scriptorium {

inline constexpr unsigned MaximumRetrievalTimeoutMs = 300000;

struct RetrievalOptions {
    std::optional<unsigned> maxAttempts, maxRedirects, maxHTTPRequests, timeoutMs, requestIntervalMs, maxResponseMiB;
    bool operator==(const RetrievalOptions&) const = default;
};

template<class Options>
struct NumericRetrievalField {
    std::string_view key, label;
    unsigned minimum, maximum, defaultValue;
    std::optional<unsigned> Options::*member;
};

inline constexpr std::array<NumericRetrievalField<RetrievalOptions>, 6> RetrievalFields{{
    {"maxAttempts", "Maximum attempts", 1, 3, 1, &RetrievalOptions::maxAttempts},
    {"maxRedirects", "Maximum redirects", 0, 3, 3, &RetrievalOptions::maxRedirects},
    {"maxHTTPRequests", "Maximum HTTP requests", 1, 64, 4, &RetrievalOptions::maxHTTPRequests},
    {"timeoutMs", "Retrieval timeout (ms)", 250, MaximumRetrievalTimeoutMs, 15000, &RetrievalOptions::timeoutMs},
    {"requestIntervalMs", "Minimum request interval (ms)", 2000, 30000, 2000, &RetrievalOptions::requestIntervalMs},
    {"maxResponseMiB", "Maximum response size (MiB)", 1, 16, 4, &RetrievalOptions::maxResponseMiB},
}};

struct CurlOptions {
    std::optional<unsigned> connectTimeoutMs;
    bool operator==(const CurlOptions&) const = default;
};

inline constexpr std::array<NumericRetrievalField<CurlOptions>, 1> CurlFields{{
    {"connectTimeoutMs", "Connect timeout (ms)", 100, MaximumRetrievalTimeoutMs, 5000, &CurlOptions::connectTimeoutMs},
}};

struct RetrieverOptions {
    CurlOptions curl;
    CurlOptions impersonate;
    bool operator==(const RetrieverOptions&) const = default;
};

} // namespace Scriptorium
