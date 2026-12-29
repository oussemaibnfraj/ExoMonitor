# ExoMonitor

I'm building an environmental monitor on an Exo Sense Pi. So far the C++
collector reads temperature, humidity and the VOC index every second,
checks light every two seconds and reports PIR motion as it happens.

## Try it without the board

You'll need CMake 3.16 or newer, a C++17 compiler and the SQLite 3 development
library. On Raspberry Pi OS, install it and the optional command-line tool
with `sudo apt-get install libsqlite3-dev sqlite3`. On Linux, Python 3
also enables a test that interrupts the collector and simulates sensor failures.

```sh
cmake -S collector -B build
cmake --build build
(cd build && ctest --output-on-failure)
./build/exo-collector tests/fixtures/synthetic-tha.txt tests/fixtures/synthetic-light.txt
```

To test the SQLite connection, add `--database build/test.db` before the
fixture paths. The collector opens or creates the file and closes it on exit.
It does not create tables or save readings yet. An empty file is expected.

## Run on the Pi

Install the [Sfera Labs driver](https://github.com/sfera-labs/exo-sense-pi-kernel-module)
and follow its calibration instructions. Build as above, then run
`./build/exo-collector` without file arguments. Cover the light sensor or
walk past the board. Press Ctrl+C to see the counters.

Add `--timing` to see how late each read started and how long it took,
both in microseconds. The UTC timestamps show when the program read the
data. The driver caches temperature, humidity and VOC readings.

See the [Pi test results](docs/phase-1.md) for timing measurements and limitations.
