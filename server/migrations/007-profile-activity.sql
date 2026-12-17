ALTER TABLE accounts
    ADD COLUMN share_play_time boolean NOT NULL DEFAULT false,
    ADD COLUMN share_launcher_activity boolean NOT NULL DEFAULT false;

CREATE TABLE launcher_presence (
    session_hash bytea PRIMARY KEY REFERENCES account_sessions (token_hash) ON DELETE CASCADE,
    game_id uuid REFERENCES catalog_games (id),
    updated_at timestamptz NOT NULL DEFAULT now()
);
