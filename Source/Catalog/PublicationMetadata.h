#pragma once

#include <json/json.h>
#include <optional>
#include <string>
#include <vector>

namespace Scriptorium {

struct SeriesMembership {
    std::string name;
    std::string url;
    std::optional<unsigned> position;
};

struct PublicationMetadata {
    std::string providerType;
    std::string externalId;
    std::string canonicalUrl;
    std::string title;
    std::vector<std::string> authors;
    std::optional<std::string> description, status, rating, language, publishedAt, updatedAt;
    std::vector<std::string> fandoms, tags, characters, categories, characterPairings, warnings;
    std::vector<SeriesMembership> series;
    std::optional<unsigned> chapters, chapterTotal, wordCount;
};

Json::Value SerializeMetadata(const PublicationMetadata& metadata);

} // namespace Scriptorium
