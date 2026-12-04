CREATE TABLE account_profile_reports (
    id uuid PRIMARY KEY DEFAULT gen_random_uuid(),
    reporter_id uuid NOT NULL REFERENCES accounts (profile_id) ON DELETE CASCADE,
    target_id uuid NOT NULL REFERENCES accounts (profile_id) ON DELETE CASCADE,
    client_id uuid NOT NULL,
    reason text NOT NULL CHECK (reason IN ('harassment', 'spam', 'other')),
    display_name text,
    created_at timestamptz NOT NULL DEFAULT clock_timestamp(),
    resolution text CHECK (resolution IN ('dismiss', 'suspend')),
    resolved_at timestamptz,
    resolved_by text CHECK (char_length(resolved_by) BETWEEN 1 AND 100),
    suspension_until timestamptz,
    CHECK (reporter_id <> target_id),
    CHECK (
        (resolution IS NULL AND resolved_at IS NULL AND resolved_by IS NULL AND suspension_until IS NULL)
        OR (resolution IS NOT NULL AND resolved_at IS NOT NULL AND resolved_by IS NOT NULL
            AND ((resolution = 'suspend') = (suspension_until IS NOT NULL)))
    ),
    UNIQUE (reporter_id, client_id)
);

CREATE INDEX account_profile_reports_reporter_idx ON account_profile_reports (reporter_id, created_at);
CREATE UNIQUE INDEX account_profile_reports_pending_pair_idx
    ON account_profile_reports (reporter_id, target_id) WHERE resolution IS NULL;
CREATE INDEX account_profile_reports_open_idx ON account_profile_reports (created_at, id) WHERE resolution IS NULL;
