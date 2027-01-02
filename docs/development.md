# Development and recovery tests

Run from the repository root. Use a separate build directory and temporary
data. File arguments disable hardware access.

## Synthetic sensor fixtures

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

### Try the read-only API locally

Use Python 3.11+ with SQLite 3.37+ and the fixture database from the
example above. From the repository root on Windows (PowerShell), run

```powershell
python -m venv build/api-venv
build/api-venv/Scripts/python.exe -m pip install -r api/requirements.txt
build/api-venv/Scripts/python.exe -m unittest api.test_latest
$env:EXOMONITOR_DB = "build/test.db"
build/api-venv/Scripts/python.exe -m uvicorn api.main:app --host 127.0.0.1
```

Open [the latest readings](http://127.0.0.1:8000/api/v1/sensors/latest)
or [interactive API docs](http://127.0.0.1:8000/docs). Stop with Ctrl+C.
The tests build their own temporary databases. The server opens an
existing schema v4 or v5 database read-only and returns HTTP 503 if it cannot
read it. Keep this development server on loopback.

Each response includes server UTC and the newest stored attempt for each
channel, selected by insertion order. A failed read retains its time and
has a null value. A channel with no observations has quality `unavailable`.
Age is measured from the read time. An observation becomes stale after three storage intervals
with a minimum of 30 seconds. Freshness is unknown for missing or future observations and when
the latest collector clock event does not confirm synchronization.
File-based collector runs omit clock events, so expect unknown freshness.

## Trigger a synthetic alert

To try a short alert without hardware, run this from the project root.
The synthetic record reads 23.15 °C. Wait for the alert, stop with Ctrl+C,
then run again with a higher clearing threshold to see the warning clear.

```sh
./build/exo-collector --database build/alerts.db --high-temp 23 22 3 tests/fixtures/synthetic-tha.txt
./build/exo-collector --database build/alerts.db --high-temp 35 32 120 tests/fixtures/synthetic-tha.txt
sqlite3 -header -column build/alerts.db "SELECT kind,channel,opened_at_ms,closed_at_ms,trigger_value,unit FROM events;"
```

## Microphone conversion on the Pi

With `alsa-utils` installed, run `python3 collector/tests/microphone.py`.
The test replaces the microphone and mixer with a temporary file and
ALSA null device. It checks the level, polarity and frame count for
left-only, right-only, equal and silent inputs. It cannot assess physical
microphone noise or gain.

## HTTPS integration on Linux

With the [Pi build and virtual environment](installation.md) ready, run

```sh
build/api-venv/bin/python -m unittest api.test_latest
build/api-venv/bin/python api/check_backend.py build/cmake/exo-collector
```

The integration check creates a temporary certificate, password, API
token, control socket and SQLite database. It exercises password sessions,
throttling, token access, alert history, settings conflicts and recovery
using a separate collector fed by files.

## Isolated collector recovery check

For an isolated fault injection, run `sh deploy/check-recovery.sh` as the Pi
login user. It uses a temporary user service, one malformed fixture and a
private test database. It kills the test process, checks automatic restart,
restores good input and verifies that one fault row acquired a close time.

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
