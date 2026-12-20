#include "InferenceSettingsController.h"
#include "Settings/InferenceProviderSettings.h"

#include <spdlog/spdlog.h>

namespace Scriptorium {
namespace {

using namespace drogon;

void Respond(const AdviceCallback& respond, const Json::Value& body, HttpStatusCode status)
{
    auto response = HttpResponse::newHttpJsonResponse(body);
    response->setStatusCode(status);
    response->addHeader("Cache-Control", "no-store");
    if (status == k405MethodNotAllowed) response->addHeader("Allow", "GET, PUT");
    respond(response);
}

void Error(const AdviceCallback& respond, HttpStatusCode status, const char* message)
{
    Json::Value body;
    body["error"] = message;
    Respond(respond, body, status);
}

} // namespace

void InferenceSettingsController::Handle(const HttpRequestPtr& request, const AdviceCallback& respond) const
{
    const auto method = request->method();
    if (method != Get && method != Put)
        return Error(respond, k405MethodNotAllowed, "Method not allowed.");

    const auto success = [respond, method](const orm::Result& rows) {
        if (rows.empty())
        {
            if (method == Put)
                return Error(respond, k409Conflict, "Inference settings changed elsewhere. Reload to edit the latest revision.");
            return Error(respond, k500InternalServerError, "Inference settings are unavailable.");
        }

        Json::Value body;
        body["revision"] = Json::Int64(rows[0]["revision"].as<std::int64_t>());
        Json::Reader reader;
        if (!reader.parse(rows[0]["providers"].as<std::string>(), body["providers"]))
            return Error(respond, k500InternalServerError, "Inference settings could not be read.");
        Respond(respond, body, k200OK);
    };
    const auto failure = [respond](const orm::DrogonDbException& error) {
        spdlog::error("Inference settings database operation failed: {}", error.base().what());
        Error(respond, k500InternalServerError, "Inference settings database operation failed.");
    };

    if (method == Get) return repository_.Get(success, failure);
    const auto settings = request->getJsonObject();
    if (!settings) return Error(respond, k400BadRequest, "Expected JSON settings.");
    try
    {
        ValidateInferenceProviderSettings(*settings);
    }
    catch (const std::invalid_argument& error)
    {
        return Error(respond, k400BadRequest, error.what());
    }
    Json::StreamWriterBuilder writer;
    writer["indentation"] = "";
    repository_.Save((*settings)["revision"].asInt64(), Json::writeString(writer, (*settings)["providers"]), success, failure);
}

} // namespace Scriptorium
