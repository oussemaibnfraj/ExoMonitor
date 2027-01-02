# Install ExoMonitor

Use Raspberry Pi OS on an Exo Sense Pi with the [driver installed and calibrated](hardware.md).
Run commands from the Git checkout. Use a normal login account with sudo.
You need Python 3.11+, SQLite 3.37+ and CMake 3.16+.

## 1. Build the collector on the Pi

```sh
sudo apt-get update
sudo apt-get install build-essential cmake libsqlite3-dev sqlite3 python3-venv openssl alsa-utils
cmake -S collector -B build/cmake
cmake --build build/cmake --target exo-collector -j2
```

The collector installer supplies its own [microphone configuration](hardware.md#dashboard-recording).
For a separate terminal test or to adjust capture volume, follow the
[Exo Sense Pi microphone setup](hardware.md#microphone-setup-and-manual-check).
You can skip the manual recording. An API-only update leaves the existing
collector and its audio configuration unchanged.

## 2. Build the dashboard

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

If you built on another computer, use `scp -r web/dist user@pi:~/ExoMonitor/web/`
from that checkout. Substitute the Pi login and hostname. Use the same Git revision
on both machines.

## 3. Prepare the installation on the Pi

```sh
(
set -e
test -f web/dist/index.html
python3 -m venv build/api-venv
build/api-venv/bin/python -m pip download --only-binary=:all: -d build/api-stage/wheels -r api/requirements.txt
build/api-venv/bin/python -m pip install --no-index --find-links=build/api-stage/wheels -r api/requirements.txt
mkdir -p build/api-stage/build/cmake build/api-stage/web
cp -r api deploy build/api-stage/
cp -r web/dist build/api-stage/web/
cp build/cmake/exo-collector build/api-stage/build/cmake/
)
```

## 4. Install or upgrade

Stop any manually started hardware collector before the first install.
For a new system or a full upgrade, run

```sh
sudo bash build/api-stage/deploy/update.sh
```

For **only the dashboard and API** on a working schema v5 system, run
`sudo bash build/api-stage/deploy/install-api.sh` instead. This leaves
the collector running. Both commands restart the API and end browser sessions.

On the first password-enabled installation, choose a dashboard passphrase
of 7–128 characters at the terminal. Prefer a longer, unique passphrase.
Existing passwords and API tokens
survive updates. When migrating from key-based sign-in, the original
key remains the integration token. Refresh old browser tabs after upgrading.

The full update backs up an active collector's database under `/var/backups`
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

## 5. Open the dashboard

Use `https://<pi-host>:8443/` on the configured LAN. Before entering
credentials, verify the server certificate through a trusted channel.
For managed devices use a server certificate issued by your internal
CA with the Pi's hostname in its subject alternative names. Do not
bypass browser certificate warnings or trust the Pi as a general CA.
The installer regenerates a certificate if the LAN IP is missing from
it or it is near expiry.

Before accepting a certificate, compare its SHA-256 fingerprint with
the value shown locally on the Pi.

```sh
openssl x509 -in /etc/exomonitor/server.crt -noout -fingerprint -sha256
```

For browsers that require a trusted issuer, provision a server certificate
and matching private key at `/etc/exomonitor/server.crt` and
`/etc/exomonitor/key.pem`. Include the LAN IP, 127.0.0.1 and the hostname
in the subject alternative names. Keep the key root-only. Install only
the verified public CA certificate on clients. Restart the API after
replacing the certificate. See [troubleshooting](troubleshooting.md).

Sign in with the dashboard password. There is no username.
Sign out in Settings. For scripts, use the [separate API token](api.md).

Overview shows current readings and a 24-hour dial of five-minute
means. Drag the dial or use the arrow keys, then select Latest to
return to the current reading. History compares channels, shows gaps,
and exports raw CSV for one channel. All times are UTC. Settings apply
to the device except for interface preferences saved in this browser.
The header shortcut also toggles dark mode. Optional interface sounds
give feedback on dial movements and sensor changes.
Device controls include explicit recording, playback, WAV download,
deletion, LED and buzzer tests.

### Open on Android

1. Connect to the Pi’s local network. Guest Wi-Fi may block access to other devices.
2. In Chrome, open `https://<PI-LAN-IP>:8443/` using the same address as on your laptop. Include `https://` and the port.
3. If Chrome trusts the connection, sign in with the dashboard password. Check that Overview shows **Live** and the time updates.

If Chrome warns about the certificate, stop before signing in. Each device checks
trust independently. The installer's default self-signed server certificate
may require replacement with a certificate from a trusted issuer as described above.

For a private certificate authority (CA), transfer only its verified **public CA
certificate** to the phone, for example over USB from a trusted laptop. Installing
a CA affects trust beyond ExoMonitor. Never transfer a private key or install the
default server certificate as a CA.

On Android, open **Settings → Security & privacy → More security settings →
Encryption & credentials → Install a certificate → CA certificate**.
Choose the verified file, confirm with your screen lock and reopen Chrome.
Menu names vary by phone. Search Settings for “Install a certificate” or see
[Google’s instructions](https://support.google.com/pixelphone/answer/2844832?hl=en-gb).
If the warning persists, check that the certificate covers the Pi’s current IP.

## 6. Optional MQTT publishing

To share saved readings, health and open alerts, follow the
[MQTT setup guide](mqtt.md). Install the publisher separately from the
repository root. The main installation leaves MQTT optional. You can
[pause or disable the publisher](mqtt.md#pause-disable-or-resume)
without stopping collection or the dashboard.

## Reset the owner password

From the Pi terminal, run

```sh
sudo python3 -B /opt/exomonitor-api/api/password.py
sudo systemctl restart exomonitor-api
```

The first command prompts twice and stores a salted scrypt verifier in a
root-only file. The restart loads the replacement and ends all browser
sessions. It leaves the API token and collector unchanged.
