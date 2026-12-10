ALTER TABLE game_lobbies ADD COLUMN steam_invitation text;
ALTER TABLE catalog_lobby_compatibility ADD COLUMN adapter text NOT NULL DEFAULT 'manual'
    CHECK (adapter IN ('manual', 'steam_lobby'));
ALTER TABLE catalog_lobby_compatibility ADD COLUMN steam_app_id text NOT NULL DEFAULT '';
ALTER TABLE catalog_lobby_compatibility ADD CONSTRAINT steam_adapter_identity CHECK (
    adapter <> 'steam_lobby' OR (store = 'steam' AND runtime = 'steam'
        AND steam_app_id ~ '^[1-9][0-9]{0,9}$' AND mode IN ('online_multiplayer', 'online_coop'))
);
