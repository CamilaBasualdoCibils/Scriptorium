#include "Configuration.h"

#include <toml++/toml.hpp>

#include <algorithm>
#include <arpa/inet.h>
#include <charconv>
#include <cstdlib>
#include <stdexcept>
#include <string_view>

namespace Scriptorium {
namespace {
namespace fs = std::filesystem;

template<class T>
T Read(const toml::table& table, std::string_view section, std::string_view key, T fallback)
{
    const auto* group = table.get(section);
    if (!group)
        return fallback;
    const auto* fields = group->as_table();
    if (!fields)
        throw std::runtime_error("Expected TOML table [" + std::string(section) + "]");
    if (const auto* node = fields->get(key))
    {
        if (const auto value = node->value_exact<T>())
            return *value;
        throw std::runtime_error("Invalid value for " + std::string(section) + "." + std::string(key));
    }
    return fallback;
}

const char* Override(const char* name)
{
    return std::getenv(name);
}

bool HasControl(std::string_view value)
{
    return std::ranges::any_of(value, [](unsigned char c) { return c < 32 || c == 127; });
}

fs::path ResolvePath(const std::string& value, std::string_view key)
{
    if (value.empty() || HasControl(value))
        throw std::runtime_error("Invalid path for " + std::string(key));
    return fs::absolute(fs::path(value)).lexically_normal();
}

std::uint16_t ValidatePort(std::int64_t port)
{
    if (port < 1 || port > 65535)
        throw std::runtime_error("server.port must be an integer from 1 to 65535");
    return static_cast<std::uint16_t>(port);
}

// Detect containment component-wise, not using string prefixes. The static
// tree must never contain mutable private storage (or be inside that storage).
bool Contains(const fs::path& parent, const fs::path& child)
{
    auto i = parent.begin();
    auto j = child.begin();
    for (; i != parent.end() && j != child.end(); ++i, ++j)
        if (*i != *j) return false;
    return i == parent.end();
}

void RequireSeparate(const fs::path& first, const fs::path& second, std::string_view description)
{
    const auto a = fs::weakly_canonical(first);
    const auto b = fs::weakly_canonical(second);
    if (Contains(a, b) || Contains(b, a))
        throw std::runtime_error("Overlapping storage paths: " + std::string(description));
}
} // namespace

ApplicationConfiguration ApplicationConfiguration::Load(const fs::path& file, const fs::path& defaultWebRoot)
{
    toml::table table;
    try
    {
        table = toml::parse_file(file.string());
    }
    catch (const toml::parse_error& error)
    {
        throw std::runtime_error("Cannot read configuration " + file.string() + ": " + std::string(error.description()));
    }

    ApplicationConfiguration config;
    config.server.host = Read(table, "server", "host", config.server.host);
    auto port = Read<std::int64_t>(table, "server", "port", config.server.port);
    // Reject invalid TOML port values even if an override is present.
    ValidatePort(port);
    auto web = Read(table, "server", "web_root", defaultWebRoot.string());
    if (const auto* host = Override("SCRIPTORIUM_HOST")) config.server.host = host;
    if (const auto* value = Override("SCRIPTORIUM_PORT"))
    {
        const std::string_view text(value);
        const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), port);
        if (error != std::errc{} || end != text.data() + text.size())
            throw std::runtime_error("Invalid SCRIPTORIUM_PORT");
    }
    if (const auto* value = Override("SCRIPTORIUM_WEB_ROOT")) web = value;
    in_addr ipv4{};
    in6_addr ipv6{};
    if (config.server.host.empty() || HasControl(config.server.host) ||
        (::inet_pton(AF_INET, config.server.host.c_str(), &ipv4) != 1 &&
         ::inet_pton(AF_INET6, config.server.host.c_str(), &ipv6) != 1))
        throw std::runtime_error("Invalid server.host (expected an IPv4 or IPv6 address)");
    config.server.port = ValidatePort(port);
    config.server.webRoot = ResolvePath(web, "server.web_root");

    if (Read(table, "database", "provider", std::string("sqlite")) != "sqlite")
        throw std::runtime_error("Unsupported database.provider (expected sqlite)");
    if (Read(table, "content_store", "provider", std::string("filesystem")) != "filesystem")
        throw std::runtime_error("Unsupported content_store.provider (expected filesystem)");

    config.database.path = ResolvePath(Read(table, "database", "path", config.database.path.string()), "database.path");
    config.contentStore.path = ResolvePath(Read(table, "content_store", "path", config.contentStore.path.string()), "content_store.path");
    config.cachePath = ResolvePath(Read(table, "cache", "path", config.cachePath.string()), "cache.path");

    if (config.database.path.filename().empty() || config.database.path == config.database.path.root_path() ||
        config.contentStore.path == config.contentStore.path.root_path() || config.cachePath == config.cachePath.root_path())
        throw std::runtime_error("Invalid database, content store or cache path");

    const auto databaseDirectory = config.database.path.parent_path();
    RequireSeparate(databaseDirectory, config.contentStore.path, "database and content store");
    RequireSeparate(databaseDirectory, config.cachePath, "database and cache");
    RequireSeparate(config.contentStore.path, config.cachePath, "content store and cache");
    RequireSeparate(config.server.webRoot, config.contentStore.path, "web root and content store");
    RequireSeparate(config.server.webRoot, databaseDirectory, "web root and database");
    RequireSeparate(config.server.webRoot, config.cachePath, "web root and cache");
    return config;
}

fs::path ApplicationShareDirectory(const char* executable)
{
    std::error_code error;
    auto path = fs::read_symlink("/proc/self/exe", error);
    if (error) path = fs::absolute(executable);
    return path.parent_path().parent_path() / "share/scriptorium";
}

fs::path SelectConfigurationFile(int argc, char** argv, const fs::path& shareDirectory)
{
    if (argc == 1)
        return shareDirectory / "config.toml";
    if (argc == 3 && std::string_view(argv[1]) == "--config" && *argv[2])
        return fs::absolute(argv[2]);
    throw std::runtime_error("Usage: scriptorium [--config <path>]");
}

void InitializeStorageDirectories(const ApplicationConfiguration& config)
{
    for (const auto& path : {config.database.path.parent_path(), config.cachePath})
    {
        fs::create_directories(path);
        if (!fs::is_directory(path))
            throw std::runtime_error("Storage directory is unavailable: " + path.string());
    }
    const auto status = fs::symlink_status(config.database.path);
    if (fs::exists(status) && !fs::is_regular_file(status))
        throw std::runtime_error("Database path is not a regular file: " + config.database.path.string());
}
} // namespace Scriptorium
