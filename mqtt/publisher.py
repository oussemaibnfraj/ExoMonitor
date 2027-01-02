"""Optional export of committed ExoMonitor state. No hardware or API access."""

from configparser import ConfigParser, Error as ConfigError
from contextlib import closing
from datetime import UTC, datetime
import json
import os
from pathlib import Path
import re
import signal
import sqlite3
import ssl
import time

import paho.mqtt.client as mqtt


DATABASE = Path("/var/lib/exomonitor/history.db")
STATUS = Path("/run/exomonitor-mqtt/status")
CONFIG = Path("/etc/exomonitor/mqtt.conf")
stopping = False


def utc(ms):
    return datetime.fromtimestamp(ms / 1000, UTC).isoformat(timespec="milliseconds").replace("+00:00", "Z")


def read_state(event_id, clock_id):
    # As in the API, use insertion order even if the clock went backwards.
    uri = DATABASE.resolve().as_uri() + "?mode=ro"
    with closing(sqlite3.connect(uri, uri=True, timeout=0.1)) as db:
        db.execute("BEGIN")
        if db.execute("PRAGMA user_version").fetchone() != (5,):
            raise sqlite3.DatabaseError("Unsupported schema")
        # Avoid rescanning months of PIR events each second. Recheck the
        # clock row by ID because retention can remove it between polls.
        newest = db.execute("SELECT COALESCE(MAX(id),0) FROM events").fetchone()[0]
        if newest != event_id:
            if newest < event_id:
                event_id = clock_id = 0
            clock = db.execute(
                "SELECT id FROM events WHERE id>? AND channel='collector' "
                "AND kind IN ('startup','clock_sync') ORDER BY id DESC LIMIT 1", (event_id,)
            ).fetchone()
            if clock:
                clock_id = clock[0]
        synced = db.execute(
            "SELECT details FROM events WHERE id=? AND channel='collector' "
            "AND kind IN ('startup','clock_sync')", (clock_id,)
        ).fetchone() == ("UTC synchronized",)
        db.row_factory = sqlite3.Row
        # The installed collector commits the four channels together.
        rows = db.execute("SELECT * FROM measurements ORDER BY id DESC LIMIT 4").fetchall()
        health = db.execute("SELECT * FROM health ORDER BY id DESC LIMIT 1").fetchone()
        alerts = db.execute(
            "SELECT id, kind, channel, severity, opened_at_ms, trigger_value, unit, details "
            "FROM events WHERE closed_at_ms IS NULL AND kind IN ('sensor_fault','high_temperature') "
            "ORDER BY id"
        ).fetchall()

    active = []
    for row in alerts:
        item = dict(row)
        item["opened_at"] = utc(item.pop("opened_at_ms"))
        active.append(item)
    data = {"alerts": {"active": active}}
    if rows:
        channels = {}
        for row in rows:
            channels[row["channel"]] = dict(
                value=row["value"], unit=row["unit"], quality=row["quality"],
                observed_at=utc(row["observed_at_ms"]),
            )
        data["telemetry"] = dict(channels=channels, clock_synced=synced)

    collector = "unknown"
    metrics = None
    if health:
        metrics = dict(health)
        observed = metrics.pop("observed_at_ms")
        metrics["observed_at"] = utc(observed)
        age = time.time() - observed / 1000
        if synced and age >= 0:
            collector = "stale" if age >= 90 else "fresh"
    data["health"] = dict(storage="readable", collector=collector, clock_synced=synced, metrics=metrics)
    return data, (rows[0]["id"] if rows else None), newest, clock_id


def settings():
    config = ConfigParser(interpolation=None)
    with CONFIG.open(encoding="utf-8") as source:
        config.read_file(source)
    device = config["device"]["id"]
    broker = config["broker"]
    host, port = broker["host"], broker.getint("port")
    username = broker["username"]
    password = (Path(os.environ["CREDENTIALS_DIRECTORY"]) / "password").read_text().rstrip("\r\n")
    if not re.fullmatch(r"[a-zA-Z0-9_-]{1,48}", device) or not host or not port or not 1 <= port <= 65535:
        raise ValueError("Invalid device or broker")
    if not username or not password or "\n" in password:
        raise ValueError("Missing credentials")
    # Only literal loopback addresses qualify for local plaintext.
    ca = broker.get("ca_file")
    tls = None
    if host not in ("127.0.0.1", "::1") or ca or port == 8883:
        tls = ssl.create_default_context(cafile=ca or None)
    return device, host, port, username, password, tls


def status(state):
    # The API can read this heartbeat without credentials or an MQTT dependency.
    tmp = STATUS.with_suffix(".tmp")
    tmp.write_text(f"{state} {time.monotonic()}\n", encoding="ascii")
    tmp.replace(STATUS)


def pump(client, timeout):
    rc = client.loop(timeout=timeout)
    if rc == mqtt.MQTT_ERR_CONN_REFUSED:
        raise ConnectionError("Broker refused the connection. Check MQTT credentials and permissions")
    if rc != mqtt.MQTT_ERR_SUCCESS:
        raise ConnectionError(mqtt.error_string(rc))


def send(client, topic, payload, retained=False):
    # At most one message outstanding, including QoS 0. Never hold a DB
    # transaction while waiting for the socket or a PUBACK.
    info = client.publish(topic, payload, qos=int(retained), retain=retained)
    deadline = time.monotonic() + 3
    if info.rc != mqtt.MQTT_ERR_SUCCESS:
        raise ConnectionError(mqtt.error_string(info.rc))
    while not info.is_published():
        if time.monotonic() >= deadline:
            raise TimeoutError("Publish timed out")
        pump(client, 0.2)


def publish_changes(client, device, data, last):
    for topic, body in data.items():
        if last.get(topic) == body:
            continue
        payload = json.dumps(dict(version=1, device_id=device, **body),
                             separators=(",", ":"), allow_nan=False)
        send(client, f"exomonitor/{device}/{topic}", payload, topic == "alerts")
        last[topic] = body


def run(config):
    device, host, port, username, password, tls = config
    base = f"exomonitor/{device}/"
    delay = 1
    connections = failures = skipped = 0
    last_row = None
    storage_failed = False
    event_id = clock_id = 0
    while not stopping:
        # A fresh client discards obsolete in-flight state on each attempt.
        client = mqtt.Client(mqtt.CallbackAPIVersion.VERSION2, client_id=f"exomonitor-{device}",
                             protocol=mqtt.MQTTv311, clean_session=True, reconnect_on_failure=False)
        client.username_pw_set(username, password)
        if tls:
            client.tls_set_context(tls)
        client.will_set(base + "status", "offline", qos=1, retain=True)
        client.connect_timeout = 5
        client.max_queued_messages_set(4)
        try:
            status("connecting")
            client.connect(host, port, keepalive=20)
            deadline = time.monotonic() + 5
            while not client.is_connected() and not stopping:
                if time.monotonic() >= deadline:
                    raise TimeoutError("No CONNACK")
                pump(client, 0.2)
            if stopping:
                return
            send(client, base + "status", "online", True)
            connections += 1
            print("MQTT connected.", flush=True)
            delay = 1
            last = {}
            poll = heartbeat = 0
            while not stopping:
                now = time.monotonic()
                if now >= heartbeat:
                    status("connected")
                    heartbeat = now + 10
                if now >= poll:
                    poll = now + 1
                    try:
                        data, row, event_id, clock_id = read_state(event_id, clock_id)
                    except sqlite3.Error:
                        if not storage_failed:
                            print("Storage unavailable. Preserving retained alerts.", flush=True)
                        storage_failed = True
                        event_id = clock_id = 0
                        data = {"health": dict(storage="unavailable", collector="unknown", metrics=None)}
                    else:
                        # Schema 5 writes four consecutive IDs per installed snapshot.
                        if row and last_row:
                            skipped += max(0, (row - last_row) // 4 - 1)
                        if row != last_row:
                            last.pop("telemetry", None)
                        last_row = row
                        if storage_failed:
                            print("Storage recovered.", flush=True)
                            last.clear()
                        storage_failed = False
                    data["health"]["mqtt"] = dict(
                        reconnects=connections - 1, publish_failures=failures, snapshots_skipped=skipped,
                    )
                    try:
                        publish_changes(client, device, data, last)
                    except OSError:
                        failures += 1
                        raise
                pump(client, max(0, min(0.2, poll - time.monotonic())))
            send(client, base + "status", "offline", True)
            client.disconnect()
        except OSError as error:
            if stopping:
                return
            status("disconnected")
            reason = str(error) if type(error) is ConnectionError else type(error).__name__
            print(f"MQTT unavailable ({reason}). Retrying in {delay} s.", flush=True)
        finally:
            # On failure close without DISCONNECT so the broker sends the Will.
            if client.socket() is not None:
                client.socket().close()
        until = time.monotonic() + delay
        while not stopping and time.monotonic() < until:
            time.sleep(0.2)
        delay = min(30, delay * 2)


def stop(signum, frame):
    global stopping
    stopping = True


if __name__ == "__main__":
    signal.signal(signal.SIGTERM, stop)
    signal.signal(signal.SIGINT, stop)
    try:
        config = settings()
    except (ConfigError, KeyError, ValueError, OSError):
        raise SystemExit("Check the MQTT configuration, credentials and CA file.") from None
    run(config)
