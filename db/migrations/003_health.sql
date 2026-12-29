BEGIN IMMEDIATE;

CREATE TABLE health (
    id INTEGER PRIMARY KEY,
    observed_at_ms INTEGER NOT NULL,
    uptime_s REAL,
    cpu_pct REAL CHECK (cpu_pct BETWEEN 0 AND 100),
    cpu_temp_c REAL,
    available_ram_bytes INTEGER,
    free_disk_bytes INTEGER,
    sensor_errors INTEGER NOT NULL,
    missed_deadlines INTEGER NOT NULL,
    storage_errors INTEGER NOT NULL
) STRICT;

PRAGMA user_version = 3;
COMMIT;
