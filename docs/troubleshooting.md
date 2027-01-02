# Troubleshooting

## The dashboard won't open

Use `https://<pi-host>:8443/` including the scheme and port. Confirm
the client is on the same private subnet. Check the Pi address with
`hostname -I` and allow time for Wi-Fi and clock synchronization after boot.
If the address changed, review the [LAN and TLS settings](installation.md)
before entering credentials.

On the Pi, check all read routes without displaying the API token.

```sh
sudo python3 deploy/check-live.py 127.0.0.1
systemctl status exomonitor exomonitor-api --no-pager
journalctl -b -u exomonitor-api -n 15 --no-pager
```

## Sign-in fails

Use the dashboard password even if an earlier version accepted an owner key.
Allow cookies and reload the page after an upgrade. Wait a minute after
repeated failed logins. The [password reset procedure](installation.md#reset-the-owner-password)
requires local sudo access.

## Data looks stale

The installer creates the `exomonitor` system account and installs the binary
in `/usr/local/bin`. The unit uses the `exosensepi` and `audio` groups and
owns a private state directory at `/var/lib/exomonitor`. It starts on boot
and restarts five seconds after a failure, with five starts allowed per
minute.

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

## MQTT publisher is missing or stopped

Open **Overview → Device health**. On an updated dashboard the MQTT row
is hidden when the publisher is unconfigured. If it shows `stopped`,
check the [service and boot settings](mqtt.md#pause-disable-or-resume).
For `disconnected` or repeated connection attempts, see
[broker sign-in and delivery checks](mqtt.md#update-and-troubleshoot).
If the state is `unknown`, check whether the service is running and
updating `/run/exomonitor-mqtt/status`. The API ignores heartbeats
older than 45 seconds.

## Dashboard recording fails or sounds noisy

Check the collector's ALSA devices without recording. Run on the Pi after
installing the collector.

```sh
sudo -H -u exomonitor -g audio env ALSA_CONFIG_PATH=/etc/exomonitor/microphone.conf arecord -L
```

Look for `dmic_hw`, `dmic_sv` and `exomonitor_mic`. Check that `arecord -l`
lists `exosensepimic` regardless of the card number. If the configuration
file is missing, check whether you installed only the API and dashboard.
The [collector service](../deploy/exomonitor.service) needs the matching
configuration and binary.

Close any other application using the microphone before recording. Follow
the [manual setup](hardware.md#microphone-setup-and-manual-check) to check
the capture level in `alsamixer`. The [dashboard mix](hardware.md#dashboard-recording)
can be quieter than a single active channel. Excess gain can cause distortion.

## Recovery tests

See [development](development.md) for isolated storage and fault tests.
