CREATE TABLE platform_metrics_epoch (
    singleton boolean PRIMARY KEY DEFAULT true CHECK (singleton),
    started_at timestamptz NOT NULL
);

INSERT INTO platform_metrics_epoch (started_at)
SELECT LEAST(
    statement_timestamp(),
    (SELECT min(created_at) FROM accounts),
    (SELECT min(received_at) FROM download_completions)
);
