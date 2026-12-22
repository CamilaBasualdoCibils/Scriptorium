#pragma once

#include "Persistence/DatabaseService.h"

namespace Scriptorium {

inline const Migration CatalogMigration{7, {
    R"sql(CREATE TABLE stories (
        id TEXT PRIMARY KEY NOT NULL,
        title TEXT NOT NULL,
        searchable_title TEXT NOT NULL,
        searchable_authors TEXT NOT NULL CHECK(json_valid(searchable_authors)),
        authors TEXT NOT NULL CHECK(json_valid(authors)),
        description TEXT,
        status TEXT CHECK(status IN ('ongoing', 'completed')),
        updated_at TEXT,
        created_at TEXT NOT NULL DEFAULT CURRENT_TIMESTAMP
    ))sql",
    R"sql(CREATE TABLE publications (
        id TEXT PRIMARY KEY NOT NULL,
        story_id TEXT NOT NULL REFERENCES stories(id),
        provider_type TEXT NOT NULL,
        external_id TEXT NOT NULL,
        canonical_url TEXT NOT NULL,
        metadata TEXT NOT NULL CHECK(json_valid(metadata)),
        retrieved_at TEXT NOT NULL,
        UNIQUE(provider_type, external_id)
    ))sql",
    "CREATE INDEX publications_story ON publications(story_id)",
    R"sql(CREATE TABLE library_stories (
        library_id TEXT NOT NULL,
        story_id TEXT NOT NULL REFERENCES stories(id),
        added_at TEXT NOT NULL DEFAULT CURRENT_TIMESTAMP,
        PRIMARY KEY(library_id, story_id)
    ))sql",
    "CREATE INDEX library_stories_story ON library_stories(story_id)",
}};

} // namespace Scriptorium
