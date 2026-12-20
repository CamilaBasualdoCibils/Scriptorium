#pragma once

#include "Persistence/DatabaseService.h"

namespace Scriptorium {

inline const Migration InferenceProvidersMigration{3, {
    "CREATE TABLE inference_settings (id INTEGER PRIMARY KEY CHECK(id = 1), "
    "revision INTEGER NOT NULL, providers TEXT NOT NULL CHECK(json_valid(providers)))",
    "INSERT INTO inference_settings (id, revision, providers) VALUES (1, 0, '[]')",
}};

} // namespace Scriptorium
