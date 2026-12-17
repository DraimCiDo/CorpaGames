CREATE TABLE cloud_save_streams (
    account_id uuid NOT NULL REFERENCES accounts (id) ON DELETE CASCADE,
    game_id uuid NOT NULL REFERENCES catalog_games (id),
    slot text NOT NULL CHECK (slot ~ '^[a-z0-9][a-z0-9_-]{0,63}$'),
    generation uuid,
    head_id uuid,
    last_clear_request uuid,
    PRIMARY KEY (account_id, game_id, slot)
);

CREATE TABLE cloud_save_objects (
    id uuid PRIMARY KEY,
    manifest jsonb NOT NULL,
    size_bytes integer NOT NULL CHECK (size_bytes BETWEEN 0 AND 8388608),
    cleanup_after timestamptz DEFAULT (now() + interval '1 hour')
);

CREATE INDEX cloud_save_objects_cleanup ON cloud_save_objects (cleanup_after) WHERE cleanup_after IS NOT NULL;

CREATE TABLE cloud_save_versions (
    account_id uuid NOT NULL,
    game_id uuid NOT NULL,
    slot text NOT NULL,
    id uuid NOT NULL,
    object_id uuid REFERENCES cloud_save_objects (id),
    fingerprint char(64) NOT NULL,
    parent_id uuid,
    device text NOT NULL CHECK (char_length(btrim(device)) BETWEEN 1 AND 64),
    created_at timestamptz NOT NULL DEFAULT clock_timestamp(),
    published boolean NOT NULL,
    PRIMARY KEY (account_id, game_id, slot, id),
    FOREIGN KEY (account_id, game_id, slot) REFERENCES cloud_save_streams ON DELETE CASCADE
);

CREATE INDEX cloud_save_active_object ON cloud_save_versions (object_id) WHERE object_id IS NOT NULL;
CREATE INDEX cloud_save_active_history ON cloud_save_versions (account_id, game_id, slot, created_at DESC)
    WHERE object_id IS NOT NULL;

CREATE FUNCTION schedule_cloud_save_cleanup() RETURNS trigger LANGUAGE plpgsql AS $$
BEGIN
    IF OLD.object_id IS NOT NULL AND NOT EXISTS (
        SELECT FROM cloud_save_versions WHERE object_id = OLD.object_id
    ) THEN
        UPDATE cloud_save_objects SET cleanup_after = now() + interval '5 minutes' WHERE id = OLD.object_id;
    END IF;
    RETURN NULL;
END
$$;

CREATE TRIGGER cloud_save_object_unreferenced
    AFTER UPDATE OF object_id OR DELETE ON cloud_save_versions
    FOR EACH ROW EXECUTE FUNCTION schedule_cloud_save_cleanup();
