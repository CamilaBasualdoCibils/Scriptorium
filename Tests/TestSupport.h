#pragma once

#include <cstdlib>
#include <filesystem>
#include <stdexcept>
#include <string>

namespace Scriptorium::Tests {

class TemporaryDirectory {
public:
    TemporaryDirectory()
    {
        auto name = (std::filesystem::temp_directory_path() / "scriptorium-test-XXXXXX").string();
        if (!::mkdtemp(name.data())) throw std::runtime_error("Cannot create test directory");
        path_ = name;
    }
    ~TemporaryDirectory()
    {
        std::error_code error;
        std::filesystem::remove_all(path_, error);
    }
    TemporaryDirectory(const TemporaryDirectory&) = delete;
    TemporaryDirectory& operator=(const TemporaryDirectory&) = delete;
    const std::filesystem::path& Path() const { return path_; }
private:
    std::filesystem::path path_;
};

inline void Require(bool condition, const char* message)
{
    if (!condition) throw std::runtime_error(message);
}

template<class Exception = std::exception, class Function>
void Reject(Function&& function, const char* message)
{
    try { function(); }
    catch (const Exception&) { return; }
    throw std::runtime_error(message);
}

} // namespace Scriptorium::Tests
