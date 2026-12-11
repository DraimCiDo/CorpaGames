ALTER TABLE accounts ALTER COLUMN visibility SET DEFAULT 'public';

CREATE TABLE account_credentials (
    account_id uuid PRIMARY KEY REFERENCES accounts(id) ON DELETE CASCADE,
    email varchar(254) NOT NULL UNIQUE,
    password_salt bytea NOT NULL CHECK (octet_length(password_salt) = 16),
    password_hash bytea NOT NULL CHECK (octet_length(password_hash) = 32)
);

CREATE TABLE account_sessions (
    token_hash bytea PRIMARY KEY CHECK (octet_length(token_hash) = 32),
    account_id uuid NOT NULL REFERENCES accounts(id) ON DELETE CASCADE,
    expires_at timestamptz NOT NULL
);

CREATE INDEX account_sessions_account_index ON account_sessions (account_id);
