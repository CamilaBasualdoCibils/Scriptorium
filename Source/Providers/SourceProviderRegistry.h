#pragma once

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
};

inline constexpr std::array SourceProviders{
    SourceProviderDescriptor{"ao3", "Archive of Our Own", true,
                             SourceSearchScope::Platform, false, false, false},
    SourceProviderDescriptor{"royalroad", "Royal Road", true,
                             SourceSearchScope::Platform, false, false, true},
    SourceProviderDescriptor{"reddit", "Reddit", true,
                             SourceSearchScope::Subreddit, true, false, false},
};

inline const SourceProviderDescriptor *
FindSourceProvider(std::string_view type) {
  for (const auto &provider : SourceProviders)
    if (provider.type == type)
      return &provider;
  return nullptr;
}

} // namespace Scriptorium
