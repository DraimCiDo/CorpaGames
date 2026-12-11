CREATE TABLE game_lobby_invitations (
    id uuid PRIMARY KEY DEFAULT gen_random_uuid(),
    lobby_id uuid NOT NULL REFERENCES game_lobbies (id) ON DELETE CASCADE,
    recipient_id uuid NOT NULL REFERENCES accounts (profile_id) ON DELETE CASCADE,
    expires_at timestamptz NOT NULL DEFAULT clock_timestamp() + interval '10 minutes',
    accepted boolean NOT NULL DEFAULT false,
    UNIQUE (lobby_id, recipient_id)
);

CREATE INDEX game_lobby_invitations_recipient_idx ON game_lobby_invitations (recipient_id, expires_at);
