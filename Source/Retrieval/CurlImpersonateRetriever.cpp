#include "RetrieverWire.h"

#include <cstdio>
#include <filesystem>
#include <memory>
#include <thread>
#include <cerrno>
#include <fcntl.h>
#include <spawn.h>
#include <sys/wait.h>
#include <signal.h>
#include <unistd.h>

extern char** environ;

namespace Scriptorium {

namespace {

std::filesystem::path HelperPath()
{
#ifdef SCRIPTORIUM_CURL_IMPERSONATE
    std::error_code error;
    const auto executable = std::filesystem::read_symlink("/proc/self/exe", error);
    if (error) return {};
    const auto installed = executable.parent_path().parent_path() / SCRIPTORIUM_IMPERSONATE_INSTALL_HELPER;
    const auto installedLibrary = executable.parent_path().parent_path() / SCRIPTORIUM_IMPERSONATE_INSTALL_LIBRARY;
    if (std::filesystem::is_regular_file(installed) && std::filesystem::is_regular_file(installedLibrary)) return installed;
    const auto build = std::filesystem::path(SCRIPTORIUM_IMPERSONATE_BUILD_HELPER);
    // A staged or installed executable must not silently use another build.
    if (executable.parent_path().parent_path() == build.parent_path().parent_path() &&
        std::filesystem::is_regular_file(SCRIPTORIUM_IMPERSONATE_BUILD_LIBRARY)) return build;
#endif
    return {};
}

} // namespace

bool ImpersonateHelperAvailable()
{
    const auto path = HelperPath();
    return !path.empty() && access(path.c_str(), X_OK) == 0;
}

RetrieverResult RetrieveWithImpersonateHelper(const RetrieverRequest& request, bool fixture)
{
    const auto path = HelperPath();
    if (path.empty()) return RetrieverError{RetrievalCode::Unavailable, "curl-impersonate helper is unavailable."};
    using File = std::unique_ptr<FILE, int(*)(FILE*)>;
    File input(tmpfile(), fclose);
    File output(tmpfile(), fclose);
    if (!input || !output) return RetrieverError{RetrievalCode::Unavailable, "Cannot allocate helper transport."};
    // Files are anonymous and mode 0600; credentials never appear in argv.
    fcntl(fileno(input.get()), F_SETFD, FD_CLOEXEC);
    fcntl(fileno(output.get()), F_SETFD, FD_CLOEXEC);
    Json::StreamWriterBuilder writer;
    writer["indentation"] = "";
    const auto encoded = Json::writeString(writer, EncodeRequest(request, fixture));
    if (fwrite(encoded.data(), 1, encoded.size(), input.get()) != encoded.size() || fflush(input.get()) != 0)
        return RetrieverError{RetrievalCode::Unavailable, "Cannot write helper request."};
    rewind(input.get());
    posix_spawn_file_actions_t actions;
    if (posix_spawn_file_actions_init(&actions) != 0)
        return RetrieverError{RetrievalCode::Unavailable, "Cannot initialize helper process."};
    const int inputAction = posix_spawn_file_actions_adddup2(&actions, fileno(input.get()), STDIN_FILENO);
    const int outputAction = posix_spawn_file_actions_adddup2(&actions, fileno(output.get()), STDOUT_FILENO);
    const int errorAction = posix_spawn_file_actions_addopen(&actions, STDERR_FILENO, "/dev/null", O_WRONLY, 0);
    if (inputAction || outputAction || errorAction)
    {
        posix_spawn_file_actions_destroy(&actions);
        return RetrieverError{RetrievalCode::Unavailable, "Cannot configure helper process."};
    }
    auto executable = path.string();
    char* arguments[]{executable.data(), nullptr};
    pid_t pid{};
    const int spawned = posix_spawn(&pid, executable.c_str(), &actions, nullptr, arguments, environ);
    posix_spawn_file_actions_destroy(&actions);
    if (spawned != 0)
        return RetrieverError{RetrievalCode::Unavailable, "Cannot start curl-impersonate helper.",
            {}, {}, std::error_code(spawned, std::generic_category())};
    int status{};
    while (true)
    {
        const auto waited = waitpid(pid, &status, WNOHANG);
        if (waited == pid) break;
        if (waited < 0 && errno != EINTR)
            return RetrieverError{RetrievalCode::Unavailable, "Cannot wait for curl-impersonate helper."};
        if (request.cancellation.stop_requested() || std::chrono::steady_clock::now() >= request.deadline)
        {
            kill(pid, SIGKILL);
            while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {}
            return RetrieverError{request.cancellation.stop_requested() ? RetrievalCode::Cancelled : RetrievalCode::Timeout,
                request.cancellation.stop_requested() ? "Retrieval cancelled." : "Retrieval timed out."};
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    if (!WIFEXITED(status) || WEXITSTATUS(status) != 0)
        return RetrieverError{RetrievalCode::Unavailable, "curl-impersonate helper failed."};
    if (fseek(output.get(), 0, SEEK_END) != 0 || ftell(output.get()) > 34 * 1024 * 1024)
        return RetrieverError{RetrievalCode::InvalidResponse, "Oversized helper response."};
    rewind(output.get());
    std::string body;
    char buffer[8192];
    while (const auto bytes = fread(buffer, 1, sizeof(buffer), output.get())) body.append(buffer, bytes);
    try
    {
        Json::CharReaderBuilder reader;
        std::unique_ptr<Json::CharReader> parser(reader.newCharReader());
        Json::Value response;
        if (!parser->parse(body.data(), body.data() + body.size(), &response, nullptr))
            return RetrieverError{RetrievalCode::InvalidResponse, "Invalid helper response."};
        return DecodeResult(response);
    }
    catch (const std::exception&)
    {
        return RetrieverError{RetrievalCode::InvalidResponse, "Invalid helper response."};
    }
}

Retrieve MakeCurlImpersonateRetriever(bool fixture)
{
    return MakeCurlBackend(true, fixture);
}

} // namespace Scriptorium
