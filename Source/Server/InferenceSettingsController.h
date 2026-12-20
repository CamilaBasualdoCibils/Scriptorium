#pragma once

#include "Persistence/InferenceSettingsRepository.h"

#include <drogon/drogon.h>

namespace Scriptorium {

class InferenceSettingsController {
public:
    explicit InferenceSettingsController(drogon::orm::DbClient& client) : repository_(client) {}
    void Handle(const drogon::HttpRequestPtr& request, const drogon::AdviceCallback& respond) const;

private:
    InferenceSettingsRepository repository_;
};

} // namespace Scriptorium
