#pragma once

#include <json/json.h>

#include <chrono>
#include <functional>
#include <optional>
#include <stop_token>
#include <string>
#include <vector>

namespace Scriptorium {

using AnalysisClock = std::chrono::steady_clock;
using AnalysisDeadline = AnalysisClock::time_point;

struct AnalysisTool {
    std::string name;
    std::string description;
    Json::Value parameters;
    // The handler validates its input against the task's scope.
    std::function<Json::Value(const Json::Value&)> execute;
};

struct AnalysisTask {
    std::string objective;
    Json::Value input;
    std::vector<AnalysisTool> tools;
    Json::Value conclusionSchema;
    std::function<bool(const Json::Value&)> validateConclusion;
};

struct AnalysisLimits {
    unsigned steps{10};
    unsigned toolCalls{20};
    std::chrono::seconds timeout{120};
    std::size_t inputBytes{20000};
    std::size_t outputBytes{16000};
};

struct AnalysisResult {
    std::optional<Json::Value> conclusion;
    std::string reason;
    unsigned steps{};
    unsigned toolCalls{};
};

using AnalysisModel = std::function<Json::Value(const Json::Value& messages, const Json::Value& tools,
    const Json::Value& format, AnalysisDeadline deadline)>;

AnalysisResult RunAnalysis(const AnalysisTask& task, const AnalysisModel& model,
                           const AnalysisLimits& limits, std::stop_token stop = {});
std::string CompactJson(const Json::Value& value);

} // namespace Scriptorium
