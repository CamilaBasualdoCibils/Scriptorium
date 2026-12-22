#pragma once
#include "Persistence/DatabaseService.h"
namespace Scriptorium {
inline const Migration RetrievalSettingsMigration{8, {
    "ALTER TABLE source_instances ADD COLUMN retrieval_options TEXT NOT NULL DEFAULT '{}' CHECK(json_valid(retrieval_options))",
    "ALTER TABLE source_instances ADD COLUMN retriever_configuration TEXT NOT NULL DEFAULT '{}' CHECK(json_valid(retriever_configuration))",
}};
}
