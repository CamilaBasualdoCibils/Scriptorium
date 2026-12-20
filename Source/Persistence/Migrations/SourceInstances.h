#pragma once

#include "Persistence/DatabaseService.h"

namespace Scriptorium {

inline const Migration SourceInstancesMigration{2, {
    R"(CREATE TABLE source_instances (
        id INTEGER PRIMARY KEY AUTOINCREMENT,
        provider_type TEXT NOT NULL,
        name TEXT NOT NULL CHECK(length(name) > 0),
        enabled INTEGER NOT NULL CHECK(enabled IN (0, 1)),
        searchable INTEGER NOT NULL CHECK(searchable IN (0, 1)),
        subreddit TEXT NOT NULL DEFAULT '',
        flair TEXT NOT NULL DEFAULT '',
        parser_profile_id TEXT
    ))"
}};

} // namespace Scriptorium
