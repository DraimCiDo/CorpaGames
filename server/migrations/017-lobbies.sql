CREATE TABLE catalog_lobby_modes (
    game_id uuid NOT NULL REFERENCES catalog_games (id) ON DELETE CASCADE,
    mode text NOT NULL CHECK (mode IN ('online_multiplayer', 'online_coop', 'lan', 'local_coop')),
    PRIMARY KEY (game_id, mode)
);

CREATE TABLE game_lobbies (
    id uuid PRIMARY KEY DEFAULT gen_random_uuid(),
    owner_id uuid NOT NULL UNIQUE REFERENCES accounts (profile_id) ON DELETE CASCADE,
    game_id uuid NOT NULL,
    mode text NOT NULL,
    visibility text NOT NULL CHECK (visibility IN ('public', 'private')),
    capacity smallint NOT NULL CHECK (capacity BETWEEN 2 AND 16),
    created_at timestamptz NOT NULL DEFAULT clock_timestamp(),
    expires_at timestamptz NOT NULL DEFAULT clock_timestamp() + interval '90 seconds',
    invite_hash bytea CHECK (octet_length(invite_hash) = 32),
    invite_expires_at timestamptz,
    CHECK ((invite_hash IS NULL) = (invite_expires_at IS NULL)),
    FOREIGN KEY (game_id, mode) REFERENCES catalog_lobby_modes (game_id, mode) ON DELETE CASCADE
);

CREATE INDEX game_lobbies_public_idx ON game_lobbies (game_id, created_at DESC)
    WHERE visibility = 'public';

CREATE TABLE game_lobby_members (
    lobby_id uuid NOT NULL REFERENCES game_lobbies (id) ON DELETE CASCADE,
    profile_id uuid NOT NULL REFERENCES accounts (profile_id) ON DELETE CASCADE,
    ready boolean NOT NULL DEFAULT false,
    joined_at timestamptz NOT NULL DEFAULT clock_timestamp(),
    PRIMARY KEY (lobby_id, profile_id)
);

CREATE INDEX game_lobby_members_profile_idx ON game_lobby_members (profile_id, lobby_id);
