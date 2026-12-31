# Exo Sense Pi hardware

Install the [Sfera Labs kernel module](https://github.com/sfera-labs/exo-sense-pi-kernel-module)
and follow its calibration steps. ExoMonitor uses the onboard sensors.
For recorded measurements and limitations, see the [hardware report](phase-1.md).

## Manual collector run

Build the [collector](installation.md) first. Do not run a second hardware
collector alongside the installed service. On an uninstalled Pi, run
`./build/cmake/exo-collector` without fixture paths. Cover the light sensor
or walk past the board. Press Ctrl+C to see the counters.

Add `--timing` to see how late each read started and how long it took,
plus the duration of each snapshot attempt, all in microseconds.
The UTC timestamps show when the program read the
data. The driver caches temperature, humidity and VOC readings.

## Outputs and microphone

The dashboard offers a brief LED blink and buzzer beep. Recording requires
an explicit action. The indicator lights during capture. The latest test
on physical hardware produced noisy audio. Recording quality remains
unresolved. Use the microphone only where you have permission to record.
