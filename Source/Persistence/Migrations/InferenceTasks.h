#pragma once

#include "Persistence/DatabaseService.h"

namespace Scriptorium {

inline const Migration InferenceTasksMigration{4, {
    R"(UPDATE inference_settings SET providers = COALESCE((
        SELECT json_group_array(json_set(value, '$.tasks', json('[]'), '$.searchModel', ''))
        FROM json_each(inference_settings.providers)
    ), '[]'), revision = revision + 1)"
}};

} // namespace Scriptorium
