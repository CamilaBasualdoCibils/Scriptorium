#pragma once
#include "Persistence/DatabaseService.h"

namespace Scriptorium {
inline const Migration SourceRetrieversMigration{5, {
    "ALTER TABLE source_instances ADD COLUMN retriever TEXT NOT NULL DEFAULT 'curl'",
    "ALTER TABLE source_instances ADD COLUMN access_method TEXT NOT NULL DEFAULT 'public_web'",
    "UPDATE source_instances SET access_method = 'official_api' WHERE provider_type = 'reddit' AND enabled = 1 AND searchable = 1"
}};
}
