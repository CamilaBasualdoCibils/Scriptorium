#pragma once
#include "Persistence/DatabaseService.h"

namespace Scriptorium {
inline const Migration PlatformProvidersMigration{10, {
    "ALTER TABLE discovery_sources ADD COLUMN match_mode TEXT NOT NULL DEFAULT 'auto' CHECK(match_mode IN ('auto','exact','loose'))",
    "ALTER TABLE discovery_sources ADD COLUMN search_inference_id TEXT",
    "ALTER TABLE discovery_sources ADD COLUMN max_candidates INTEGER NOT NULL DEFAULT 40 CHECK(max_candidates BETWEEN 1 AND 40)",
    "ALTER TABLE source_instances ADD COLUMN story_inference_id TEXT",
    "ALTER TABLE source_instances ADD COLUMN archived_configuration INTEGER NOT NULL DEFAULT 0 CHECK(archived_configuration IN (0,1))",
    "ALTER TABLE source_instances ADD COLUMN legacy_configuration_name TEXT",
    "ALTER TABLE source_instances ADD COLUMN configuration_conflict INTEGER NOT NULL DEFAULT 0 CHECK(configuration_conflict IN (0,1))",
    "DROP TRIGGER transfer_import_default_insert",
    "DROP TRIGGER transfer_import_default_update",
    "DROP INDEX provider_import_default",
    "DROP TRIGGER assign_legacy_provider_id",
    R"(CREATE TRIGGER assign_provider_id AFTER INSERT ON source_instances WHEN NEW.provider_id IS NULL BEGIN
        UPDATE source_instances SET provider_id = lower(hex(randomblob(4))||'-'||hex(randomblob(2))||'-4'||substr(hex(randomblob(2)),2)||'-8'||substr(hex(randomblob(2)),2)||'-'||hex(randomblob(6))) WHERE id=NEW.id;
    END)",
    R"(INSERT INTO discovery_sources(provider_id,name,enabled,subreddit,flair)
        SELECT p.provider_id,p.name,p.searchable,p.subreddit,p.flair FROM source_instances p
        WHERE p.provider_type='reddit' AND p.subreddit<>''
          AND NOT EXISTS(SELECT 1 FROM discovery_sources d WHERE d.provider_id=p.provider_id AND d.subreddit=p.subreddit))",
    R"(CREATE TEMP TABLE platform_provider_selection AS
        SELECT id, provider_id, provider_type, first_value(provider_id) OVER (
            PARTITION BY provider_type ORDER BY default_import DESC, enabled DESC, id) AS shared_id,
            json_array(enabled,retriever,access_method,devvit_endpoint,devvit_token,parser_profile_id,
                       json(retrieval_options),json(retriever_configuration),direct_import) AS configuration
        FROM source_instances)",
    R"(UPDATE source_instances SET configuration_conflict=1
        WHERE provider_id IN (
            SELECT shared_id FROM platform_provider_selection GROUP BY shared_id
            HAVING count(DISTINCT configuration)>1
        ))",
    R"(UPDATE discovery_sources SET enabled=0 WHERE provider_id IN
        (SELECT provider_id FROM source_instances WHERE searchable=0 OR enabled=0))",
    R"(UPDATE discovery_sources SET provider_id=(
        SELECT shared_id FROM platform_provider_selection WHERE provider_id=discovery_sources.provider_id))",
    R"(UPDATE publications SET provider_id=(
        SELECT shared_id FROM platform_provider_selection WHERE provider_id=publications.provider_id)
        WHERE provider_id IS NOT NULL)",
    R"(UPDATE source_instances SET archived_configuration=1, searchable=0
        FROM platform_provider_selection p WHERE source_instances.id=p.id AND p.provider_id<>p.shared_id)",
    "UPDATE source_instances SET legacy_configuration_name=name",
    "UPDATE source_instances SET subreddit='', flair='', default_import=0",
    "UPDATE source_instances SET searchable=1 WHERE EXISTS(SELECT 1 FROM discovery_sources d WHERE d.provider_id=source_instances.provider_id)",
    R"(UPDATE source_instances SET name=CASE provider_type
        WHEN 'reddit' THEN 'Reddit' WHEN 'ao3' THEN 'Archive of Our Own'
        WHEN 'royalroad' THEN 'Royal Road' ELSE name END
        WHERE archived_configuration=0 AND (provider_type='reddit' OR configuration_conflict=1))",
    "DROP TABLE platform_provider_selection",
    R"(CREATE TRIGGER preserve_replaced_provider_configuration BEFORE UPDATE OF configuration_conflict ON source_instances
        WHEN OLD.configuration_conflict=1 AND NEW.configuration_conflict=0 AND (
            OLD.enabled IS NOT NEW.enabled OR OLD.retriever IS NOT NEW.retriever OR
            OLD.access_method IS NOT NEW.access_method OR OLD.devvit_endpoint IS NOT NEW.devvit_endpoint OR
            OLD.devvit_token IS NOT NEW.devvit_token OR OLD.parser_profile_id IS NOT NEW.parser_profile_id OR
            OLD.story_inference_id IS NOT NEW.story_inference_id OR
            OLD.retrieval_options IS NOT NEW.retrieval_options OR OLD.retriever_configuration IS NOT NEW.retriever_configuration OR
            OLD.direct_import IS NOT NEW.direct_import)
        BEGIN
            INSERT INTO source_instances(provider_type,name,enabled,searchable,retriever,access_method,
                devvit_endpoint,devvit_token,parser_profile_id,retrieval_options,retriever_configuration,
                direct_import,story_inference_id,archived_configuration,legacy_configuration_name)
            VALUES(OLD.provider_type,OLD.name,OLD.enabled,0,OLD.retriever,OLD.access_method,
                OLD.devvit_endpoint,OLD.devvit_token,OLD.parser_profile_id,OLD.retrieval_options,
                OLD.retriever_configuration,OLD.direct_import,OLD.story_inference_id,1,OLD.legacy_configuration_name);
        END)",
    "CREATE UNIQUE INDEX one_provider_per_platform ON source_instances(provider_type) WHERE archived_configuration=0",
}};
}
