# ExoMonitor

I'm building an environmental monitor on an Exo Sense Pi. So far the C++
collector reads temperature, humidity and the VOC index every second,
checks light every two seconds and reports PIR motion as it happens.

## Try it without the board

You'll need CMake 3.16 or newer, a C++17 compiler and the SQLite development
library (3.37 or newer for STRICT tables). On Raspberry Pi OS, install it and the optional command-line tool
with `sudo apt-get install libsqlite3-dev sqlite3`. On Linux, Python 3
also enables a test that interrupts the collector and simulates sensor failures.

```sh
cmake -S collector -B build
cmake --build build
(cd build && ctest --output-on-failure)
./build/exo-collector tests/fixtures/synthetic-tha.txt tests/fixtures/synthetic-light.txt
```

To try SQLite, add `--database build/test.db` before the fixture paths.
Use a dedicated file in a private directory on local storage. Let the collector
run for at least 11 seconds, then press Ctrl+C and inspect the first snapshot.

```sh
sqlite3 build/test.db "PRAGMA user_version; PRAGMA journal_mode;"
sqlite3 -header -column build/test.db "SELECT * FROM measurements ORDER BY id DESC LIMIT 4;"
```

Expect version `1` and journal mode `wal`. CMake embeds the migration from
[`db/migrations/001_initial.sql`](db/migrations/001_initial.sql) at build time.
Every ten seconds the collector saves the latest readings together in one
transaction. Each row keeps its original UTC read time in milliseconds since
the Unix epoch. A failed read has a NULL value and an error in `quality`.
Changes between snapshots can be missed. A failed write is logged and the
collector continues sampling. It does not replay lost data.

If the database cannot open or initialize at startup, the collector retries
after 1, 2, 4, 8 and 16 seconds, then every 30 seconds. It continues reading
sensors between attempts. After recovery, snapshots resume on the original
ten-second schedule. Motion events observed during the outage are lost.
For a write lock on an already open database, the collector skips the failed
write and uses the same connection for the next one.

## Run on the Pi

Install the [Sfera Labs driver](https://github.com/sfera-labs/exo-sense-pi-kernel-module)
and follow its calibration instructions. Build as above, then run
`./build/exo-collector` without file arguments. Cover the light sensor or
walk past the board. Press Ctrl+C to see the counters.

Add `--timing` to see how late each read started and how long it took,
plus the duration of each snapshot attempt, all in microseconds.
The UTC timestamps show when the program read the
data. The driver caches temperature, humidity and VOC readings.

With `--database` and no fixture paths, the collector also saves each observed
PIR counter increase immediately in `events`. The `pulse_count` field counts
rising edges. Several edges can share one observation time (`opened_at_ms`).
Use a separate database for hardware runs to keep synthetic data out of history.

See the [Pi test results](docs/phase-1.md) for timing measurements and limitations.

## Check storage recovery on Linux

Run this optional 30-second check from the repository root. It uses synthetic
readings and a temporary database on the current filesystem. To use onboard
sensors, stop any running collector first and append `--hardware`.

```sh
timeout 50s python3 collector/tests/storage_recovery.py ./build/exo-collector
```

A second connection holds the write lock past the first snapshot. The
collector should report the failure after about 100 ms and save the next
snapshot once the lock is released. The test then kills its own collector
process after that commit, checks integrity and restarts it. Expect eight
rows in total, four from each successful snapshot. This checks process
recovery only. The Pi remains powered throughout.
