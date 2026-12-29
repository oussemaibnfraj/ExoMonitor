"""Compare authenticated read routes with live SQLite without printing credentials."""
from contextlib import closing
from datetime import datetime, timedelta
from http.client import HTTPSConnection
import json
from pathlib import Path
import sqlite3
import ssl
import sys
import time
from urllib.parse import urlencode


config = Path("/etc/exomonitor")
context = ssl.create_default_context(cafile=str(config / "server.crt"))
headers = {"Authorization": "Bearer " + (config / "owner").read_text().strip()}


def get(route, auth=True):
    with closing(HTTPSConnection(sys.argv[1], 8443, context=context, timeout=5)) as connection:
        connection.request("GET", "/api/v1/" + route, headers=headers if auth else {})
        response = connection.getresponse()
        if response.status != (200 if auth else 401):
            raise RuntimeError(f"{route} returned {response.status}")
        if auth:
            return response.read()


for attempt in range(15):
    try:
        get("settings", False)
        break
    except ConnectionRefusedError:
        if attempt == 14:
            raise
        time.sleep(1)

settings = json.loads(get("settings"))
sample = json.loads(get("sensors/latest"))
with closing(sqlite3.connect("file:/var/lib/exomonitor/history.db?mode=ro", uri=True)) as db:
    assert settings["revision"] == db.execute("SELECT revision FROM settings").fetchone()[0]
    for entry in sample["channels"]:
        ms = round(datetime.fromisoformat(entry["observed_at"]).timestamp() * 1000)
        assert db.execute("SELECT 1 FROM measurements WHERE channel=? AND observed_at_ms=? "
                          "AND value IS ? AND quality=? AND unit=?",
                          (entry["id"], ms, entry["value"], entry["quality"], entry["unit"])).fetchone()
end = datetime.fromisoformat(sample["server_time"])
params = urlencode({"channel": "light", "from": end - timedelta(hours=1), "to": end})
points = json.loads(get("history?" + params))["points"]
rows = get("history.csv?" + params).splitlines()[1:]
assert len(rows) == sum(point["attempts"] for point in points)
for route in ("alerts", "motion", "health"):
    json.loads(get(route))
print(f"Verified HTTPS, authentication, settings revision {settings['revision']}, "
      f"four channels, {len(rows)} light samples, alerts, motion and health.")
