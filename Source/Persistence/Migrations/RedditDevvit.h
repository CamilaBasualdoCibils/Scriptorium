#pragma once
#include "Persistence/DatabaseService.h"
namespace Scriptorium {
inline const Migration RedditDevvitMigration{6, {
    "ALTER TABLE source_instances ADD COLUMN devvit_endpoint TEXT NOT NULL DEFAULT ''",
    "ALTER TABLE source_instances ADD COLUMN devvit_token TEXT NOT NULL DEFAULT ''",
    "UPDATE source_instances SET access_method = 'offline' WHERE provider_type = 'reddit' AND access_method = 'public_web'"
}};
}
