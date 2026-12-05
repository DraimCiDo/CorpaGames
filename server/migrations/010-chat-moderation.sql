ALTER TABLE accounts ADD COLUMN chat_send_suspended_until timestamptz;

CREATE TABLE chat_message_reports (
    message_id bigint PRIMARY KEY REFERENCES direct_messages (id) ON DELETE CASCADE,
    reporter_id uuid NOT NULL REFERENCES accounts (profile_id) ON DELETE CASCADE,
    reason text NOT NULL CHECK (reason IN ('harassment', 'spam', 'other')),
    created_at timestamptz NOT NULL DEFAULT clock_timestamp(),
    resolution text CHECK (resolution IN ('dismiss', 'suspend')),
    resolved_at timestamptz,
    resolved_by text CHECK (char_length(resolved_by) BETWEEN 1 AND 100),
    suspension_until timestamptz,
    CHECK (
        (resolution IS NULL AND resolved_at IS NULL AND resolved_by IS NULL AND suspension_until IS NULL)
        OR (resolution IS NOT NULL AND resolved_at IS NOT NULL AND resolved_by IS NOT NULL
            AND ((resolution = 'suspend') = (suspension_until IS NOT NULL)))
    )
);

CREATE INDEX chat_message_reports_reporter_idx ON chat_message_reports (reporter_id, created_at);
CREATE INDEX chat_message_reports_open_idx ON chat_message_reports (created_at, message_id) WHERE resolution IS NULL;
