CREATE TABLE catalog_lobby_compatibility (
    game_id uuid NOT NULL,
    mode text NOT NULL,
    edition text NOT NULL CHECK (char_length(edition) BETWEEN 1 AND 100),
    store text NOT NULL CHECK (store IN ('steam', 'epic', 'xbox', 'standalone')),
    platform text NOT NULL CHECK (platform IN ('windows', 'linux', 'steamdeck')),
    build text NOT NULL CHECK (char_length(build) BETWEEN 1 AND 100),
    runtime text NOT NULL CHECK (char_length(runtime) BETWEEN 1 AND 100),
    status text NOT NULL CHECK (status IN ('pending', 'manual', 'incompatible')),
    instructions text NOT NULL CHECK (char_length(instructions) <= 4000),
    evidence_url text NOT NULL CHECK (char_length(evidence_url) <= 2000),
    tested_at timestamptz,
    crossplay_group text NOT NULL DEFAULT '' CHECK (char_length(crossplay_group) <= 100),
    PRIMARY KEY (game_id, mode, edition, store, platform, build, runtime),
    FOREIGN KEY (game_id, mode) REFERENCES catalog_lobby_modes (game_id, mode) ON DELETE CASCADE,
    CHECK (status <> 'manual' OR (tested_at IS NOT NULL AND instructions <> ''))
);
