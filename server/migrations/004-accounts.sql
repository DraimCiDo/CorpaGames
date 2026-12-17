CREATE TABLE accounts (
    id uuid PRIMARY KEY DEFAULT gen_random_uuid(),
    issuer text NOT NULL,
    subject varchar(255) NOT NULL,
    profile_id uuid NOT NULL UNIQUE DEFAULT gen_random_uuid(),
    display_name varchar(64),
    visibility text NOT NULL DEFAULT 'private' CHECK (visibility IN ('public', 'friends', 'private')),
    created_at timestamptz NOT NULL DEFAULT now(),
    UNIQUE (issuer, subject)
);
