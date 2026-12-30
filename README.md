# ExoMonitor

I'm building an environmental monitor on an Exo Sense Pi. So far the C++
collector reads temperature, humidity and the VOC index every second,
checks light every two seconds and reports PIR motion as it happens.
A separate FastAPI service provides authenticated HTTPS access to current
conditions, history, alerts, motion, health, settings and device commands.
The responsive dashboard runs in a browser on the same LAN.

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

Expect version `5` and journal mode `wal`. CMake embeds the
[SQL migrations](db/migrations) at build time. Opening an older ExoMonitor
database upgrades it in place.
By default, every ten seconds the collector saves the latest readings together in one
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
existing schema v4 or v5 database read-only and returns HTTP 503 if it cannot
read it. Keep this development server on loopback.

Each response includes server UTC and the newest stored attempt for each
channel, selected by insertion order. A failed read retains its time and
has a null value. A channel with no observations has quality `unavailable`.
Age is measured from the read time. An observation becomes stale after three storage intervals
with a minimum of 30 seconds. Freshness is unknown for missing or future observations and when
the latest collector clock event does not confirm synchronization.
File-based collector runs omit clock events, so expect unknown freshness.

### Data retention

With a database open, cleanup starts 35 seconds after startup and runs
every minute. It deletes up to 256 expired rows per table on each pass.
New installations keep data for 30 days. In Settings, **Data retention**
sets one period (1–90 days) for readings, health, motion and resolved
alerts. For alerts the period begins at recovery. Existing installations
with different periods keep them until you explicitly combine them.
Unresolved alerts are kept. Retention uses the Pi's UTC clock,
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
in `/usr/local/bin`. The unit uses the `exosensepi` and `audio` groups and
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

### Build the dashboard

On a development machine with Node.js 24 and pnpm 11, run from the
repository root.

```sh
pnpm --dir web install --frozen-lockfile --ignore-scripts
pnpm --dir web run build
```

Copy the generated `web/dist` directory to the same relative path in
the Pi checkout before staging the API below. The Pi serves the HTML,
scripts, charts and fonts locally. It needs neither Node.js nor an
internet connection to run the dashboard. The API also works without
the dashboard files.

### Install the protected API on the Pi

Use Python 3.11+, python3-venv, OpenSSL, sqlite3 and alsa-utils.
From the project root on the Pi, build the collector as above. Prepare
the dependencies as your login user. The integration check uses only
synthetic files and a short-lived certificate.

```sh
python3 -m venv build/api-venv
build/api-venv/bin/python -m pip download --only-binary=:all: -d build/api-stage/wheels -r api/requirements.txt
build/api-venv/bin/python -m pip install --no-index --find-links=build/api-stage/wheels -r api/requirements.txt
build/api-venv/bin/python -m unittest api.test_latest
build/api-venv/bin/python api/check_backend.py build/cmake/exo-collector
mkdir -p build/api-stage/build/cmake
cp -r api deploy build/api-stage/
if [ -f web/dist/index.html ]; then
    mkdir -p build/api-stage/web
    cp -r web/dist build/api-stage/web/
fi
cp build/cmake/exo-collector build/api-stage/build/cmake/
sudo bash build/api-stage/deploy/update.sh
```

The update backs up an active collector's database under `/var/backups`
using SQLite's backup API, verifies it and restarts the collector once.
Expect a short collection gap. Keep the backup private. Schema v5 adds
one settings row. Only the collector applies migrations. The API service
account has group read access to SQLite, WAL and SHM, and can connect to
`/run/exomonitor/control.sock`. The collector alone has device access.
The installer tests group permissions across two temporary writer sessions.

The installer selects the private IPv4 network on `wlan0` by default.
Pass another interface name to update.sh if needed. The systemd unit and
the application restrict HTTPS to loopback and this network. Reserve a
stable DHCP address or rerun the API installer if it changes. The local
certificate lasts one year. Rerun the API installer before expiry and
refresh trusted copies if it changes. No public port forwarding is needed.

On the Pi, check all read routes without displaying the owner token.

```sh
sudo python3 deploy/check-live.py 127.0.0.1
systemctl status exomonitor exomonitor-api --no-pager
journalctl -b -u exomonitor-api -n 15 --no-pager
```

When upgrading only the dashboard and API on a working v5 installation,
use `sudo bash build/api-stage/deploy/install-api.sh` **instead of**
the full update. This restarts the API and ends browser sessions.

### Open the dashboard

Use `https://<pi-host>:8443/` on the configured LAN. Before entering
credentials, verify the server certificate through a trusted channel.
For managed devices use a server certificate issued by your internal
CA with the Pi's hostname in its subject alternative names. Do not
bypass browser certificate warnings or trust the Pi as a general CA.
The installer regenerates a certificate if the LAN IP is missing from
it or it is near expiry.

Only the sign-in page and static assets are public within the LAN.
Use the owner key to sign in. The app exchanges it once over HTTPS
and keeps it out of URLs and browser storage. The single API process
holds up to 16 sessions in memory. Each lasts at most eight hours.
Sign out under Settings to invalidate the current session.

Overview shows current readings and a 24-hour dial of five-minute
means. Drag the dial or use the arrow keys, then select Latest to
return to the current reading. History compares channels, shows gaps,
and exports raw CSV for one channel. All times are UTC. Settings apply
to the device except for interface preferences saved in this browser.
The header shortcut also toggles dark mode. Optional interface sounds
give feedback on dial movements and sensor changes.
Device controls include explicit recording, playback, WAV download,
deletion, LED and buzzer tests.

### Programmatic access

API clients can continue using `Authorization: Bearer <token>`. The token in
`/etc/exomonitor/owner` grants full owner access, including settings and
the microphone. Keep it out of URLs, Git, shell history and logs. The
following Pi command pipes the header directly to curl.

```sh
sudo sed 's/^/Authorization: Bearer /' /etc/exomonitor/owner | curl -fsS --cacert /etc/exomonitor/server.crt -H @- https://127.0.0.1:8443/api/v1/sensors/latest
```

On another LAN device use the Pi's address in place of 127.0.0.1.
Obtain the public certificate via trusted SSH and use it with `--cacert`.
Use a private credential store for the token. Rotate it on the Pi with
`sudo openssl rand -hex -out /etc/exomonitor/owner 32` and restart
`exomonitor-api`. Only one owner identity is supported.

### HTTP interface

The dashboard posts the owner bearer credential to `/api/v1/session`
to receive a Secure, HttpOnly, SameSite=Strict cookie. GET checks the
session and DELETE revokes it. Login and cookie-authenticated writes
require the matching HTTPS Origin and `X-ExoMonitor: 1`. Keep the UI
and API on the same origin.

Paths below are relative to `/api/v1`. Time filters accept ISO 8601
timestamps with an offset. Include the start and exclude the end.
For example, `history?channel=light&from=2026-12-29T06:00:00Z&to=2026-12-29T07:00:00Z&limit=60`
requests up to 60 one-minute buckets.

| Route | Behavior |
| --- | --- |
| GET sensors/latest | Four newest stored attempts with age and quality |
| GET history | Required channel, from and to. Up to 90 days and 1–2000 buckets (default 500). Empty buckets are omitted. Min, mean and max ignore failed attempts. |
| GET history.csv | Same time and channel filters. More than 10000 rows returns 422. Shorten the range to export all rows in parts. |
| GET alerts | Optional state (open or closed), severity and opening time filters. |
| GET motion | PIR rising-edge counts with optional time filters. Both event routes return newest IDs first. Pass next_before as before for another page, up to 200 entries. |
| GET motion/summary | Last detection in the past hour, active minutes, activity periods, longest gap in seconds and total pulses across all records. |
| GET health | API availability, storage readability, last device metrics and collector freshness (90 seconds). MQTT is disabled. |
| GET / PUT settings | Read or replace the full configuration. Send the current revision. The collector validates, persists and acknowledges the update. |
| POST device/beep or device/blink | One 100 ms beep or one 1 s LED pulse. Active alerts and recording take priority. |
| POST recording | Send `{"seconds":10}` or `{}` for the default. Accepts 1–60 seconds. Only an explicit request starts capture. |
| GET recording | Check recording, ready, empty or failed state and remaining clip lifetime. |
| GET recording.wav | Play or add `?download=true` to download. |
| DELETE recording | Discard a completed clip. |

Overview divides the past hour into 60 one-minute windows. Each window
with a detection counts once. A gap of at least five minutes separates
activity periods. Gaps include time at the start and end of the hour.
Missing data can also produce gaps. PIR activity cannot establish occupancy.

**History recording interval** controls how often readings are saved
and currently how often Overview requests the latest stored readings.
With the service socket enabled, settings control `snapshot_s` (1–300),
`history_days` (1–90), `event_days` (1–365), `high_enabled`, `high_c` and
`clear_c` (−40 to 125 °C, clear below high), `hold_s` (1–86400) and
`audible`. Heat and audible alerts default to off. Reducing retention can
permanently remove older records during cleanup. The one-second THA
schedule stays fixed. Standalone CLI runs without the socket keep their
original defaults and optional `--high-temp` flag.

A stale revision or busy device returns 409, invalid input 422, rapid
output commands 429 and an unavailable collector 503. After a timeout,
read settings again before retrying. The collector starts a bounded
arecord child with the indicator lit. It keeps a single PCM clip in
anonymous memory and the API packages it as WAV. The clip is discarded
after five minutes, replacement, deletion or collector exit. Downloads
remain on the client. Physical output and microphone checks are pending.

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
