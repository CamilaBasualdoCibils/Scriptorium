#include "Analysis.h"

#include <algorithm>
#include <stdexcept>
#include <utility>
#include <unordered_map>

namespace Scriptorium {
namespace {

Json::Value Message(const std::string& role, std::string content)
{
    Json::Value message;
    message["role"] = role;
    message["content"] = std::move(content);
    return message;
}

} // namespace

std::string CompactJson(const Json::Value& value)
{
    Json::StreamWriterBuilder writer;
    writer["indentation"] = "";
    return Json::writeString(writer, value);
}

AnalysisResult RunAnalysis(const AnalysisTask& task, const AnalysisModel& model,
                           const AnalysisLimits& limits, std::stop_token stop)
{
    const auto deadline = AnalysisClock::now() + limits.timeout;
    AnalysisResult result;
    auto failure = [&](std::string reason) {
        result.reason = std::move(reason);
        return result;
    };
    Json::Value messages(Json::arrayValue);
    Json::Value definitions(Json::arrayValue);
    const Json::Value noTools(Json::arrayValue);
    const Json::Value noFormat;
    messages.append(Message("system", task.objective));
    messages.append(Message("user", CompactJson(task.input)));
    for (const auto& tool : task.tools)
    {
        Json::Value definition;
        definition["type"] = "function";
        definition["function"]["name"] = tool.name;
        definition["function"]["description"] = tool.description;
        definition["function"]["parameters"] = tool.parameters;
        definitions.append(std::move(definition));
    }

    std::unordered_map<std::string, unsigned> repetitions;
    while (result.steps < limits.steps)
    {
        if (stop.stop_requested()) return failure("Analysis cancelled.");
        if (AnalysisClock::now() >= deadline) return failure("Analysis timed out.");
        const bool conclude = result.steps + 1 == limits.steps || result.toolCalls == limits.toolCalls;
        if (conclude) messages.append(Message("user", "Return only your conclusion using observed evidence."));
        if (CompactJson(messages).size() + CompactJson(definitions).size() +
            CompactJson(task.conclusionSchema).size() > limits.inputBytes)
            return failure("Analysis input budget exhausted.");

        Json::Value response;
        try
        {
            ++result.steps;
            response = model(messages, conclude ? noTools : definitions, conclude ? task.conclusionSchema : noFormat, deadline);
        }
        catch (const std::exception&)
        {
            if (stop.stop_requested()) return failure("Analysis cancelled.");
            return failure(AnalysisClock::now() >= deadline ? "Analysis timed out." : "Inference provider request failed.");
        }
        if (stop.stop_requested()) return failure("Analysis cancelled.");
        if (AnalysisClock::now() >= deadline) return failure("Analysis timed out.");
        if (!response.isObject() || CompactJson(response).size() > limits.outputBytes)
            return failure("Invalid or oversized inference response.");
        const auto& answer = std::as_const(response);
        const auto& calls = answer["tool_calls"];
        if (calls.isNull() || (calls.isArray() && calls.empty()))
        {
            Json::Value conclusion;
            Json::Reader reader;
            if (answer["content"].isString() && reader.parse(answer["content"].asString(), conclusion, false) &&
                task.validateConclusion(conclusion))
            {
                result.conclusion = std::move(conclusion);
                return result;
            }
            return failure("Inference returned an invalid conclusion.");
        }
        if (conclude || !calls.isArray() || calls.size() > limits.toolCalls - result.toolCalls)
            return failure("Analysis tool budget exceeded or invalid tool calls.");

        Json::Value assistant = Message("assistant", "");
        assistant["tool_calls"] = calls;
        messages.append(std::move(assistant));
        for (const auto& call : calls)
        {
            if (stop.stop_requested()) return failure("Analysis cancelled.");
            if (AnalysisClock::now() >= deadline) return failure("Analysis timed out.");
            if (!call.isObject() || !call["function"].isObject())
                return failure("Invalid tool request.");
            const auto& function = call["function"];
            if (!function["name"].isString() || !function["arguments"].isObject())
                return failure("Invalid tool arguments.");
            const auto name = function["name"].asString();
            const auto tool = std::ranges::find(task.tools, name, &AnalysisTool::name);
            if (tool == task.tools.end()) return failure("Unknown analysis tool.");
            const auto& arguments = function["arguments"];
            if (++repetitions[name + CompactJson(arguments)] > 2)
                return failure("Repeated analysis tool request.");
            try
            {
                ++result.toolCalls;
                auto message = Message("tool", CompactJson(tool->execute(arguments)));
                message["tool_name"] = name;
                messages.append(std::move(message));
            }
            catch (const std::exception&)
            {
                return failure("Tool request exceeded its allowed scope or had invalid arguments.");
            }
        }
    }
    return failure("Analysis step budget exhausted.");
}

} // namespace Scriptorium
