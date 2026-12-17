ALTER TABLE catalog_games
    ADD COLUMN merged_into uuid REFERENCES catalog_games (id),
    ADD CONSTRAINT catalog_games_redirect_not_self CHECK (id <> merged_into);

CREATE INDEX catalog_games_merged_into_idx ON catalog_games (merged_into) WHERE merged_into IS NOT NULL;
