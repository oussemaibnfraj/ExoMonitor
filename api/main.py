"""Read-only HTTP access to the collector's latest committed observations."""

from contextlib import closing
from datetime import UTC, datetime
import os
from pathlib import Path
import sqlite3
from typing import Literal

from fastapi import FastAPI, HTTPException
from pydantic import BaseModel

app = FastAPI(title="ExoMonitor")
DATABASE = Path(os.getenv("EXOMONITOR_DB", "/var/lib/exomonitor/history.db"))
UNITS = {"temperature": "°C", "humidity": "%RH", "voc_index": "index", "light": "lx"}
STALE_SECONDS = 30


class Channel(BaseModel):
    id: str
    value: float | None
    unit: str
    quality: Literal["ok", "unreadable", "malformed", "unavailable"]
    observed_at: datetime | None
    age_seconds: float | None
    freshness: Literal["fresh", "stale", "unknown"]


class Snapshot(BaseModel):
    server_time: datetime
    channels: list[Channel]


def read_latest():
    uri = DATABASE.resolve().as_uri() + "?mode=ro"
    with closing(sqlite3.connect(uri, uri=True, timeout=0.1)) as db:
        # Keep all four reads on one snapshot, even if the collector commits.
        db.execute("BEGIN")
        if db.execute("PRAGMA user_version").fetchone()[0] != 4:
            raise sqlite3.DatabaseError("Expected ExoMonitor schema v4")
        clock = db.execute(
            "SELECT details FROM events WHERE channel='collector' "
            "AND kind IN ('startup', 'clock_sync') ORDER BY id DESC LIMIT 1"
        ).fetchone()
        # Read backwards by row ID. UTC can jump, and using the channel/time
        # index here makes SQLite sort the entire channel history by ID.
        rows = {
            name: db.execute(
                "SELECT observed_at_ms, value, unit, quality FROM measurements NOT INDEXED "
                "WHERE channel=? ORDER BY id DESC LIMIT 1", (name,)
            ).fetchone()
            for name in UNITS
        }
    return clock == ("UTC synchronized",), rows


@app.get("/api/v1/sensors/latest")
def latest() -> Snapshot:
    try:
        synchronized, rows = read_latest()
    except sqlite3.Error as error:
        raise HTTPException(503, "Measurement storage unavailable") from error

    now = datetime.now(UTC)
    channels = []
    for name, row in rows.items():
        value, unit, quality = None, UNITS[name], "unavailable"
        observed = age = None
        freshness = "unknown"
        if row is not None:
            timestamp, value, unit, quality = row
            observed = datetime.fromtimestamp(timestamp / 1000, UTC)
            if synchronized and observed <= now:
                age = (now - observed).total_seconds()
                freshness = "stale" if age >= STALE_SECONDS else "fresh"
        channels.append(Channel(
            id=name, value=value, unit=unit, quality=quality,
            observed_at=observed, age_seconds=age, freshness=freshness,
        ))
    return Snapshot(server_time=now, channels=channels)
