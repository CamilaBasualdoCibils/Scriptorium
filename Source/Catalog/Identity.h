#pragma once

#include <boost/uuid/time_generator_v7.hpp>
#include <boost/uuid/uuid_io.hpp>
#include <optional>
#include <sstream>
#include <string_view>

namespace Scriptorium {

template<class Tag>
class CatalogId {
public:
    static CatalogId Create()
    {
        static thread_local boost::uuids::time_generator_v7 generator;
        return CatalogId(generator());
    }

    static std::optional<CatalogId> Parse(std::string_view text)
    {
        if (text.size() != 36) return std::nullopt;
        boost::uuids::uuid value{};
        std::istringstream stream{std::string(text)};
        if (!(stream >> value) || value.is_nil() || boost::uuids::to_string(value) != text)
            return std::nullopt;
        return CatalogId(value);
    }

    std::string String() const { return boost::uuids::to_string(value_); }
    bool operator==(const CatalogId&) const = default;

private:
    explicit CatalogId(boost::uuids::uuid value) : value_(value) {}
    boost::uuids::uuid value_;
};

using ProviderID = CatalogId<struct ProviderIdTag>;
using StoryID = CatalogId<struct StoryIdTag>;
using PublicationID = CatalogId<struct PublicationIdTag>;

} // namespace Scriptorium
