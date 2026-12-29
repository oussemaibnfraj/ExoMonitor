BEGIN IMMEDIATE;

CREATE TABLE measurements (
    id INTEGER PRIMARY KEY,
    channel TEXT NOT NULL,
    observed_at_ms INTEGER NOT NULL,
    value REAL,
    unit TEXT NOT NULL,
    quality TEXT NOT NULL,
    CHECK ((quality = 'ok' AND value IS NOT NULL)
        OR (quality IN ('unreadable', 'malformed') AND value IS NULL))
) STRICT;

CREATE INDEX measurements_channel_time ON measurements(channel, observed_at_ms);

CREATE TABLE events (
    id INTEGER PRIMARY KEY,
    kind TEXT NOT NULL,
    channel TEXT NOT NULL,
    severity TEXT NOT NULL,
    opened_at_ms INTEGER NOT NULL,
    closed_at_ms INTEGER,
    details TEXT,
    pulse_count INTEGER CHECK (pulse_count > 0),
    CHECK ((kind = 'motion') = (pulse_count IS NOT NULL))
) STRICT;

PRAGMA user_version = 1;
COMMIT;
