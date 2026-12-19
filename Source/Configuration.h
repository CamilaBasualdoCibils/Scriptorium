#pragma once

#include <cstdint>
#include <filesystem>
#include <string>

namespace Scriptorium {

enum class DatabaseProvider { SQLite };
enum class ContentStoreProvider { Filesystem };

struct ServerConfiguration {
    std::string host = "0.0.0.0";
    std::uint16_t port = 8787;
    std::filesystem::path webRoot;
};

struct DatabaseConfiguration {
    DatabaseProvider provider = DatabaseProvider::SQLite;
    std::filesystem::path path = "/Config/scriptorium.db";
};

struct ContentStoreConfiguration {
    ContentStoreProvider provider = ContentStoreProvider::Filesystem;
    std::filesystem::path path = "/Library";
};

struct ApplicationConfiguration {
    ServerConfiguration server;
    DatabaseConfiguration database;
    ContentStoreConfiguration contentStore;
    std::filesystem::path cachePath = "/Cache";

    // Both explicit and bundled files are required. Relative values use cwd,
    // not the directory of the TOML file.
    static ApplicationConfiguration Load(const std::filesystem::path& file,
                                         const std::filesystem::path& defaultWebRoot);
};

std::filesystem::path ApplicationShareDirectory(const char* executable);
std::filesystem::path SelectConfigurationFile(int argc, char** argv,
                                              const std::filesystem::path& shareDirectory);
void InitializeStorageDirectories(const ApplicationConfiguration& config);

} // namespace Scriptorium
