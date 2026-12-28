# ExoMonitor

An environmental monitor for the Exo Sense Pi. The C++ reader parses temperature,
humidity and VOC data. So far I've tested it with a sample file.

To try it on Linux with CMake and a C++17 compiler, run

```sh
cmake -S collector -B build
cmake --build build
(cd build && ctest --output-on-failure)
./build/exo-read tests/fixtures/synthetic-tha.txt
```
