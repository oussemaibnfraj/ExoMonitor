BEGIN IMMEDIATE;

ALTER TABLE events ADD COLUMN trigger_value REAL;
ALTER TABLE events ADD COLUMN unit TEXT;

-- A motion delta is a point event, never an unresolved alert.
CREATE UNIQUE INDEX open_alert ON events(kind, channel)
WHERE closed_at_ms IS NULL AND kind IN ('sensor_fault', 'high_temperature');

PRAGMA user_version = 2;
COMMIT;
