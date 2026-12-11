CREATE TABLE legacy_contact_transfers (
    issuer_id uuid PRIMARY KEY REFERENCES accounts (profile_id) ON DELETE CASCADE,
    token_hash bytea NOT NULL UNIQUE,
    issuer_key text NOT NULL CHECK (issuer_key ~ '^[0-9a-f]{64}$'),
    recipient_key text NOT NULL CHECK (recipient_key ~ '^[0-9a-f]{64}$'),
    expires_at timestamptz NOT NULL,
    redeemed_by uuid REFERENCES accounts (profile_id) ON DELETE CASCADE,
    CHECK (issuer_key <> recipient_key),
    CHECK (issuer_id <> redeemed_by)
);
