#include "Configuration.h"
#include "TestSupport.h"

#include <spdlog/spdlog.h>
#include <fstream>

namespace Scriptorium::Tests {
namespace fs = std::filesystem;

void Run(const fs::path& source)
{
    TemporaryDirectory temporary;
    const auto web = temporary.Path() / "web";
    // Ignore external overrides so the test verifies the bundled defaults.
    ::unsetenv("SCRIPTORIUM_HOST");
    ::unsetenv("SCRIPTORIUM_PORT");
    ::unsetenv("SCRIPTORIUM_WEB_ROOT");

    const auto defaults = ApplicationConfiguration::Load(source / "config.toml", web);
    Require(defaults.database.path == "/Config/scriptorium.db", "Wrong default DB path");
    Require(defaults.contentStore.path == "/Library", "Wrong default store path");
    Require(defaults.cachePath == "/Cache", "Wrong default cache path");
    Require(defaults.server.host == "0.0.0.0", "Wrong deployment host");

    // Use the tracked development file, but resolve relative paths in a test cwd.
    fs::current_path(temporary.Path());
    const auto dev = ApplicationConfiguration::Load(source / "Development/config.toml", web);
    Require(dev.database.path == temporary.Path() / "Data/Config/scriptorium.db", "Wrong dev DB path");
    Require(dev.contentStore.path == temporary.Path() / "Data/Library", "Wrong dev store path");
    Require(dev.cachePath == temporary.Path() / "Data/Cache", "Wrong dev cache path");
    InitializeStorageDirectories(dev);
    Require(fs::is_directory(dev.database.path.parent_path()) && fs::is_directory(dev.cachePath), "Storage directories missing");

    ::setenv("SCRIPTORIUM_PORT", "9999", 1);
    ::setenv("SCRIPTORIUM_HOST", "127.0.0.2", 1);
    ::setenv("SCRIPTORIUM_WEB_ROOT", "alternate-web", 1);
    const auto overridden = ApplicationConfiguration::Load(source / "Development/config.toml", web);
    Require(overridden.server.port == 9999 && overridden.server.host == "127.0.0.2", "Server environment override failed");
    Require(overridden.server.webRoot == temporary.Path() / "alternate-web", "Web root override failed");
    ::setenv("SCRIPTORIUM_PORT", "bad", 1);
    Reject([&] { ApplicationConfiguration::Load(source / "Development/config.toml", web); }, "Invalid environment port accepted");
    ::unsetenv("SCRIPTORIUM_PORT");
    ::unsetenv("SCRIPTORIUM_HOST");
    ::unsetenv("SCRIPTORIUM_WEB_ROOT");

    const auto invalid = temporary.Path() / "invalid.toml";
    for (const auto* content : {"[server", "[server]\nport=0", "[server]\nport=65536",
                               "[server]\nport=1.5", "[database]\nprovider='postgres'",
                               "[content_store]\nprovider='s3'", "[cache]\npath=''",
                               "[cache]\npath=1", "[cache]\npath='/'",
                               "[content_store]\npath='./web'"})
    {
        std::ofstream(invalid) << content;
        Reject([&] { ApplicationConfiguration::Load(invalid, web); }, "Invalid config accepted");
    }
    Reject([&] { ApplicationConfiguration::Load(temporary.Path() / "missing.toml", web); }, "Missing config accepted");

    // Explicit config argument is independent of Debug/Release.
    char executable[] = "scriptorium";
    char flag[] = "--config";
    char relative[] = "invalid.toml";
    char* args[]{executable, flag, relative};
    Require(SelectConfigurationFile(3, args, web) == invalid, "Explicit config selection failed");
    Require(SelectConfigurationFile(1, args, web) == web / "config.toml", "Default config selection failed");
    fs::current_path(source);
    spdlog::info("Configuration tests passed");
}
} // namespace Scriptorium::Tests

int main(int argc, char** argv)
{
    try
    {
        Scriptorium::Tests::Require(argc == 2, "Missing source directory");
        Scriptorium::Tests::Run(std::filesystem::absolute(argv[1]));
        return EXIT_SUCCESS;
    }
    catch (const std::exception& error) { spdlog::error("{}", error.what()); return EXIT_FAILURE; }
}
