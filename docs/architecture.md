# How ExoMonitor collects and serves data

The C++ collector owns the hardware and is the only database writer.
FastAPI reads SQLite in read-only mode. It requests live readings and sends
settings and device commands over a local Unix `SOCK_SEQPACKET` socket. The API account
has no direct sensor access. Closing the dashboard or restarting the
web service leaves the sampling loop running.

The [optional MQTT publisher](mqtt.md) also reads SQLite in short,
read-only transactions. It has no control socket access and makes no
requests to FastAPI. A stalled broker can delay exports while the collector
continues independently. Publisher status reaches the API through a local
runtime file. The browser continues to use HTTPS.

## Acquisition

Temperature, humidity and VOC share a sensor read every second.
Light is sampled every two seconds. The device driver caches readings,
so the UTC timestamp represents the collector's read time.

Every two seconds while Overview is visible, the API asks the collector for
its last completed attempts. This uses the readings already in memory and
preserves sensor errors. Opening more dashboards adds no sensor reads or
history writes. If the collector is unreachable, Overview labels the latest
stored readings **Saved** and retries automatically.

With `--database` and no fixture paths, the collector also saves each observed
PIR counter increase immediately in `events`. The `pulse_count` field counts
rising edges. Several edges can share one observation time (`opened_at_ms`).
Use a separate database for hardware runs to keep synthetic data out of history.

## Dashboard refresh intervals

While the tab is visible, the dashboard waits the following intervals after
each request finishes. It refreshes again when the tab becomes visible.

| Information | Refresh interval |
|---|---|
| Live readings on Overview | 2 seconds |
| Open alert count and warnings | 5 seconds, independent of history recording |
| Motion summary on Overview | 10 seconds |
| Overview charts | When the displayed minute changes |
| Alerts page list and open Device health panel | 30 seconds |
| Latest saved readings outside Overview | History recording interval |
| Recording status | 1 second during capture, 3 seconds while the controls are open and idle |

The collector evaluates alerts on each relevant sensor read. Browser refresh
intervals only affect when the user sees changes. History queries follow the
selected channel and time range.

## Snapshot storage

Expect version `5` and journal mode `wal`. CMake embeds the
[SQL migrations](../db/migrations) at build time. Opening an older ExoMonitor
database upgrades it in place.
By default, every ten seconds the collector saves the latest readings together in one
transaction. Each row keeps its original UTC read time in milliseconds since
the Unix epoch. A failed read has a NULL value and an error in `quality`.
Changes between snapshots can be missed. A failed write is logged and the
collector continues sampling. It does not replay lost data.

If the database cannot open or initialize at startup, the collector retries
after 1, 2, 4, 8 and 16 seconds, then every 30 seconds. It continues reading
sensors between attempts. After recovery, snapshots resume on the original
configured schedule. Motion events observed during the outage are lost.
For a write lock on an already open database, the collector skips the failed
write and uses the same connection for the next one.

## Data retention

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
- Environmental alerts are off by default. For a standalone collector, supply `--high-temp HIGH_C CLEAR_C SECONDS`
  on each run to enable a warning after the compensated temperature stays
  above HIGH_C for the specified duration. A missing or skipped read interrupts
  the timer. A valid reading below CLEAR_C clears the warning. Omitting the
  flag leaves any previously open warning untouched until the rule is enabled again.

With `--database`, the collector stores each opening and fills in the same
row's close time on recovery. It restores unresolved alerts for enabled rules when it opens
the database. Pending timers and partial streaks start fresh after restart.
An unavailable database can leave gaps. Only the latest unsaved transition
per rule stays in memory for retry.

## Device health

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

For timing measurements and hardware limitations, see the [hardware report](phase-1.md).
