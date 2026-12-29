# Collector tests on the Exo Sense Pi

## Timing

The light sensor sometimes took more than 100 ms to read. I wanted to know
whether the collector woke up late or spent that time waiting for the read.
The longest light read took 134 ms, while every read started within 2.5 ms
of its scheduled time.

I ran the collector in this revision for two minutes on 29 December 2026.
The board was a 2 GB CM4 running 64-bit Debian 13, kernel
`6.18.65+rpt-rpi-v8`, GCC 14.2 and the Sfera Labs driver 2.22
(`13e0483`). WayVNC was running. There were no dashboard clients. A
separate test build ran during part of the measurement.

| Input | Reads | Start delay p95 | Max start delay | Read time p95 | Max read time |
| --- | ---: | ---: | ---: | ---: | ---: |
| Temperature, humidity and VOC (1 s) | 121 | 2.02 ms | 2.09 ms | 0.23 ms | 0.29 ms |
| Light (2 s) | 61 | 2.32 ms | 2.46 ms | 70.08 ms | 134.07 ms |

Both schedules start immediately, so the counts include time zero. Neither
channel reported an error or skipped a tick. The collector also counted 11
PIR rising edges. This short run doesn't establish long-term performance.

To repeat on the Pi after building from the repository root, run

```sh
timeout --preserve-status -s INT 120.5s ./build/exo-collector --timing > build/timing.log
```

For each channel, sort `late_us` and `read_us` separately. Take the value
at rank `ceil(0.95 * count)` starting at rank 1, then divide by 1000 for ms.
Both measurements use a monotonic clock. Start delay is the difference
between the scheduled time and entering the reader. Read time includes
opening, reading and parsing the file. The driver caches the combined
temperature, humidity and VOC record, so its read time doesn't measure the
physical sensor conversion time.

## Other checks

- During a separate one-minute walk test, the driver's PIR counter went
  from 548 to 602. The collector reported 54 rising edges. A single walk
  can produce many edges. The first counter value is only a baseline.
- Shining a light on the sensor and taking it away gave readings from 0.12 to
  505.28 lux and back to 0.12 lux. A separate file test checked true zero.
- The Linux recovery test uses temporary files. It removes inputs, supplies
  malformed records and then restores valid data. Each channel recovers
  independently. It also pauses the process for 4.25 seconds and checks that
  the collector skips elapsed ticks instead of replaying them. Both SIGINT
  and SIGTERM trigger a shutdown summary.
- The driver caps compensated humidity at 100% RH. I observed this limit
  on the board. Absolute accuracy hasn't been checked against a reference.
