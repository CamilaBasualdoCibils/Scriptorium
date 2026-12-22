#pragma once
#include "Persistence/DatabaseService.h"

namespace Scriptorium {
inline const Migration ProviderArchitectureMigration{9, {
    "ALTER TABLE source_instances ADD COLUMN provider_id TEXT",
    "ALTER TABLE source_instances ADD COLUMN direct_import INTEGER NOT NULL DEFAULT 1",
    "ALTER TABLE source_instances ADD COLUMN default_import INTEGER NOT NULL DEFAULT 0",
    "UPDATE source_instances SET provider_id = lower(hex(randomblob(4))||'-'||hex(randomblob(2))||'-4'||substr(hex(randomblob(2)),2)||'-8'||substr(hex(randomblob(2)),2)||'-'||hex(randomblob(6)))",
    "CREATE UNIQUE INDEX provider_identity ON source_instances(provider_id)",
    "CREATE UNIQUE INDEX provider_import_default ON source_instances(provider_type) WHERE default_import = 1",
    "UPDATE source_instances SET default_import = 1 WHERE id = (SELECT min(id) FROM source_instances WHERE provider_type = 'ao3' AND enabled = 1)",
    "CREATE TRIGGER transfer_import_default_insert BEFORE INSERT ON source_instances WHEN NEW.default_import=1 BEGIN UPDATE source_instances SET default_import=0 WHERE provider_type=NEW.provider_type; END",
    "CREATE TRIGGER transfer_import_default_update BEFORE UPDATE OF default_import ON source_instances WHEN NEW.default_import=1 BEGIN UPDATE source_instances SET default_import=0 WHERE provider_type=NEW.provider_type AND id<>NEW.id; END",
    "ALTER TABLE publications ADD COLUMN provider_id TEXT REFERENCES source_instances(provider_id) ON DELETE SET NULL",
    "CREATE TABLE discovery_sources (id INTEGER PRIMARY KEY AUTOINCREMENT, provider_id TEXT NOT NULL REFERENCES source_instances(provider_id) ON DELETE RESTRICT, name TEXT NOT NULL, enabled INTEGER NOT NULL CHECK(enabled IN (0,1)), subreddit TEXT NOT NULL DEFAULT '', flair TEXT NOT NULL DEFAULT '')",
    "INSERT INTO discovery_sources(id,provider_id,name,enabled,subreddit,flair) SELECT id,provider_id,name,searchable,subreddit,flair FROM source_instances WHERE (provider_type = 'reddit' AND subreddit <> '') OR (provider_type = 'royalroad' AND searchable = 1)",
    R"(CREATE TRIGGER assign_legacy_provider_id AFTER INSERT ON source_instances WHEN NEW.provider_id IS NULL BEGIN
        UPDATE source_instances SET provider_id = lower(hex(randomblob(4))||'-'||hex(randomblob(2))||'-4'||substr(hex(randomblob(2)),2)||'-8'||substr(hex(randomblob(2)),2)||'-'||hex(randomblob(6))) WHERE id = NEW.id;
        INSERT INTO discovery_sources(provider_id,name,enabled,subreddit,flair)
            SELECT provider_id,name,searchable,subreddit,flair FROM source_instances WHERE id = NEW.id AND searchable = 1
            AND (provider_type = 'royalroad' OR (provider_type = 'reddit' AND subreddit <> ''));
    END)",
}};
}
