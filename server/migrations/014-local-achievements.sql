CREATE TABLE local_achievement_progress (
    profile_id uuid NOT NULL REFERENCES accounts (profile_id) ON DELETE CASCADE,
    app_id bigint NOT NULL CHECK (app_id BETWEEN 1 AND 4294967295),
    unlocked_ids text[] NOT NULL CHECK (cardinality(unlocked_ids) <= 10000),
    PRIMARY KEY (profile_id, app_id)
);
