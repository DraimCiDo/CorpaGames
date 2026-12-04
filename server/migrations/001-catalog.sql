CREATE TABLE catalog_games (
    id uuid PRIMARY KEY DEFAULT gen_random_uuid(),
    title text NOT NULL CHECK (char_length(btrim(title)) BETWEEN 1 AND 250)
);

CREATE TABLE catalog_game_references (
    namespace text NOT NULL CHECK (namespace ~ '^[a-z][a-z0-9_-]{0,31}$'),
    external_id text NOT NULL CHECK (char_length(external_id) BETWEEN 1 AND 200),
    edition_key text NOT NULL DEFAULT '' CHECK (char_length(edition_key) <= 100),
    game_id uuid NOT NULL REFERENCES catalog_games (id),
    PRIMARY KEY (namespace, external_id, edition_key)
);

CREATE INDEX catalog_game_references_game_id_idx ON catalog_game_references (game_id);
