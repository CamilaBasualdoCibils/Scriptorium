#include "ChromiumRetriever.hpp"
#include "Retrieval/RetrieverWire.h"
#include "Retrieval/DomainPolicy.h"
#include "Retrieval/PageReadinessWire.h"
#include "Retrieval/RetrievalLogging.h"

#include <atomic>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <memory>
#include <thread>

#ifdef SCRIPTORIUM_CHROMIUM
#include <cerrno>
#include "ChromiumNetwork.hpp"
#include <fcntl.h>
#include <signal.h>
#include <spawn.h>
#include <sys/wait.h>
#include <sys/syscall.h>
#include <unistd.h>

#endif

namespace Scriptorium {
namespace {
#ifdef SCRIPTORIUM_CHROMIUM
std::filesystem::path BrowserPath()
{
    std::error_code error;
    const auto server = std::filesystem::read_symlink("/proc/self/exe", error);
    if (error) return {};
    const auto prefix = server.parent_path().parent_path();
    const auto installed = prefix / SCRIPTORIUM_CHROMIUM_INSTALL;
    if (access(installed.c_str(), X_OK) == 0) return installed;
    const std::filesystem::path build = SCRIPTORIUM_CHROMIUM_BUILD;
    if (prefix == build.parent_path().parent_path() && access(build.c_str(), X_OK) == 0) return build;
    return {};
}

bool NamespacesAvailable()
{
    static const bool available = [] {
        std::string command[]{"/usr/bin/unshare", "--user", "--map-current-user", "--net",
            "--pid", "--fork", "--kill-child", "--mount-proc", "/usr/bin/true"};
        char* arguments[]{command[0].data(), command[1].data(), command[2].data(),
            command[3].data(), command[4].data(), command[5].data(), command[6].data(),
            command[7].data(), command[8].data(), nullptr};
        char* environment[]{nullptr};
        posix_spawn_file_actions_t actions;
        if (posix_spawn_file_actions_init(&actions)) return false;
        const int setup = posix_spawn_file_actions_addopen(&actions, STDERR_FILENO, "/dev/null", O_WRONLY, 0);
        pid_t probe{};
        const int started = setup ? setup :
            posix_spawn(&probe, arguments[0], &actions, nullptr, arguments, environment);
        posix_spawn_file_actions_destroy(&actions);
        if (started) return false;
        int status{};
        pid_t waited;
        do { waited = waitpid(probe, &status, 0); } while (waited < 0 && errno == EINTR);
        return waited == probe && WIFEXITED(status) && WEXITSTATUS(status) == 0;
    }();
    return available;
}

struct Profile {
    char path[40]{"/tmp/scriptorium-cef-XXXXXX"};
    bool created = mkdtemp(path) != nullptr;
    ~Profile()
    {
        if (created)
        {
            std::error_code ignored;
            std::filesystem::remove_all(path, ignored);
        }
    }
};

// Let unshare reap its namespace init before deleting the working profile.
void StopRenderer(pid_t launcher)
{
    const auto base = "/proc/" + std::to_string(launcher);
    const auto children = base + "/task/" + std::to_string(launcher) + "/children";
    pid_t child{};
    if (std::ifstream(children) >> child)
    {
        const auto descriptor = syscall(SYS_pidfd_open, child, 0);
        if (descriptor >= 0)
        {
            pid_t current{};
            const bool sameChild = (std::ifstream(children) >> current) && current == child;
            const bool killed = sameChild && syscall(SYS_pidfd_send_signal, descriptor, SIGKILL, nullptr, 0) == 0;
            close(descriptor);
            if (killed) return;
        }
    }
    // If unshare has not forked, no renderer has opened the profile yet.
    kill(launcher, SIGKILL);
}

RetrieverResult Render(const std::filesystem::path& executable, const RetrieverRequest& request, bool fixture)
{
    Profile profile;
    using File = std::unique_ptr<FILE, int(*)(FILE*)>;
    File input(tmpfile(), fclose), output(tmpfile(), fclose);
    if (!profile.created || !input || !output)
        return RetrieverError{RetrievalCode::Unavailable, "Cannot create Chromium private storage."};
    const auto origin = BrowserNetwork::ParseOrigin(request.url);
    if (!origin) return RetrieverError{RetrievalCode::InvalidRequest, "Invalid browser origin."};
    BrowserNetwork::RelayServer relay(std::filesystem::path(profile.path) / "network.sock", *origin, fixture);
    if (!relay.Ready()) return RetrieverError{relay.Restricted() ? RetrievalCode::AccessDenied : RetrievalCode::DnsFailure,
        "Chromium could not establish an allowed network destination."};
    if (request.interactionScope) std::ofstream(std::filesystem::path(profile.path) / "interaction-enabled");
    Json::StreamWriterBuilder writer;
    writer["indentation"] = "";
    auto payload = EncodeRequest(request, fixture);
    payload["inspectDocument"] = static_cast<bool>(request.inspectDocument);
    payload["readiness"] = EncodePageReadiness(request.readiness.value_or(PageReadinessPolicy{}));
    const auto raw = Json::writeString(writer, payload);
    if (fwrite(raw.data(), 1, raw.size(), input.get()) != raw.size() || fflush(input.get()) != 0)
        return RetrieverError{RetrievalCode::Unavailable, "Cannot stage Chromium document."};
    rewind(input.get());
    posix_spawn_file_actions_t actions;
    if (posix_spawn_file_actions_init(&actions))
        return RetrieverError{RetrievalCode::Unavailable, "Cannot prepare Chromium subprocess."};
    int setup = posix_spawn_file_actions_adddup2(&actions, fileno(input.get()), STDIN_FILENO);
    if (!setup) setup = posix_spawn_file_actions_adddup2(&actions, fileno(output.get()), STDOUT_FILENO);
    if (!setup) setup = posix_spawn_file_actions_addclosefrom_np(&actions, 3);
    std::string program = executable.string();
    std::string launcher = "/usr/bin/unshare";
    std::string user = "--user", mapping = "--map-current-user", network = "--net";
    std::string pidNamespace = "--pid", fork = "--fork", reap = "--kill-child";
    std::string proc = "--mount-proc", caps = "--keep-caps";
    char* argv[]{launcher.data(), user.data(), mapping.data(), caps.data(), network.data(), pidNamespace.data(),
        fork.data(), reap.data(), proc.data(), program.data(), profile.path, nullptr};
    std::string home = std::string("HOME=") + profile.path;
    std::string path = "PATH=/usr/bin:/bin";
    char* environment[]{home.data(), path.data(), nullptr};
    pid_t pid{};
    const int spawned = setup ? setup : posix_spawn(&pid, launcher.c_str(), &actions, nullptr, argv, environment);
    posix_spawn_file_actions_destroy(&actions);
    if (spawned)
        return RetrieverError{RetrievalCode::Unavailable, "Cannot launch isolated Chromium.",
            {}, {}, std::error_code(spawned, std::generic_category())};
    std::optional<RetrieverResponse> document;
    auto deadline = request.deadline;
    auto& interactions = HumanInteractionManager::Instance();
    std::optional<std::string> interaction;
    std::optional<std::chrono::steady_clock::time_point> humanStarted;
    struct CleanupInteraction {
        HumanInteractionManager& manager;
        std::optional<std::string>& id;
        ~CleanupInteraction() { if (id) manager.Finish(*id, HumanInteractionState::Failed); }
    } cleanup{interactions, interaction};
    const std::filesystem::path profileDirectory(profile.path);
    const auto admittedRequests = [&] {
        unsigned count{};
        std::ifstream input(profileDirectory / "requests-used");
        if (!(input >> count) || count > request.maxRequests) return 0u;
        return count;
    };
    const auto beginInteraction = [&]() {
        if (interaction) return true;
        if (!request.interactionScope) return false;
        InteractionResource resource;
        resource.frame = [profileDirectory]() -> std::optional<std::string> {
            std::ifstream file(profileDirectory / "frame.bmp", std::ios::binary | std::ios::ate);
            if (!file || file.tellg() != 54 + 800 * 600 * 4) return {};
            file.seekg(0);
            std::string pixels(54 + 800 * 600 * 4, '\0');
            if (!file.read(pixels.data(), pixels.size())) return {};
            return pixels;
        };
        resource.input = [profileDirectory](const Json::Value& event) {
            const auto destination = profileDirectory / "input-event";
            if (std::filesystem::exists(destination)) return false;
            const auto staged = profileDirectory / "input-staged";
            std::ofstream output(staged, std::ios::binary);
            output << Json::writeString(Json::StreamWriterBuilder{}, event);
            output.close();
            std::error_code error;
            std::filesystem::rename(staged, destination, error);
            return !error;
        };
        interaction = interactions.Request(*request.interactionScope, origin->Base(), std::move(resource));
        if (!interaction) return false;
        humanStarted = std::chrono::steady_clock::now();
        deadline = *humanStarted + std::chrono::minutes(5);
        std::ofstream(profileDirectory / "interaction-deadline") << deadline.time_since_epoch().count();
        std::ofstream(profileDirectory / "interactive");
        return true;
    };
    int status{};
    for (;;)
    {
        const auto waited = waitpid(pid, &status, WNOHANG);
        if (waited == pid) break;
        if (waited < 0 && errno != EINTR)
            return RetrieverError{RetrievalCode::Unavailable, "Cannot wait for Chromium."};
        if (request.cancellation.stop_requested() || std::chrono::steady_clock::now() >= deadline)
        {
            StopRenderer(pid);
            while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {}
            const bool cancelled = request.cancellation.stop_requested();
            RetrieverError error{cancelled ? RetrievalCode::Cancelled : RetrievalCode::Timeout,
                cancelled ? "Chromium retrieval cancelled." : "Chromium retrieval timed out."};
            error.requestsUsed = admittedRequests();
            return error;
        }
        if (interaction)
        {
            const auto state = interactions.Inspect(request.interactionScope->owner, *interaction);
            if (!state || !HumanInteractionManager::Active(state->state))
            {
                StopRenderer(pid);
                while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {}
                return RetrieverError{state && state->state == HumanInteractionState::Expired
                    ? RetrievalCode::Timeout : RetrievalCode::Cancelled, "Human interaction ended."};
            }
        }
        const auto received = std::filesystem::path(profile.path) / "document";
        if (std::ifstream file(received, std::ios::binary); file)
        {
            bool approved = false;
            Json::Value message;
            if (Json::Reader().parse(file, message, false))
            {
                try
                {
                    auto decoded = DecodeResult(message);
                    if (auto* error = std::get_if<RetrieverError>(&decoded))
                    {
                        StopRenderer(pid);
                        while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {}
                        return *error;
                    }
                    auto mapped = MapHttpResponse(std::get<RetrieverResponse>(std::move(decoded)), false);
                    std::optional<RetrieverError> failure;
                    if (auto* error = std::get_if<RetrieverError>(&mapped)) failure = *error;
                    else
                    {
                        document = std::get<RetrieverResponse>(std::move(mapped));
                        if (request.inspectDocument) failure = request.inspectDocument(*document);
                        if (failure) failure->requestsUsed = document->requestsUsed;
                        approved = !failure;
                    }
                    if (failure && failure->code == RetrievalCode::VerificationRequired && beginInteraction())
                    {
                        // The original document is released only after the owner
                        // attaches. The helper remains the same browser.
                        while (std::chrono::steady_clock::now() < deadline && !request.cancellation.stop_requested())
                        {
                            const auto state = interactions.Inspect(request.interactionScope->owner, *interaction);
                            if (!state || !HumanInteractionManager::Active(state->state)) break;
                            if (state->state == HumanInteractionState::InProgress) { approved = true; break; }
                            std::this_thread::sleep_for(std::chrono::milliseconds(25));
                        }
                        if (approved) failure.reset();
                        else
                        {
                            const auto state = interactions.Inspect(request.interactionScope->owner, *interaction);
                            const bool expired = std::chrono::steady_clock::now() >= deadline ||
                                (state && state->state == HumanInteractionState::Expired);
                            failure = RetrieverError{expired ? RetrievalCode::Timeout : RetrievalCode::Cancelled,
                                expired ? "Human interaction expired." : "Human interaction cancelled."};
                        }
                    }
                    if (failure)
                    {
                        StopRenderer(pid);
                        while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {}
                        return *failure;
                    }
                }
                catch (const std::exception&) {}
            }
            file.close();
            std::filesystem::remove(received);
            if (!approved)
            {
                StopRenderer(pid);
                while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {}
                return RetrieverError{RetrievalCode::InvalidResponse, "Chromium document inspection failed."};
            }
            if (request.inspectDocument) std::ofstream(std::filesystem::path(profile.path) / "document-approved");
        }
        const auto snapshot = std::filesystem::path(profile.path) / "snapshot";
        if (std::ifstream file(snapshot, std::ios::binary); file)
        {
            Json::Value message;
            Json::Value decision;
            try
            {
                if (!Json::Reader().parse(file, message, false) || !message["renderedHtml"].isString())
                    throw std::runtime_error("Invalid snapshot.");
                const auto markup = message["renderedHtml"].asString();
                if (markup.size() > request.maxBytes)
                    decision = EncodeResult(RetrieverError{RetrievalCode::ResponseTooLarge, "Browser snapshot exceeds the byte budget."});
                else
                {
                    auto decoded = DecodeResult(message);
                    auto& response = std::get<RetrieverResponse>(decoded);
                    response.renderedHtml = markup;
                    if (request.inspectDocument)
                        if (auto failure = request.inspectDocument(response))
                        {
                            if (failure->code != RetrievalCode::VerificationRequired || !beginInteraction())
                                decision = EncodeResult(*failure);
                            else
                            {
                                // A challenged snapshot cannot satisfy readiness.
                                decision["waiting"] = true;
                            }
                        }
                }
            }
            catch (const std::exception&)
            {
                decision = EncodeResult(RetrieverError{RetrievalCode::InvalidResponse, "Browser snapshot classification failed."});
            }
            file.close();
            std::filesystem::remove(snapshot);
            const auto staged = std::filesystem::path(profile.path) / "snapshot-decision-staged";
            {
                std::ofstream output(staged, std::ios::binary);
                output << Json::writeString(writer, decision);
            }
            std::filesystem::rename(staged, std::filesystem::path(profile.path) / "snapshot-decision");
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    if (!WIFEXITED(status) || WEXITSTATUS(status))
        return RetrieverError{RetrievalCode::Unavailable, "Chromium failed to start or render inside its sandbox."};
    if (fseek(output.get(), 0, SEEK_END) != 0)
        return RetrieverError{RetrievalCode::InvalidResponse, "Cannot read Chromium output."};
    const auto length = ftell(output.get());
    if (length <= 0) return RetrieverError{RetrievalCode::InvalidResponse, "Chromium returned no HTML."};
    if (static_cast<std::size_t>(length) > 100 * 1024 * 1024)
        return RetrieverError{RetrievalCode::ResponseTooLarge, "Rendered HTML exceeds the response budget."};
    rewind(output.get());
    std::string html(length, '\0');
    if (fread(html.data(), 1, html.size(), output.get()) != html.size())
        return RetrieverError{RetrievalCode::InvalidResponse, "Incomplete Chromium output."};
    try
    {
        Json::Value result;
        if (!Json::Reader().parse(html, result, false)) throw std::runtime_error("Invalid browser result.");
        auto decoded = DecodeResult(result);
        if (auto* error = std::get_if<RetrieverError>(&decoded)) return *error;
        auto response = std::get<RetrieverResponse>(std::move(decoded));
        if (result["renderedHtml"].isString()) response.renderedHtml = result["renderedHtml"].asString();
        if (!response.renderedHtml || response.renderedHtml->size() > request.maxBytes)
            return RetrieverError{RetrievalCode::ResponseTooLarge, "Rendered HTML exceeds the response budget."};
        auto mapped = MapHttpResponse(std::move(response), false);
        if (auto* page = std::get_if<RetrieverResponse>(&mapped); page && request.inspectDocument && !document)
            if (auto failure = request.inspectDocument(*page))
            {
                failure->requestsUsed = page->requestsUsed;
                return *failure;
            }
        if (interaction && std::holds_alternative<RetrieverResponse>(mapped))
        {
            interactions.Finish(*interaction, HumanInteractionState::Completed);
            if (humanStarted && request.onHumanWait)
                request.onHumanWait(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - *humanStarted));
        }
        return mapped;
    }
    catch (const std::exception&) { return RetrieverError{RetrievalCode::InvalidResponse, "Invalid Chromium response."}; }
}
#endif
}

bool ChromiumAvailable()
{
#ifdef SCRIPTORIUM_CHROMIUM
    return !BrowserPath().empty() && geteuid() != 0 && NamespacesAvailable();
#else
    return false;
#endif
}

ChromiumRetriever::ChromiumRetriever(bool fixture) : fixture_(fixture) {}

RetrieverResult ChromiumRetriever::Retrieve(const RetrieverRequest& request) const
{
    if (request.allowRedirect)
        return RetrieverError{RetrievalCode::UnsupportedCapability, "Chromium cannot execute a caller-defined redirect policy."};
    for (const auto& [name, value] : request.headers)
        if ((name != "Accept" && name != "accept" &&
             !(request.documentOnly && name == "User-Agent")) || value.find_first_of("\r\n") != std::string::npos)
            return RetrieverError{RetrievalCode::UnsupportedCapability, "Chromium accepts only supported document headers."};
    if (request.method != "GET" || !request.body.empty() || request.revalidate)
        return RetrieverError{RetrievalCode::UnsupportedCapability, "Chromium supports ordinary GET documents."};
#ifdef SCRIPTORIUM_CHROMIUM
    if (request.cancellation.stop_requested())
        return RetrieverError{RetrievalCode::Cancelled, "Chromium retrieval cancelled."};
    if (std::chrono::steady_clock::now() >= request.deadline)
        return RetrieverError{RetrievalCode::Timeout, "Chromium retrieval timed out."};
    const auto executable = BrowserPath();
    if (executable.empty() || !ChromiumAvailable())
        return RetrieverError{RetrievalCode::Unavailable, "Chromium requires its packaged runtime and permission to create Linux user, network and PID namespaces."};

    static std::atomic_flag active;
    if (active.test_and_set())
        return RetrieverError{RetrievalCode::RateLimited, "Chromium is already rendering a document."};
    struct Release {
        std::atomic_flag& flag;
        ~Release() { flag.clear(); }
    } release{active};
    const auto started = std::chrono::steady_clock::now();
    if (request.readiness && !DecodePageReadiness(EncodePageReadiness(*request.readiness)))
        return RetrieverError{RetrievalCode::InvalidRequest, "Invalid browser readiness rules."};
    if (!request.maxRequests)
        return RetrieverError{RetrievalCode::RequestBudgetExceeded, "Browser request budget exhausted."};
    if (!request.maxBytes || request.maxBytes > 16 * 1024 * 1024)
        return RetrieverError{RetrievalCode::InvalidRequest, "Invalid browser response budget."};
    const auto origin = BrowserNetwork::ParseOrigin(request.url);
    if (!origin) return RetrieverError{RetrievalCode::InvalidRequest, "Invalid browser origin."};
    DomainPolicy::Lease lease(origin->host, fixture_, request.requestInterval);
    if (!lease) return RetrieverError{RetrievalCode::RateLimited, "Domain retrieval is busy or rate limited."};
    LogRetrievalConfiguration("Chromium native navigation", request);
    auto rendered = Render(executable, request, fixture_);
    if (const auto* error = std::get_if<RetrieverError>(&rendered); error && error->retryAfter)
        lease.Backoff(*error->retryAfter);
    if (auto* response = std::get_if<RetrieverResponse>(&rendered))
        response->elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - started);
    return rendered;
#else
    return RetrieverError{RetrievalCode::Unavailable, "Chromium support is unavailable in this build."};
#endif
}
}
