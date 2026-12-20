#pragma once

#include <drogon/HttpClient.h>

#include <future>
#include <stop_token>

namespace Scriptorium {

// Wait only on a dedicated discovery worker. The local deadline also
// covers application shutdown, when socket timers may no longer run.
inline std::pair<drogon::ReqResult, drogon::HttpResponsePtr> WaitForDiscoveryHttp(
    const drogon::HttpClientPtr& client, const drogon::HttpRequestPtr& request, double seconds, std::stop_token stop)
{
    using Reply = std::pair<drogon::ReqResult, drogon::HttpResponsePtr>;
    if (stop.stop_requested() || seconds <= 0) return {drogon::ReqResult::Timeout, {}};
    auto promise = std::make_shared<std::promise<Reply>>();
    auto reply = promise->get_future();
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::duration<double>(seconds);
    client->sendRequest(request, [promise](auto result, const auto& response) {
        promise->set_value({result, response});
    }, seconds);
    while (!stop.stop_requested() && std::chrono::steady_clock::now() < deadline)
    {
        if (reply.wait_for(std::chrono::milliseconds(50)) == std::future_status::ready) return reply.get();
    }
    return {drogon::ReqResult::Timeout, {}};
}

} // namespace Scriptorium
