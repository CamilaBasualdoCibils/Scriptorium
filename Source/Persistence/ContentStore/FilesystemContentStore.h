#pragma once

#include "IContentStore.h"

#include <filesystem>

namespace Scriptorium {

class FilesystemContentStore final : public IContentStore {
public:
    explicit FilesystemContentStore(const std::filesystem::path& root);
    ~FilesystemContentStore() override;
    FilesystemContentStore(const FilesystemContentStore&) = delete;
    FilesystemContentStore& operator=(const FilesystemContentStore&) = delete;

    ContentID Put(std::span<const std::byte> content) override;
    std::vector<std::byte> Get(const ContentID& id) override;
    bool Exists(const ContentID& id) override;
    void Remove(const ContentID& id) override;

private:
    int contentDirectory_ = -1;
};
} // namespace Scriptorium
