#include "InteractionController.h"
#include "Interactions/HumanInteractionManager.h"

namespace Scriptorium {
namespace {
using namespace drogon;
void Reply(const AdviceCallback& respond, Json::Value value, HttpStatusCode code = k200OK)
{
    auto response = HttpResponse::newHttpJsonResponse(value);
    response->setStatusCode(code);
    response->addHeader("Cache-Control", "no-store");
    respond(response);
}
Json::Value Serialize(const HumanInteraction& item)
{
    Json::Value result;
    result["id"] = item.id;
    result["operationId"] = item.scope.operation;
    result["source"] = item.scope.source;
    result["origin"] = item.origin;
    result["type"] = "verification";
    result["prompt"] = "Human verification required";
    result["state"] = std::string(InteractionStateName(item.state));
    const auto now = std::chrono::steady_clock::now();
    result["ageSeconds"] = Json::Int64(std::chrono::duration_cast<std::chrono::seconds>(now - item.created).count());
    result["remainingSeconds"] = Json::Int64(std::max<std::int64_t>(0,
        std::chrono::duration_cast<std::chrono::seconds>(item.expires - now).count()));
    return result;
}
}
bool HandleInteraction(const drogon::HttpRequestPtr& request, const drogon::AdviceCallback& respond)
{
    using namespace drogon;
    constexpr std::string_view root = "/api/v1/interactions";
    const auto path = request->path();
    if (path != root && !path.starts_with(std::string(root) + "/")) return false;
    const auto owner = request->getHeader("x-scriptorium-interaction-owner");
    const auto controller = request->getHeader("x-scriptorium-controller");
    auto& manager = HumanInteractionManager::Instance();
    if (!request->getPeerAddr().isLoopbackIp() || !HumanInteractionManager::ValidOwner(owner))
    {
        Reply(respond, Json::Value("Local session required"), k403Forbidden);
        return true;
    }
    if (path == root && request->method() == Get)
    {
        Json::Value result(Json::arrayValue);
        for (const auto& entry : manager.List(owner)) result.append(Serialize(entry));
        Reply(respond, result);
        return true;
    }
    if (path == root) { Reply(respond, {}, k405MethodNotAllowed); return true; }
    const auto suffix = path.substr(root.size() + 1);
    const auto slash = suffix.find('/');
    const auto id = suffix.substr(0, slash);
    const auto action = slash == std::string::npos ? "" : suffix.substr(slash + 1);
    const auto item = manager.Inspect(owner, id);
    if (!item) { Reply(respond, {}, k404NotFound); return true; }
    if (action.empty() && request->method() == Get)
        Reply(respond, Serialize(*item));
    else if (action == "frame" && request->method() == Get)
    {
        if (auto frame = manager.Frame(owner, id, controller))
        {
            auto response = HttpResponse::newHttpResponse();
            response->setContentTypeString("image/bmp");
            response->addHeader("Cache-Control", "no-store");
            response->setBody(std::move(*frame));
            respond(response);
        }
        else Reply(respond, {}, k404NotFound);
    }
    else if (request->method() == Post)
    {
        bool success = false;
        if (action == "claim") success = manager.Claim(owner, id, controller);
        else if (action == "release") success = manager.Release(owner, id, controller);
        else if (action == "cancel") success = manager.Cancel(owner, id);
        else if (action == "input")
            if (const auto input = request->getJsonObject()) success = manager.Input(owner, id, controller, *input);
        Reply(respond, {}, success ? k200OK : k409Conflict);
    }
    else Reply(respond, {}, k405MethodNotAllowed);
    return true;
}
}
