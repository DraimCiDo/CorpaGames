CREATE TABLE catalog_lobby_declarations (
    game_id uuid NOT NULL,
    mode text NOT NULL,
    edition text NOT NULL CHECK (char_length(edition) BETWEEN 1 AND 100),
    store text NOT NULL CHECK (store IN ('steam', 'epic', 'xbox', 'standalone')),
    platform text NOT NULL CHECK (platform IN ('windows', 'linux', 'steamdeck')),
    publisher text NOT NULL CHECK (char_length(publisher) BETWEEN 1 AND 100),
    crossplay text NOT NULL DEFAULT '' CHECK (char_length(crossplay) <= 500),
    evidence_url text NOT NULL CHECK (char_length(evidence_url) BETWEEN 1 AND 2000),
    recorded_at timestamptz NOT NULL,
    PRIMARY KEY (game_id, mode, edition, store, platform),
    FOREIGN KEY (game_id, mode) REFERENCES catalog_lobby_modes (game_id, mode) ON DELETE CASCADE
);
