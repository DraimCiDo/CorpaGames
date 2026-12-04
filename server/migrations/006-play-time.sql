CREATE TABLE play_time_intervals (
    profile_id uuid NOT NULL REFERENCES accounts (profile_id) ON DELETE CASCADE,
    session_id uuid NOT NULL,
    ordinal integer NOT NULL CHECK (ordinal >= 0),
    game_id uuid NOT NULL REFERENCES catalog_games (id),
    started_at_ms bigint NOT NULL CHECK (started_at_ms >= 0),
    duration_ms integer NOT NULL CHECK (duration_ms BETWEEN 1 AND 20000),
    PRIMARY KEY (profile_id, session_id, ordinal)
);
