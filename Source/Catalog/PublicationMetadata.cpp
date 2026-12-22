#include "PublicationMetadata.h"

namespace Scriptorium {
namespace {

Json::Value Array(const std::vector<std::string>& values)
{
    Json::Value result(Json::arrayValue);
    for (const auto& value : values) result.append(value);
    return result;
}

template<class T>
Json::Value Nullable(const std::optional<T>& value)
{
    return value ? Json::Value(*value) : Json::Value{};
}

} // namespace

Json::Value SerializeMetadata(const PublicationMetadata& metadata)
{
    Json::Value value;
    value["providerType"] = metadata.providerType;
    value["externalId"] = metadata.externalId;
    value["canonicalUrl"] = metadata.canonicalUrl;
    value["title"] = metadata.title;
    value["authors"] = Array(metadata.authors);
    value["description"] = Nullable(metadata.description);
    value["status"] = Nullable(metadata.status);
    value["rating"] = Nullable(metadata.rating);
    value["language"] = Nullable(metadata.language);
    value["publishedAt"] = Nullable(metadata.publishedAt);
    value["updatedAt"] = Nullable(metadata.updatedAt);
    value["chapters"] = Nullable(metadata.chapters);
    value["chapterTotal"] = Nullable(metadata.chapterTotal);
    value["wordCount"] = Nullable(metadata.wordCount);
    value["fandoms"] = Array(metadata.fandoms);
    value["tags"] = Array(metadata.tags);
    value["characters"] = Array(metadata.characters);
    value["categories"] = Array(metadata.categories);
    value["characterPairings"] = Array(metadata.characterPairings);
    value["warnings"] = Array(metadata.warnings);
    value["series"] = Json::Value(Json::arrayValue);
    for (const auto& membership : metadata.series)
    {
        Json::Value entry;
        entry["name"] = membership.name;
        entry["url"] = membership.url;
        entry["position"] = Nullable(membership.position);
        value["series"].append(std::move(entry));
    }
    return value;
}

} // namespace Scriptorium
