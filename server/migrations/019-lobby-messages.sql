CREATE TABLE game_lobby_messages (
  id bigint GENERATED ALWAYS AS IDENTITY PRIMARY KEY,
  lobby_id uuid NOT NULL REFERENCES game_lobbies(id) ON DELETE CASCADE,
  sender_id uuid NOT NULL REFERENCES accounts(profile_id) ON DELETE CASCADE,
  client_id uuid NOT NULL,
  body text NOT NULL CHECK (char_length(body) BETWEEN 1 AND 2000 AND body = btrim(body)),
  sent_at timestamptz NOT NULL DEFAULT clock_timestamp(),
  UNIQUE (lobby_id, sender_id, client_id)
);
CREATE INDEX game_lobby_messages_room ON game_lobby_messages (lobby_id, id DESC);
CREATE INDEX game_lobby_messages_rate ON game_lobby_messages (sender_id, sent_at DESC);
