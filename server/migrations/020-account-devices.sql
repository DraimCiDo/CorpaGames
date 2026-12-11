ALTER TABLE account_sessions
  ADD COLUMN id uuid NOT NULL DEFAULT gen_random_uuid() UNIQUE,
  ADD COLUMN device_name varchar(80) NOT NULL DEFAULT 'CorpaGames',
  ADD COLUMN created_at timestamptz NOT NULL DEFAULT clock_timestamp(),
  ADD COLUMN last_used_at timestamptz NOT NULL DEFAULT clock_timestamp();
