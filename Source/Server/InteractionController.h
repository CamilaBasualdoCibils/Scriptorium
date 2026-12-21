#pragma once
#include <drogon/drogon.h>

namespace Scriptorium {
bool HandleInteraction(const drogon::HttpRequestPtr& request, const drogon::AdviceCallback& respond);
}
