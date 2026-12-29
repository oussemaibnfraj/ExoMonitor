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

Expect version `4` and journal mode `wal`. CMake embeds the
[SQL migrations](db/migrations) at build time. Opening an older ExoMonitor
database upgrades it in place.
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
existing schema v4 database read-only and returns HTTP 503 if it cannot
read it. Keep this development server on loopback.

Each response includes server UTC and the newest stored attempt for each
channel, selected by insertion order. A failed read retains its time and
has a null value. A channel with no observations has quality `unavailable`.
Age is measured from the read time. At 30 seconds the observation becomes
stale. Freshness is unknown for missing or future observations and when
the latest collector clock event does not confirm synchronization.
File-based collector runs omit clock events, so expect unknown freshness.

### Data retention

With a database open, cleanup starts 35 seconds after startup and runs
every minute. It deletes up to 256 expired rows per table on each pass.
Measurements and health samples expire after 30 days. Motion events expire
90 days after observation, and resolved alerts expire 90 days after
recovery. Unresolved alerts are kept. Retention uses the Pi's UTC clock,
so verify the clock before running the collector against existing history.

SQLite can reuse pages freed by deletion. The database file may stay the
same size, and `--timing` reports how long each cleanup took.

## Alerts

The collector checks each read, including reads between snapshots. It prints
alert changes even when running without a database.

- Three consecutive failed reads open a sensor fault. Two consecutive good
  reads clear it. The combined temperature, humidity and VOC input (`tha`)
  and the light input have independent counters.
- Environmental alerts are off by default. Supply `--high-temp HIGH_C CLEAR_C SECONDS`
  on each run to enable a warning after the compensated temperature stays
  above HIGH_C for the specified duration. A missing or skipped read interrupts
  the timer. A valid reading below CLEAR_C clears the warning. Omitting the
  flag leaves any previously open warning untouched until the rule is enabled again.

With `--database`, the collector stores each opening and fills in the same
row's close time on recovery. It restores unresolved alerts for enabled rules when it opens
the database. Pending timers and partial streaks start fresh after restart.
An unavailable database can leave gaps. Only the latest unsaved transition
per rule stays in memory for retry.

To try a short alert without hardware, run this from the project root.
The synthetic record reads 23.15 °C. Wait for the alert, stop with Ctrl+C,
then run again with a higher clearing threshold to see the warning clear.

```sh
./build/exo-collector --database build/alerts.db --high-temp 23 22 3 tests/fixtures/synthetic-tha.txt
./build/exo-collector --database build/alerts.db --high-temp 35 32 120 tests/fixtures/synthetic-tha.txt
sqlite3 -header -column build/alerts.db "SELECT kind,channel,opened_at_ms,closed_at_ms,trigger_value,unit FROM events;"
```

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

### Device health

In live Linux mode, the collector reports health every 30 seconds. With
`--database`, it also saves a row to `health`. Fixture runs skip host metrics.

- Uptime is in seconds. CPU utilization is the percentage of aggregate CPU
  time spent busy since the last reading, counting I/O wait as idle.
- CPU temperature comes from the Pi's CPU thermal zone. It is separate from
  ambient temperature. Missing metrics are stored as NULL.
- Available RAM and disk space are stored in bytes. Disk space is what the
  collector can use on the database filesystem, or the current filesystem
  when running without a database.
- The counters track THA and light read errors, missed sensor deadlines and
  failed storage operations since this collector process started.

```sh
sqlite3 -header -column build/live.db "SELECT * FROM health ORDER BY id DESC LIMIT 5;"
```

See the [Pi test results](docs/phase-1.md) for timing measurements and limitations.

## Run at boot on Raspberry Pi OS

Install the driver and SQLite dependencies above. Stop any manual hardware
collector, then run these commands from the project root on the Pi.

```sh
cmake -S collector -B build/cmake
cmake --build build/cmake --target exo-collector -j2
sudo sh deploy/install.sh
systemctl status exomonitor --no-pager
journalctl -u exomonitor -b -n 15 --no-pager
```

The installer creates the `exomonitor` system account and installs the binary
in `/usr/local/bin`. The unit grants access to the `exosensepi` group and
owns a private state directory at `/var/lib/exomonitor`. It starts on boot
and restarts five seconds after a failure, with five starts allowed per
minute. Repeat the build and install commands to update the installed copy.

The service uses `--quiet` to suppress individual sensor and motion readings.
The journal includes health summaries, alert transitions and errors.
On live startup the database records a startup event. On Raspberry Pi OS,
the collector checks the systemd-timesyncd marker for this boot. Until it
appears, treat UTC times as uncertain. Acquisition continues and retention
waits. A clock sync event marks a later synchronization.

After a reboot, check the unit and inspect the most recent startup events
and measurements. Allow ten seconds for the first snapshot.

```sh
systemctl is-enabled exomonitor
systemctl is-active exomonitor
sudo -u exomonitor sqlite3 -readonly /var/lib/exomonitor/history.db \
  "SELECT id,kind,opened_at_ms,details FROM events WHERE channel='collector' ORDER BY id DESC LIMIT 5; SELECT * FROM measurements ORDER BY id DESC LIMIT 4;"
```

To stop automatic collection, run `sudo systemctl disable --now exomonitor`.
Historical data stays in the state directory.

### Install the read-only API on the Pi

Start with the collector running and its first snapshot saved. From the
project root, prepare the Python packages as the login user, then install
the service from the Pi terminal. The installer expects a directory
named `wheels` alongside `api` and `deploy` in the staging directory.

```sh
python3 -m venv build/api-venv
mkdir -p build/api-stage/api build/api-stage/deploy
cp api/main.py api/requirements.txt build/api-stage/api/
cp deploy/install-api.sh deploy/exomonitor-api.service build/api-stage/deploy/
build/api-venv/bin/python -m pip download --only-binary=:all: -d build/api-stage/wheels -r api/requirements.txt
sudo bash build/api-stage/deploy/install-api.sh
systemctl status exomonitor-api
curl http://127.0.0.1:8000/api/v1/sensors/latest
```

The API listens only on the Pi's loopback address. For a laptop preview,
run `ssh -N -L 18000:127.0.0.1:8000 USER@PI` with your SSH login and
hostname, then open `http://127.0.0.1:18000/api/v1/sensors/latest` on the
laptop. Close the tunnel with Ctrl+C.

The installer creates an `exomonitor-api` account in the collector's
`exomonitor` group, without the hardware group. It exercises read-only
access across two temporary SQLite writer sessions before changing
permissions on live storage. The group can traverse the directory (0710)
and read the database and its WAL and SHM files (0640). A systemd drop-in
sets the directory mode and a 0027 creation mask for future collector
starts. The installer restarts only the API. For startup errors check
`journalctl -b -u exomonitor-api -n 20 --no-pager`.

### Isolated collector recovery check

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
