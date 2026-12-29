BEGIN IMMEDIATE;

CREATE INDEX measurements_retention_time ON measurements(observed_at_ms);
CREATE INDEX health_retention_time ON health(observed_at_ms);
CREATE INDEX events_retention_time ON events(COALESCE(closed_at_ms, opened_at_ms))
WHERE closed_at_ms IS NOT NULL OR kind = 'motion';

PRAGMA user_version = 4;
COMMIT;
