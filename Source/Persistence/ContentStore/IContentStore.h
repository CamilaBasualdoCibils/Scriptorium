#pragma once

#include <cstddef>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace Scriptorium {

using ContentID = std::string;

class ContentNotFound : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

class IContentStore {
public:
    virtual ~IContentStore() = default;
    virtual ContentID Put(std::span<const std::byte> content) = 0;
    virtual std::vector<std::byte> Get(const ContentID& id) = 0;
    virtual bool Exists(const ContentID& id) = 0;
    virtual void Remove(const ContentID& id) = 0;
};

} // namespace Scriptorium
