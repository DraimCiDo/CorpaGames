CREATE TABLE account_relationships (
    id uuid NOT NULL UNIQUE DEFAULT gen_random_uuid(),
    low_profile_id uuid NOT NULL REFERENCES accounts (profile_id) ON DELETE CASCADE,
    high_profile_id uuid NOT NULL REFERENCES accounts (profile_id) ON DELETE CASCADE,
    requested_by uuid NOT NULL,
    accepted boolean NOT NULL DEFAULT false,
    PRIMARY KEY (low_profile_id, high_profile_id),
    CHECK (low_profile_id < high_profile_id),
    CHECK (requested_by IN (low_profile_id, high_profile_id))
);

CREATE INDEX account_relationships_high_idx ON account_relationships (high_profile_id);

CREATE TABLE account_blocks (
    blocker_id uuid NOT NULL REFERENCES accounts (profile_id) ON DELETE CASCADE,
    blocked_id uuid NOT NULL REFERENCES accounts (profile_id) ON DELETE CASCADE,
    PRIMARY KEY (blocker_id, blocked_id),
    CHECK (blocker_id <> blocked_id)
);

CREATE INDEX account_blocks_blocked_idx ON account_blocks (blocked_id);
