BEGIN IMMEDIATE;
CREATE TABLE settings (
    id INTEGER PRIMARY KEY CHECK(id=1),
    revision INTEGER NOT NULL CHECK(revision >= 0),
    snapshot_s INTEGER NOT NULL CHECK(snapshot_s BETWEEN 1 AND 300),
    history_days INTEGER NOT NULL CHECK(history_days BETWEEN 1 AND 90),
    event_days INTEGER NOT NULL CHECK(event_days BETWEEN 1 AND 365),
    high_enabled INTEGER NOT NULL CHECK(high_enabled IN (0,1)),
    high_c REAL NOT NULL CHECK(high_c BETWEEN -40 AND 125),
    clear_c REAL NOT NULL CHECK(clear_c BETWEEN -40 AND 125 AND clear_c < high_c),
    hold_s INTEGER NOT NULL CHECK(hold_s BETWEEN 1 AND 86400),
    audible INTEGER NOT NULL CHECK(audible IN (0,1))
) STRICT;
INSERT INTO settings VALUES (1,0,10,30,90,0,35,32,120,0);
PRAGMA user_version = 5;
COMMIT;
