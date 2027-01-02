# ExoMonitor

A local environmental monitor for the [Sfera Labs Exo Sense Pi](https://sferalabs.cc/product/exo-sense-pi/). Track indoor conditions from a phone or laptop. The Pi keeps recording and evaluating alerts even when the web service is offline.

<p align="center">
  <a href="docs/images/history.png"><img src="docs/images/history.png" width="76%" alt="Desktop History comparing temperature, humidity, VOC index and light over one hour"></a>
  <a href="docs/images/overview.png"><img src="docs/images/overview.png" width="21%" alt="Mobile Overview in dark mode with a 24-hour temperature dial and four sensor readings"></a>
</p>

*Actual Pi readings in desktop and phone-width browser views. Gaps mark periods without recorded samples.*

## What you can do

- **Overview** · Choose a sensor and drag the 24-hour dial to inspect five-minute averages.
- **History** · Compare all four channels against motion, inspect individual intervals and export raw CSV.
- **Alerts** · See when a sensor failed or a temperature limit was exceeded, then jump to the surrounding readings.
- **Settings** · Set the recording interval, retention period and temperature thresholds.

Optional [MQTT publishing](docs/mqtt.md) shares saved readings, health, open alerts and publisher availability. Check the connection in **Device health**. You can [pause or disable publishing](docs/mqtt.md#pause-disable-or-resume) while the collector and dashboard keep running.

## Run it on your Pi

Start with an Exo Sense Pi running Raspberry Pi OS and the [Sfera Labs driver](https://github.com/sfera-labs/exo-sense-pi-kernel-module).

```sh
git clone https://github.com/oussemaibnfraj/ExoMonitor.git
cd ExoMonitor
```

1. Follow the [installation guide](docs/installation.md) to build the collector and dashboard and install both services.
2. Choose an owner password in the Pi terminal and configure certificate trust.
3. Open `https://<pi-host>:8443/` on the same network and sign in. Both services start at boot.

**First check** · Select a sensor in Overview. Look for **Live** and watch the reading time advance. **Saved** means the dashboard is showing recorded data.

## How it works

```mermaid
flowchart LR
    A[Onboard sensors] --> B[C++ collector]
    B --> C[(SQLite)]
    C --> D[FastAPI]
    C -.-> F[Optional MQTT publisher]
    F --> G[Broker]
    D <-->|HTTPS| E[Browser]
    D -->|Unix socket| B
```

The **C++17 collector** reads the sensors and writes to **SQLite**. **FastAPI** serves the **React + TypeScript** dashboard and reads history over a read-only connection. Live readings, settings and device commands use a local Unix socket. The Pi also serves the fonts and ECharts bundle locally.

[Architecture](docs/architecture.md) · [Hardware](docs/hardware.md) · [API & integration token](docs/api.md) · [Troubleshooting](docs/troubleshooting.md) · [Development](docs/development.md) · [MIT license](LICENSE)
