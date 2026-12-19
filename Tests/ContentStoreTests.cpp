#include "Persistence/ContentStore/FilesystemContentStore.h"
#include "TestSupport.h"

#include <spdlog/spdlog.h>
#include <array>
#include <fstream>
#include <future>

namespace Scriptorium::Tests {
namespace fs = std::filesystem;

void Run()
{
    TemporaryDirectory temporary;
    const auto root = temporary.Path() / "Library";
    const std::vector<std::byte> bytes{std::byte{0}, std::byte{255}, std::byte{42}};
    ContentID id;
    {
        FilesystemContentStore store(root);
        id = store.Put(bytes);
        Require(store.Put(bytes) == id, "Duplicate ID mismatch");
        Require(store.Get(id) == bytes && store.Exists(id), "Binary roundtrip failed");
        const auto empty = store.Put({});
        Require(empty == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855", "Empty content SHA-256 mismatch");
        Require(store.Get(empty).empty(), "Empty content roundtrip failed");
        store.Remove(empty);
        Require(!store.Exists(empty), "Removed object exists");
        Reject<ContentNotFound>([&] { store.Get(empty); }, "Missing object returned");
        Reject<ContentNotFound>([&] { store.Remove(empty); }, "Missing delete did not report missing");
        for (const auto& malformed : {std::string("../outside"), std::string(64, 'X'), std::string(63, 'a')})
        {
            Reject<std::invalid_argument>([&] { store.Get(malformed); }, "Malformed Get accepted");
            Reject<std::invalid_argument>([&] { store.Exists(malformed); }, "Malformed Exists accepted");
            Reject<std::invalid_argument>([&] { store.Remove(malformed); }, "Malformed Remove accepted");
        }
    }

    FilesystemContentStore store(root);
    Require(store.Get(id) == bytes, "Object did not survive store recreation");

    const std::vector<std::byte> concurrentBytes{std::byte{33}, std::byte{59}};
    std::array<std::future<ContentID>, 12> writers;
    for (auto& writer : writers)
        writer = std::async(std::launch::async, [&] {
            FilesystemContentStore independent(root);
            return independent.Put(concurrentBytes);
        });
    const auto concurrentId = writers.front().get();
    for (std::size_t index = 1; index < writers.size(); ++index)
        Require(writers[index].get() == concurrentId, "Concurrent writer got wrong ID");
    Require(store.Get(concurrentId) == concurrentBytes, "Concurrent object corrupt");

    const auto outside = temporary.Path() / "outside";
    fs::create_directory(outside);
    const auto sentinel = outside / "sentinel";
    std::ofstream(sentinel) << "outside";
    // A symlink in either the shard or the object position must not be followed.
    const auto poisoned = std::string(64, id[0] == 'f' ? 'e' : 'f');
    const auto prefix = root / "content" / poisoned.substr(0, 2);
    fs::create_directory_symlink(outside, prefix);
    Reject([&] { store.Get(poisoned); }, "Symlink shard was followed");
    Reject([&] { store.Remove(poisoned); }, "Symlink shard was used for deletion");
    fs::remove(prefix);

    const auto file = root / "content" / id.substr(0, 2) / id.substr(2, 2) / id;
    fs::remove(file);
    fs::create_symlink(sentinel, file);
    Reject([&] { store.Get(id); }, "Symlink object was followed");
    Reject([&] { store.Put(bytes); }, "Symlink object was overwritten");
    Reject([&] { store.Remove(id); }, "Symlink object was removed");
    Require(fs::is_regular_file(sentinel), "Outside sentinel was modified");
    fs::remove(file);
    std::ofstream(file) << "corrupt";
    Reject([&] { store.Put(bytes); }, "Corrupt object was overwritten");
    Reject([&] { store.Get(id); }, "Corrupt object returned");
    store.Remove(id);

    fs::create_directory_symlink(outside, temporary.Path() / "symlink-root");
    Reject([&] { FilesystemContentStore bad(temporary.Path() / "symlink-root"); }, "Symlink root accepted");
    for (const auto& entry : fs::recursive_directory_iterator(root))
        Require(!entry.path().filename().string().starts_with(".tmp-"), "Temporary file leaked");

    spdlog::info("Content store tests passed");
}
} // namespace Scriptorium::Tests

int main()
{
    try { Scriptorium::Tests::Run(); return EXIT_SUCCESS; }
    catch (const std::exception& error) { spdlog::error("{}", error.what()); return EXIT_FAILURE; }
}
