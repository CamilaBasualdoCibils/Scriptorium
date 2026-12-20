#pragma once

#include "Persistence/SourceSettingsRepository.h"

#include <drogon/drogon.h>

namespace Scriptorium {

class SourceSettingsController {
public:
    explicit SourceSettingsController(drogon::orm::DbClient& client) : repository_(client) {}
    bool Handle(const drogon::HttpRequestPtr& request, const drogon::AdviceCallback& respond) const;

private:
    SourceSettingsRepository repository_;
};

} // namespace Scriptorium
