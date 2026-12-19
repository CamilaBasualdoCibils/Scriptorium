#include "FilesystemContentStore.h"

#include <openssl/evp.h>
#include <openssl/rand.h>

#include <algorithm>
#include <array>
#include <cerrno>
#include <cstdio>
#include <fcntl.h>
#include <limits>
#include <string_view>
#include <system_error>
#include <sys/stat.h>
#include <unistd.h>
#include <utility>

namespace Scriptorium {
namespace {

class FileDescriptor {
public:
    explicit FileDescriptor(int fd = -1) : fd_(fd) {}
    ~FileDescriptor() { if (fd_ >= 0) ::close(fd_); }
    FileDescriptor(const FileDescriptor&) = delete;
    FileDescriptor& operator=(const FileDescriptor&) = delete;
    FileDescriptor(FileDescriptor&& other) noexcept : fd_(std::exchange(other.fd_, -1)) {}
    FileDescriptor& operator=(FileDescriptor&& other) noexcept
    {
        if (this != &other)
        {
            if (fd_ >= 0) ::close(fd_);
            fd_ = std::exchange(other.fd_, -1);
        }
        return *this;
    }
    int Get() const { return fd_; }
    int Release() { return std::exchange(fd_, -1); }
private:
    int fd_;
};

[[noreturn]] void IoError(std::string_view operation)
{
    const auto error = errno;
    throw std::system_error(error, std::generic_category(), std::string(operation));
}

void ValidateID(std::string_view id)
{
    if (id.size() != 64 || !std::ranges::all_of(id, [](char c) {
        return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
    })) throw std::invalid_argument("Invalid SHA-256 content ID");
}

std::string Hex(std::span<const unsigned char> bytes)
{
    constexpr std::string_view digits = "0123456789abcdef";
    std::string result;
    result.reserve(bytes.size() * 2);
    for (const auto byte : bytes)
    {
        result += digits[byte >> 4];
        result += digits[byte & 15];
    }
    return result;
}

ContentID Digest(std::span<const std::byte> bytes)
{
    std::array<unsigned char, 32> digest{};
    unsigned int length = 0;
    if (EVP_Digest(bytes.data(), bytes.size(), digest.data(), &length, EVP_sha256(), nullptr) != 1 ||
        length != digest.size())
        throw std::runtime_error("SHA-256 digest failed");
    return Hex(digest);
}

FileDescriptor OpenDirectory(int parent, const std::string& name, bool create)
{
    if (create)
    {
        if (::mkdirat(parent, name.c_str(), 0750) == 0)
        {
            if (::fsync(parent) < 0) IoError("Sync content parent directory");
        }
        else if (errno != EEXIST) IoError("Create content directory");
    }
    const int fd = ::openat(parent, name.c_str(), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    if (fd < 0)
    {
        if (!create && errno == ENOENT) throw ContentNotFound("Content shard not found");
        IoError("Open content directory (symlinks forbidden)");
    }
    return FileDescriptor(fd);
}

FileDescriptor Shard(int root, const ContentID& id, bool create)
{
    ValidateID(id);
    auto first = OpenDirectory(root, id.substr(0, 2), create);
    return OpenDirectory(first.Get(), id.substr(2, 2), create);
}

FileDescriptor OpenObject(int shard, const ContentID& id)
{
    // Nonblocking avoids hanging on unexpected FIFOs before fstat.
    const int fd = ::openat(shard, id.c_str(), O_RDONLY | O_NOFOLLOW | O_CLOEXEC | O_NONBLOCK);
    if (fd < 0)
    {
        if (errno == ENOENT) throw ContentNotFound("Content not found: " + id);
        IoError("Open content object");
    }
    FileDescriptor file(fd);
    struct stat status{};
    if (::fstat(fd, &status) < 0) IoError("Inspect content object");
    if (!S_ISREG(status.st_mode) || status.st_nlink != 1)
        throw std::runtime_error("Unexpected content object type or hard link");
    return file;
}

std::vector<std::byte> ReadObject(int fd)
{
    std::vector<std::byte> bytes;
    std::array<std::byte, 65536> buffer;
    for (;;)
    {
        const auto count = ::read(fd, buffer.data(), buffer.size());
        if (count < 0)
        {
            if (errno == EINTR) continue;
            IoError("Read content object");
        }
        if (count == 0) return bytes;
        bytes.insert(bytes.end(), buffer.begin(), buffer.begin() + count);
    }
}

// O_EXCL creates a private staging file; renameat2(RENAME_NOREPLACE) provides
// atomic publication without overwriting an object from another writer.
class TemporaryFile {
public:
    explicit TemporaryFile(int directory) : directory_(directory)
    {
        for (int attempt = 0; attempt < 16; ++attempt)
        {
            std::array<unsigned char, 16> random{};
            if (RAND_bytes(random.data(), random.size()) != 1)
                throw std::runtime_error("Cannot generate temporary content filename");
            name_ = ".tmp-" + Hex(random);
            const int fd = ::openat(directory_, name_.c_str(),
                                    O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600);
            if (fd >= 0) { fd_ = FileDescriptor(fd); return; }
            if (errno != EEXIST) IoError("Create temporary content file");
        }
        throw std::runtime_error("Cannot allocate temporary content filename");
    }

    ~TemporaryFile() { if (!name_.empty()) ::unlinkat(directory_, name_.c_str(), 0); }

    void Write(std::span<const std::byte> bytes)
    {
        while (!bytes.empty())
        {
            const auto count = ::write(fd_.Get(), bytes.data(),
                std::min(bytes.size(), static_cast<std::size_t>(std::numeric_limits<ssize_t>::max())));
            if (count < 0 && errno == EINTR) continue;
            if (count < 0) IoError("Write content");
            if (count == 0) throw std::runtime_error("Short content write");
            bytes = bytes.subspan(static_cast<std::size_t>(count));
        }
        if (::fsync(fd_.Get()) < 0) IoError("Sync content");
    }

    bool Publish(const ContentID& id)
    {
        if (::renameat2(directory_, name_.c_str(), directory_, id.c_str(), RENAME_NOREPLACE) < 0)
        {
            if (errno == EEXIST) return false;
            IoError("Publish content object");
        }
        name_.clear();
        if (::fsync(directory_) < 0) IoError("Sync content directory");
        return true;
    }
private:
    int directory_;
    std::string name_;
    FileDescriptor fd_;
};
} // namespace

FilesystemContentStore::FilesystemContentStore(const std::filesystem::path& root)
{
    if (root.empty()) throw std::invalid_argument("Empty content store root");
    const auto absolute = std::filesystem::absolute(root).lexically_normal();
    FileDescriptor directory(::open("/", O_RDONLY | O_DIRECTORY | O_CLOEXEC));
    if (directory.Get() < 0) IoError("Open filesystem root");
    // Resolve each component through directory descriptors. No pathname
    // re-resolution or symlink traversal after validation.
    for (const auto& component : absolute.relative_path())
        if (!component.empty() && component != ".")
            directory = OpenDirectory(directory.Get(), component.string(), true);
    auto content = OpenDirectory(directory.Get(), "content", true);
    // An existing, read-only directory is not a usable content store.
    { TemporaryFile probe(content.Get()); probe.Write({}); }
    contentDirectory_ = content.Release();
}

FilesystemContentStore::~FilesystemContentStore()
{
    if (contentDirectory_ >= 0) ::close(contentDirectory_);
}

ContentID FilesystemContentStore::Put(std::span<const std::byte> content)
{
    const auto id = Digest(content);
    auto shard = Shard(contentDirectory_, id, true);
    TemporaryFile temporary(shard.Get());
    temporary.Write(content);
    if (!temporary.Publish(id))
    {
        auto file = OpenObject(shard.Get(), id);
        const auto existing = ReadObject(file.Get());
        if (!std::ranges::equal(existing, content))
            throw std::runtime_error("Existing object does not match its content ID");
    }
    return id;
}

std::vector<std::byte> FilesystemContentStore::Get(const ContentID& id)
{
    auto shard = Shard(contentDirectory_, id, false);
    auto file = OpenObject(shard.Get(), id);
    auto bytes = ReadObject(file.Get());
    if (Digest(bytes) != id) throw std::runtime_error("Content digest mismatch: " + id);
    return bytes;
}

bool FilesystemContentStore::Exists(const ContentID& id)
{
    try
    {
        auto shard = Shard(contentDirectory_, id, false);
        auto file = OpenObject(shard.Get(), id);
        return true;
    }
    catch (const ContentNotFound&) { return false; }
}

void FilesystemContentStore::Remove(const ContentID& id)
{
    auto shard = Shard(contentDirectory_, id, false);
    auto file = OpenObject(shard.Get(), id);
    if (::unlinkat(shard.Get(), id.c_str(), 0) < 0)
    {
        if (errno == ENOENT) throw ContentNotFound("Content not found: " + id);
        IoError("Remove content object");
    }
    if (::fsync(shard.Get()) < 0) IoError("Sync content directory");
}
} // namespace Scriptorium
