"""Linux integration check with synthetic files, temporary TLS and no live devices."""

from contextlib import closing, contextmanager
from http.client import HTTPSConnection
import json
import os
from pathlib import Path
import secrets
import socket
import sqlite3
import ssl
import subprocess
import sys
import tempfile
import time

from password import encode


@contextmanager
def running(command, **kwargs):
    with subprocess.Popen(command, **kwargs) as process:
        try:
            yield process
        finally:
            process.terminate()
            process.wait(timeout=5)


def check_browser(port, ctx, token, password):
    def send(method, expected, headers, route="session", body=None):
        with closing(HTTPSConnection("127.0.0.1", port, context=ctx, timeout=4)) as client:
            client.request(method, "/api/v1/" + route, body=body, headers=headers)
            result = client.getresponse()
            result.read()
            assert result.status == expected, (method, route, result.status)
            return result.getheader("Set-Cookie")

    origin = {"Origin": f"https://127.0.0.1:{port}", "X-ExoMonitor": "1"}
    owner = {"Authorization": "Bearer " + token.read_text()}
    send("GET", 401, {})
    send("POST", 403, owner)
    login = origin | {"Content-Type": "text/plain;charset=UTF-8"}
    send("POST", 401, owner | login)
    send("POST", 401, login, body=token.read_bytes())
    send("POST", 403, login | {"Origin": "https://other.invalid"}, body=password)
    cookie = send("POST", 204, login, body=password)
    assert cookie.startswith("__Host-exomonitor=")
    assert {"secure", "httponly", "samesite=strict", "path=/", "max-age=28800"} <= set(cookie.lower().split("; "))
    browser = {"Cookie": cookie.split(";")[0]}
    send("GET", 204, browser)
    send("GET", 200, browser, "health")
    send("POST", 401, browser | origin)
    send("PUT", 403, browser | origin | {"Origin": "https://other.invalid"}, "settings")
    send("DELETE", 403, browser | {"Origin": origin["Origin"]})
    send("DELETE", 204, browser | origin)
    send("GET", 401, browser)
    for _ in range(5):
        send("POST", 401, login, body=b"incorrect")
    send("POST", 429, login, body=password)
    send("GET", 200, owner, "health")
    print("Browser sign-in, protected reads, origin checks and session revocation passed")


def check(folder, collector):
    path = folder / "fixture.db"
    control = folder / "control.sock"
    cert, key = folder / "test.crt", folder / "test.key"
    token = folder / "token"
    token.write_text(secrets.token_hex(32))
    password = secrets.token_urlsafe(24)
    verifier = folder / "password"
    verifier.write_text(encode(password))
    subprocess.run(["openssl", "req", "-x509", "-newkey", "rsa:2048", "-nodes",
                    "-keyout", key, "-out", cert, "-days", "1", "-subj", "/CN=localhost",
                    "-addext", "subjectAltName=IP:127.0.0.1"], check=True, stderr=subprocess.DEVNULL)
    ctx = ssl.create_default_context(cafile=str(cert))
    with socket.socket() as sock:
        sock.bind(("127.0.0.1", 0))
        port = sock.getsockname()[1]

    def call(route, expected=200, method="GET", payload=None, auth=True):
        headers = {"Content-Type": "application/json"}
        if auth:
            headers["Authorization"] = "Bearer " + token.read_text()
        with closing(HTTPSConnection("127.0.0.1", port, context=ctx, timeout=4)) as client:
            client.request(method, "/api/v1/" + route, json.dumps(payload) if payload else None, headers)
            result = client.getresponse()
            body = result.read()
            assert result.status == expected, (route, result.status, body[:300])
            if expected == 200:
                assert result.getheader("Cache-Control") == "no-store"
                return body.decode() if ".csv" in route else json.loads(body)

    with closing(sqlite3.connect(path)) as db:
        db.execute("PRAGMA journal_mode=WAL")
        for migration in sorted(Path("db/migrations").glob("00[1-4]*.sql")):
            db.executescript(migration.read_text())
        db.executescript("""
            INSERT INTO measurements(channel,observed_at_ms,value,unit,quality) VALUES
            ('light',3000,12,'lx','ok'), ('light',1000,0,'lx','ok'),
            ('light',2000,NULL,'lx','unreadable'), ('light',4000,25,'lx','ok');
            INSERT INTO events(kind,channel,severity,opened_at_ms,pulse_count) VALUES
            ('motion','pir','info',1000,3), ('sensor_fault','light','warning',2000,NULL);
        """)
    env = dict(os.environ, EXOMONITOR_DB=str(path), EXOMONITOR_SOCKET=str(control),
               EXOMONITOR_TOKEN_FILE=str(token), EXOMONITOR_PASSWORD_FILE=str(verifier),
               EXOMONITOR_LAN="127.0.0.0/8")
    server = [sys.executable, "-B", "-m", "uvicorn", "api.main:app", "--port", str(port),
              "--no-proxy-headers", "--no-access-log", "--ssl-certfile", cert, "--ssl-keyfile", key]
    writer = [collector, "--database", path, "--socket", control,
              "tests/fixtures/synthetic-tha.txt", "tests/fixtures/synthetic-light.txt"]
    query = "?channel=light&from=1970-01-01T00:00:01Z&to=1970-01-01T00:00:04Z"
    with running(server, env=env) as api:
        for _ in range(100):
            try:
                call("history" + query, 401, auth=False)
                break
            except ConnectionRefusedError:
                assert api.poll() is None
                time.sleep(.1)
        else:
            raise RuntimeError("API did not start")
        check_browser(port, ctx, token, password.encode())
        call("settings", 401, "PUT", {}, False)
        call("settings", 503)
        call("history" + query + "&limit=0", 422)
        call("history" + query.replace("light", "invalid"), 422)
        point, = call("history" + query + "&limit=1")["points"]
        assert (point["min"], point["mean"], point["max"], point["valid_count"], point["attempts"]) == (0, 6, 12, 2, 3)
        csv = call("history.csv" + query).splitlines()
        assert len(csv) == 4 and ",0.0,lx,ok" in csv[1] and ",,lx,unreadable" in csv[2]
        assert call("motion")["items"][0]["pulse_count"] == 3
        assert [e["kind"] for e in call("alerts?state=open")["items"]] == ["sensor_fault"]
        assert call("health")["metrics"] is None
        print("HTTPS, authorization, history, CSV, alerts, motion and empty health passed")
        saved = call("sensors/live")
        assert saved["source"] == "stored" and saved["channels"][3]["value"] == 25
        with running(writer):
            time.sleep(.4)
            initial = call("settings")
            live = call("sensors/live")
            assert live["source"] == "live" and live["channels"][0]["value"] == 23.15
            assert live["channels"][3]["value"] == 123.45
            assert call("sensors/latest")["channels"][3]["value"] == 25
            print("Live readings before the first snapshot and saved fallback passed")
            call("settings", 422, "PUT", dict(initial, clear_c=initial["high_c"]))
            with socket.socket(socket.AF_UNIX, socket.SOCK_SEQPACKET) as peer:
                peer.settimeout(2)
                peer.connect(str(control))
                peer.sendall(b"PUT 0 0 30 90 0 35 32 120 0")
                assert peer.recv(100) == b"422"
            assert call("settings") == initial
            change = dict(initial, snapshot_s=1)
            with closing(sqlite3.connect(path)) as blocker:
                blocker.execute("BEGIN IMMEDIATE")
                call("settings", 503, "PUT", change)
                assert call("settings") == initial
            applied = call("settings", 200, "PUT", change)
            assert applied == dict(change, revision=1)
            call("settings", 409, "PUT", change)
            time.sleep(1.3)
            assert call("sensors/latest")["channels"][0]["value"] == 23.15
        with running(writer):
            time.sleep(.4)
            assert call("settings") == applied
            api.terminate()
            api.wait(timeout=5)
            with closing(sqlite3.connect(path)) as db:
                count = db.execute("SELECT count(*) FROM measurements").fetchone()[0]
                time.sleep(1.4)
                assert db.execute("SELECT count(*) FROM measurements").fetchone()[0] >= count + 4
                assert db.execute("PRAGMA quick_check").fetchone() == ("ok",)
        print("v4 upgrade, independent validation, lock rollback, conflict, restart and API outage passed")


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as temp:
        check(Path(temp), sys.argv[1])
