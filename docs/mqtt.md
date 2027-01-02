# Optional MQTT publishing

Skip this guide if you only need the dashboard. The collector and API run
without Paho or a broker. The [publisher](../mqtt/publisher.py) exports
committed readings, open alerts and health. It never subscribes, sends
commands, reads audio or publishes motion. It needs neither the API token
nor the dashboard password.

On Raspberry Pi OS, an independent subscriber received all four topics
from the loopback broker. The readings, health metrics and open alert list
matched SQLite. A separate Windows test verified TLS delivery with synthetic data.

## Choose one broker

Run commands from the repository root on a Pi with the [collector
installed](installation.md). Check that `systemctl is-active exomonitor`
prints `active`. Use a separate MQTT password for each account.

If the local broker and accounts are already set up, skip to
[installing the publisher](#install-and-start-the-publisher). If you
previously disabled an installed publisher, [enable it again](#pause-disable-or-resume)
without reinstalling anything.

### New local broker

For a fresh Debian 13 installation only. Installing Mosquitto can start it
immediately. The following steps restart only that broker.

**Use `mosquitto_passwd -c` only when creating a new password file.**
It replaces an existing file. For an existing or shared installation,
follow the [existing broker instructions](#existing-broker).

```sh
sudo apt-get install mosquitto mosquitto-clients
sudo mosquitto_passwd -c /etc/mosquitto/exomonitor.passwd exomonitor
sudo mosquitto_passwd /etc/mosquitto/exomonitor.passwd observer
sudo chown root:mosquitto /etc/mosquitto/exomonitor.passwd
sudo chmod 0640 /etc/mosquitto/exomonitor.passwd
sudo install -m 0644 deploy/mosquitto-local.acl /etc/mosquitto/exomonitor.acl
sudo install -m 0644 deploy/mosquitto-local.conf /etc/mosquitto/conf.d/exomonitor.conf
sudo systemctl restart mosquitto
sudo ss -ltnp 'sport = :1883'
```

Expect only `127.0.0.1:1883` for this listener. If another address is
listening, check the other broker configuration files before proceeding.
The [permissions](../deploy/mosquitto-local.acl) give `exomonitor` write
access to the four topics for `device01` and `observer` read access under
that device. If you change the ID, update the broker permissions to match.

### Existing broker

Use the broker administrator's hostname, port and dedicated publisher
credentials. Choose a unique device ID and grant write access to the four
topics below, including the retained Will. Grant subscribers read access
separately. No additional broker or inbound port on the Pi is needed.

Every destination except literal `127.0.0.1` or `::1` requires TLS with
certificate and hostname verification. Port 8883 or an explicit CA file
also enables TLS on loopback. Use a name listed on the server certificate.
The default trust store works for public CAs. For a private CA, verify the
CA certificate with the administrator, install its public certificate
readable by the publisher and set `ca_file` under `[broker]` before starting.
There is no fallback to plaintext after a TLS failure.

## Install and start the publisher

Use Raspberry Pi OS based on Debian 13 with Paho 2.x. Run the
[publisher installer](../deploy/install-mqtt.sh) from the checkout on
the Pi. It uses the system Python independently of the FastAPI virtual
environment. It leaves the collector, API and broker running.

```sh
sudo apt-get install python3-paho-mqtt
sudo bash deploy/install-mqtt.sh
```

For the local example, press Enter at each of the first four prompts.
The values in brackets select device ID `device01` (part of the topic name),
host `127.0.0.1`, port `1883` and username `exomonitor`. At **Publisher
password**, type the existing MQTT password for `exomonitor` and press Enter.
The terminal hides what you type. The earlier `sudo` prompt, if shown,
uses your Pi login password.

The helper preserves existing settings when rerun and leaves activation
to you. The password stays in the root-only
`/etc/exomonitor/mqtt.password` file supplied via systemd credentials.
Use `sudoedit /etc/exomonitor/mqtt.conf` to change the connection settings.

```ini
[device]
id = device01

[broker]
host = 127.0.0.1
port = 1883
username = exomonitor
# ca_file = /etc/exomonitor/broker-ca.crt
```

IDs allow 1–48 ASCII letters, digits, hyphens or underscores. Each publisher
uses client ID `exomonitor-<id>`. Duplicate client IDs can disconnect each
other. Before changing an ID, stop the old publisher and arrange removal
of its retained messages with the broker administrator.

```sh
sudo systemctl enable --now exomonitor-mqtt
systemctl is-enabled exomonitor-mqtt
systemctl is-active exomonitor-mqtt
journalctl -b -u exomonitor-mqtt -n 10 --no-pager
```

Expect `enabled` and `active`. An active service can still be retrying.
Check the latest connection message for `MQTT connected.` and open
**Overview → Device health**. Look for **MQTT publisher** with the value
`connected`. The API reads a local heartbeat and never contacts the broker.
The publisher runs under its own
account with read-only database access through the service unit. The unit
hides the collector socket directory and restricts socket families to IP.

## Demonstrate with an independent subscriber

In a Pi terminal, including an SSH session, run this Bash example for the
local broker. It prompts for the separate observer password and removes
the temporary client configuration on exit. Keep shell tracing off.

```bash
(
    set -eu
    umask 077
    export XDG_CONFIG_HOME
    XDG_CONFIG_HOME=$(mktemp -d)
    trap 'rm -f "$XDG_CONFIG_HOME/mosquitto_sub" && rmdir "$XDG_CONFIG_HOME"' EXIT
    read -rsp "Observer password: " password
    echo
    printf '%s\n' '-u observer' "-P $password" > "$XDG_CONFIG_HOME/mosquitto_sub"
    unset password
    mosquitto_sub -h 127.0.0.1 -q 1 -v -t 'exomonitor/device01/#'
)
```

Expect the retained status and current alert list first on a running
installation. Wait for a new stored snapshot and health record. Compare
timestamps with saved measurements. Live Overview may be newer. Ctrl+C
ends only the subscriber. No sensor or control actions are needed.

## Message contract

The prefix is `exomonitor/<id>/`. JSON messages include `version: 1`
and `device_id`. Times are UTC. Check `clock_synced` and observation times
before treating a reading as current. Clock confidence describes the
latest collector clock event, not the accuracy of each historical timestamp.

| Topic | QoS | Retained | Contents and timing |
|---|---|---|---|
| `telemetry` | 0 | No | Latest stored snapshot, every 10 seconds by default. Each entry under `channels` has `value`, `unit`, `quality` and `observed_at`. Zero lux is valid. Failed reads have null values. |
| `health` | 0 | No | Collector freshness, storage, nullable device metrics and publisher counters. Updates on new health records (30 seconds) and state changes. |
| `alerts` | 1 | Yes | Complete `active` list of open sensor faults and heat warnings on change. Replace the previous list. An empty list means no open alerts. |
| `status` | 1 | Yes | Plain text `online` on connection, `offline` on clean stop or through the broker's Last Will after unexpected disconnection. |

The publisher checks SQLite every second while connected, closes the read
transaction, then sends changes. A recovery updates the original alert row.
The publisher checks the open list separately from measurements, so long
history intervals do not delay it. If storage fails, health reports
`unavailable` and subscribers should treat retained alerts as last known.

Status describes the publisher connection. Use health to check the collector.
A powered-off local broker cannot announce a Pi power loss. Consumers should
also monitor their own connection and observation age.

Only one publish is pending at a time. On failure the publisher waits 1, 2,
4, 8, 16 and then 30 seconds between retries and sends current state after
reconnecting. Slow polls and outages can skip snapshots or entire short
alert episodes. Use SQLite history for investigation. Health reports
`mqtt.reconnects`, `publish_failures` and `snapshots_skipped` since publisher
startup. The last counter estimates intervening snapshots from gaps in
four-row measurement batches. It cannot measure subscriber delivery.

## Pause, disable or resume

Choose one command. Each affects only the publisher. The collector keeps
saving history, the dashboard stays available and the broker keeps running.

| Goal | Command |
|---|---|
| Pause without changing the boot setting | `sudo systemctl stop exomonitor-mqtt` |
| Resume without changing the boot setting | `sudo systemctl start exomonitor-mqtt` |
| Stop now and stay off after reboot | `sudo systemctl disable --now exomonitor-mqtt` |
| Start now and on future boots | `sudo systemctl enable --now exomonitor-mqtt` |

Check the result at any time.

```sh
systemctl is-enabled exomonitor-mqtt
systemctl is-active exomonitor-mqtt
```

After disabling, expect `disabled` and `inactive`. The checks return
nonzero in this state. The configuration and password stay on the Pi,
so **Device health** shows `stopped`. A connected publisher sends retained
`offline` on a clean stop. Treat any retained alerts as last known.

After re-enabling, expect `enabled`, `active` and then `connected` in
**Device health**. Reopen the panel to refresh immediately or wait for
its 30-second refresh. The publisher resets its counters and sends the
current state. It skips readings recorded during the pause except for the
latest snapshot. Check [subscriber output](#demonstrate-with-an-independent-subscriber)
to confirm delivery.

## Update and troubleshoot

After updating the checkout, rerun `sudo bash deploy/install-mqtt.sh`.
If the publisher was running, use `sudo systemctl restart exomonitor-mqtt`
to load the new code. Restart it after changing credentials as well.
Leave an intentionally stopped publisher off until you want to resume.

If disconnected, check the journal, destination, CA trust, clock and
credentials. If the broker refuses sign-in, check the username and correct
the publisher's local copy of the password with
`sudoedit /etc/exomonitor/mqtt.password` in a private terminal. Restart
only `exomonitor-mqtt` to reload it. Rerunning the installer keeps the old
password. If connected but messages are missing, check both accounts'
topic permissions, the device ID and storage. A successful MQTT connection
alone does not establish permission to publish. Do not log passwords or put
them on the command line.
