#pragma once

#include "Retrieval/Retriever.h"

#include <array>
#include <string_view>

namespace Scriptorium {

enum class SourceSearchScope { None, Platform, Subreddit };

struct SourceProviderDescriptor {
  std::string_view type;
  std::string_view displayName;
  bool supportsUrlImport;
  SourceSearchScope searchScope;
  bool requiresLlmParser;
  bool implemented;
  bool searchImplemented;
  std::optional<RetrievalRequirements> officialApi;
  bool supportsMetadataRetrieval{};
  bool supportsContentRetrieval{};

  bool SupportsRetriever(std::string_view accessMethod, const RetrieverDescriptor& retriever) const
  {
    const auto requirements = Requirements(accessMethod);
    return requirements && retriever.Supports(*requirements);
  }

  std::optional<RetrievalRequirements> Requirements(std::string_view accessMethod) const
  {
    if (type == "reddit" && accessMethod == "offline") return RetrievalRequirements{.http = false};
    if (type == "reddit" && accessMethod == "devvit") return RetrievalRequirements{.authenticatedHttp = true, .ordinaryHttpIdentity = true};
    if (accessMethod == "public_web") return RetrievalRequirements{.documentOnly = type == "ao3"};
    if (accessMethod == "official_api") return officialApi;
    return std::nullopt;
  }
};

inline constexpr std::array SourceProviders{
    SourceProviderDescriptor{"ao3", "Archive of Our Own", true,
                             SourceSearchScope::Platform, false, true, false, std::nullopt, true, false},
    SourceProviderDescriptor{"royalroad", "Royal Road", false,
                             SourceSearchScope::Platform, false, false, true, std::nullopt, false, false},
    SourceProviderDescriptor{"reddit", "Reddit", true,
                             SourceSearchScope::Subreddit, true, false, true, RetrievalRequirements{.authenticatedHttp = true}, true, true},
};

inline const SourceProviderDescriptor *
FindSourceProvider(std::string_view type) {
  for (const auto &provider : SourceProviders)
    if (provider.type == type)
      return &provider;
  return nullptr;
}

} // namespace Scriptorium
