CREATE TABLE wallet_achievements (
    id uuid PRIMARY KEY,
    game_id uuid NOT NULL REFERENCES catalog_games (id),
    title text NOT NULL CHECK (char_length(btrim(title)) BETWEEN 1 AND 250)
);

CREATE TABLE wallet_achievement_references (
    provider text NOT NULL CHECK (provider ~ '^[a-z][a-z0-9_-]{0,31}$'),
    external_game_id text NOT NULL CHECK (char_length(external_game_id) BETWEEN 1 AND 200),
    external_achievement_id text NOT NULL CHECK (char_length(external_achievement_id) BETWEEN 1 AND 250),
    achievement_id uuid NOT NULL REFERENCES wallet_achievements (id),
    PRIMARY KEY (provider, external_game_id, external_achievement_id)
);

CREATE TABLE wallet_verified_accounts (
    provider text NOT NULL CHECK (provider ~ '^[a-z][a-z0-9_-]{0,31}$'),
    subject text NOT NULL CHECK (char_length(subject) BETWEEN 1 AND 255),
    account_id uuid NOT NULL REFERENCES accounts (id) ON DELETE CASCADE,
    linked_at timestamptz NOT NULL DEFAULT clock_timestamp(),
    PRIMARY KEY (provider, subject)
);

CREATE TABLE wallet_ledger (
    id bigint GENERATED ALWAYS AS IDENTITY PRIMARY KEY,
    account_id uuid NOT NULL REFERENCES accounts (id) ON DELETE CASCADE,
    achievement_id uuid NOT NULL REFERENCES wallet_achievements (id),
    delta integer NOT NULL,
    provider text NOT NULL CHECK (provider ~ '^[a-z][a-z0-9_-]{0,31}$'),
    evidence_id text NOT NULL CHECK (char_length(evidence_id) BETWEEN 1 AND 250),
    policy_version integer NOT NULL CHECK (policy_version > 0),
    rarity_percent numeric NOT NULL CHECK (rarity_percent BETWEEN 0 AND 100),
    unlocked_at timestamptz NOT NULL,
    recorded_at timestamptz NOT NULL DEFAULT clock_timestamp(),
    reverses_id bigint REFERENCES wallet_ledger (id),
    operator_id text CHECK (char_length(btrim(operator_id)) BETWEEN 1 AND 100),
    reason text CHECK (char_length(btrim(reason)) BETWEEN 1 AND 500),
    CHECK ((reverses_id IS NULL AND delta BETWEEN 1 AND 10 AND operator_id IS NULL AND reason IS NULL)
        OR (reverses_id IS NOT NULL AND delta BETWEEN -10 AND -1 AND operator_id IS NOT NULL AND reason IS NOT NULL))
);

CREATE UNIQUE INDEX wallet_award_once ON wallet_ledger (account_id, achievement_id) WHERE reverses_id IS NULL;
CREATE UNIQUE INDEX wallet_evidence_once ON wallet_ledger (provider, evidence_id) WHERE reverses_id IS NULL;
CREATE UNIQUE INDEX wallet_reversal_once ON wallet_ledger (reverses_id) WHERE reverses_id IS NOT NULL;
CREATE INDEX wallet_history_index ON wallet_ledger (account_id, id DESC);
