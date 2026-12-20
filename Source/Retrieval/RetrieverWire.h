#pragma once

#include "Retriever.h"
#include <json/json.h>

namespace Scriptorium {

Json::Value EncodeRequest(const RetrieverRequest& request, bool fixture);
RetrieverRequest DecodeRequest(const Json::Value& json);
Json::Value EncodeResult(const RetrieverResult& result);
RetrieverResult DecodeResult(const Json::Value& json);
RetrieverResult RetrieveWithImpersonateHelper(const RetrieverRequest& request, bool fixture);
bool ImpersonateHelperAvailable();

} // namespace Scriptorium
