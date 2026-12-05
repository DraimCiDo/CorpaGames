CREATE TABLE direct_messages (
    id bigint GENERATED ALWAYS AS IDENTITY (MAXVALUE 999999999999999999) PRIMARY KEY,
    low_profile_id uuid NOT NULL REFERENCES accounts (profile_id) ON DELETE CASCADE,
    high_profile_id uuid NOT NULL REFERENCES accounts (profile_id) ON DELETE CASCADE,
    sender_id uuid NOT NULL,
    client_id uuid NOT NULL,
    body text NOT NULL CHECK (char_length(body) BETWEEN 1 AND 2000),
    sent_at timestamptz NOT NULL DEFAULT clock_timestamp(),
    CHECK (low_profile_id < high_profile_id),
    CHECK (sender_id IN (low_profile_id, high_profile_id)),
    UNIQUE (sender_id, client_id)
);

CREATE INDEX direct_messages_pair_idx ON direct_messages (low_profile_id, high_profile_id, id);
CREATE INDEX direct_messages_sender_time_idx ON direct_messages (sender_id, sent_at);

CREATE TABLE direct_message_reads (
    low_profile_id uuid NOT NULL REFERENCES accounts (profile_id) ON DELETE CASCADE,
    high_profile_id uuid NOT NULL REFERENCES accounts (profile_id) ON DELETE CASCADE,
    reader_id uuid NOT NULL,
    last_read_id bigint NOT NULL REFERENCES direct_messages (id) ON DELETE CASCADE,
    PRIMARY KEY (low_profile_id, high_profile_id, reader_id),
    CHECK (low_profile_id < high_profile_id),
    CHECK (reader_id IN (low_profile_id, high_profile_id))
);
