"""ExoMonitor HTTP interface. Only the collector writes to storage."""

import asyncio
from collections import deque
from contextlib import closing, contextmanager
import csv
from datetime import UTC, datetime, timedelta
import io
from ipaddress import ip_address, ip_network
import os
from pathlib import Path
import sqlite3
from typing import Annotated, Literal
import secrets
import time

from fastapi import FastAPI, HTTPException, Query, Request, Response
from fastapi.responses import FileResponse, JSONResponse
from fastapi.staticfiles import StaticFiles
from pydantic import AwareDatetime, BaseModel
from . import commands
from .password import verify

app = FastAPI(title="ExoMonitor")
app.include_router(commands.router)
DATABASE = Path(os.getenv("EXOMONITOR_DB", "/var/lib/exomonitor/history.db"))
UNITS = {"temperature": "°C", "humidity": "%RH", "voc_index": "index", "light": "lx"}
STALE_SECONDS = 30
TOKEN_FILE = os.getenv("EXOMONITOR_TOKEN_FILE")
TOKEN = Path(TOKEN_FILE).read_bytes().strip() if TOKEN_FILE else b""
PASSWORD_FILE = os.getenv("EXOMONITOR_PASSWORD_FILE")
PASSWORD = Path(PASSWORD_FILE).read_text().strip() if PASSWORD_FILE else ""
login_lock = asyncio.Lock()
failures = deque()
LAN = ip_network(os.getenv("EXOMONITOR_LAN", "127.0.0.0/8"))
WEB = Path(__file__).resolve().parents[1] / "web/dist"
SESSION = "/api/v1/session"
COOKIE = "__Host-exomonitor"
LIFETIME = 8 * 3600
# One Uvicorn process. Restarting the API revokes all browser sessions.
sessions: dict[str, float] = {}


if (WEB / "index.html").is_file():
    app.mount("/assets", StaticFiles(directory=WEB / "assets"), name="assets")

    @app.get("/", include_in_schema=False)
    def dashboard():
        return FileResponse(WEB / "index.html")


@app.post(SESSION, status_code=204)
async def sign_in(request: Request):
    if not PASSWORD:
        raise HTTPException(503, "Dashboard password not configured")
    # Avoid reflecting credentials in validation errors. Bound input before hashing.
    password = bytearray()
    async for chunk in request.stream():
        if len(password) + len(chunk) > 512:
            raise HTTPException(413)
        password.extend(chunk)
    # One owner on a small Pi. Limit concurrent work and failed attempts.
    async with login_lock:
        now = time.monotonic()
        while failures and failures[0] <= now - 60:
            failures.popleft()
        if len(failures) >= 5:
            raise HTTPException(429, "Try again in a minute", headers={"Retry-After": "60"})
        if not await asyncio.to_thread(verify, password, PASSWORD):
            failures.append(now)
            raise HTTPException(401, "Invalid password")
        failures.clear()
    now = time.monotonic()
    sessions.pop(request.cookies.get(COOKIE), None)
    for key in list(sessions):
        if sessions[key] <= now:
            del sessions[key]
    if len(sessions) >= 16:
        del sessions[next(iter(sessions))]
    key = secrets.token_urlsafe(32)
    sessions[key] = now + LIFETIME
    response = Response(status_code=204)
    response.set_cookie(COOKIE, key, max_age=LIFETIME, secure=True, httponly=True, samesite="strict")
    return response


@app.get(SESSION, status_code=204)
async def session_status():
    return Response(status_code=204)


@app.delete(SESSION, status_code=204)
async def sign_out(request: Request):
    sessions.pop(request.cookies.get(COOKIE), None)
    response = Response(status_code=204)
    response.delete_cookie(COOKIE, secure=True, httponly=True, samesite="strict")
    return response


@app.middleware("http")
async def authorize(request: Request, call_next):
    peer = ip_address(request.client.host)
    if not peer.is_loopback and peer not in LAN:
        return Response(status_code=403)
    # Without installed credentials only the loopback development demo works.
    demo = (not TOKEN_FILE and peer.is_loopback and request.method == "GET"
            and request.url.path in {"/api/v1/sensors/latest", "/docs", "/openapi.json"})
    if not demo:
        if request.url.scheme != "https" or len(TOKEN) < 32:
            return Response(status_code=403)
        path = request.url.path
        public = request.method in ("GET", "HEAD") and (path == "/" or path.startswith("/assets/"))
        if not public:
            header = request.headers.get("authorization")
            bearer = path != SESSION and header and secrets.compare_digest(header.encode(), b"Bearer " + TOKEN)
            login = request.method == "POST" and path == SESSION
            cookie = request.cookies.get(COOKIE)
            browser = (not header and not login and path.startswith("/api/v1/") and
                       sessions.get(cookie, 0) > time.monotonic())
            if not login and not bearer and not browser:
                return Response(status_code=401, headers={"WWW-Authenticate": "Bearer", "Cache-Control": "no-store"})
            # Browser writes (including login) require an exact origin and a
            # non-simple request. Do not enable cross-origin access here.
            if (browser or path == SESSION) and request.method not in ("GET", "HEAD"):
                if (request.headers.get("origin") != f"https://{request.url.netloc}" or
                        request.headers.get("x-exomonitor") != "1"):
                    return Response(status_code=403)
            if login and (header or request.headers.get("content-type", "").split(";")[0] != "text/plain"):
                return Response(status_code=401)
    response = await call_next(request)
    response.headers["Cache-Control"] = "no-store"
    response.headers["X-Content-Type-Options"] = "nosniff"
    response.headers["Referrer-Policy"] = "no-referrer"
    if request.url.path == "/":
        response.headers["Content-Security-Policy"] = (
            "default-src 'self'; style-src 'self' 'unsafe-inline'; frame-ancestors 'none'; "
            "object-src 'none'; base-uri 'none'; form-action 'self'")
    return response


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


class LiveSnapshot(Snapshot):
    source: Literal["live", "stored"]


@contextmanager
def database():
    uri = DATABASE.resolve().as_uri() + "?mode=ro"
    with closing(sqlite3.connect(uri, uri=True, timeout=0.1)) as db:
        # Keep all four reads on one snapshot, even if the collector commits.
        db.execute("BEGIN")
        if db.execute("PRAGMA user_version").fetchone()[0] not in (4, 5):
            raise sqlite3.DatabaseError("Unsupported ExoMonitor schema")
        yield db


@app.exception_handler(sqlite3.Error)
async def storage_failure(request, error):
    return JSONResponse({"detail": "Measurement storage unavailable"}, status_code=503)


def synchronized(db):
    return db.execute(
        "SELECT details FROM events WHERE channel='collector' "
        "AND kind IN ('startup', 'clock_sync') ORDER BY id DESC LIMIT 1"
    ).fetchone() == ("UTC synchronized",)


def read_latest():
    with database() as db:
        clock = synchronized(db)
        period = db.execute("SELECT snapshot_s FROM settings").fetchone()[0] if (
            db.execute("PRAGMA user_version").fetchone()[0] == 5) else 10
        # Read backwards by row ID. UTC can jump, and using the channel/time
        # index here makes SQLite sort the entire channel history by ID.
        rows = {
            name: db.execute(
                "SELECT observed_at_ms, value, unit, quality FROM measurements NOT INDEXED "
                "WHERE channel=? ORDER BY id DESC LIMIT 1", (name,)
            ).fetchone()
            for name in UNITS
        }
    return clock, rows, max(STALE_SECONDS, period * 3)


@app.get("/api/v1/sensors/latest")
def latest() -> Snapshot:
    try:
        clock_ok, rows, stale_after = read_latest()
    except sqlite3.Error as error:
        raise HTTPException(503, "Measurement storage unavailable") from error
    return make_snapshot(clock_ok, rows, stale_after)


def make_snapshot(clock_ok, rows, stale_after):

    now = datetime.now(UTC)
    channels = []
    for name, row in rows.items():
        value, unit, quality = None, UNITS[name], "unavailable"
        observed = age = None
        freshness = "unknown"
        if row is not None:
            timestamp, value, unit, quality = row
            observed = datetime.fromtimestamp(timestamp / 1000, UTC)
            if clock_ok and observed <= now:
                age = (now - observed).total_seconds()
                freshness = "stale" if age >= stale_after else "fresh"
        channels.append(Channel(
            id=name, value=value, unit=unit, quality=quality,
            observed_at=observed, age_seconds=age, freshness=freshness,
        ))
    return Snapshot(server_time=now, channels=channels)


def live_row(name, timestamp, raw):
    if raw == "unavailable":
        return None
    if raw in ("unreadable", "malformed"):
        return int(timestamp), None, UNITS[name], raw
    return int(timestamp), float(raw), UNITS[name], "ok"


@app.get("/api/v1/sensors/live")
def live() -> LiveSnapshot:
    try:
        synced, tha_ms, temp, humidity, voc, light_ms, lux = commands.request("LIVE").split()
        rows = {
            "temperature": live_row("temperature", tha_ms, temp),
            "humidity": live_row("humidity", tha_ms, humidity),
            "voc_index": live_row("voc_index", tha_ms, voc),
            "light": live_row("light", light_ms, lux),
        }
        # Three missed intervals of the slowest channel (light).
        snapshot = make_snapshot(synced == "1", rows, 6)
        source = "live"
    except (HTTPException, ValueError, OverflowError, OSError):
        snapshot = latest()
        source = "stored"
    return LiveSnapshot(source=source, server_time=snapshot.server_time, channels=snapshot.channels)


Sensor = Literal["temperature", "humidity", "voc_index", "light"]
Start = Annotated[AwareDatetime, Query(alias="from")]
Limit = Annotated[int, Query(ge=1, le=200)]
Before = Annotated[int | None, Query(gt=0, le=2**63 - 1)]


def utc(ms):
    return datetime.fromtimestamp(ms / 1000, UTC).isoformat(timespec="milliseconds").replace("+00:00", "Z")


def bounds(start, end):
    if start >= end or end - start > timedelta(days=90):
        raise HTTPException(422, "Choose an increasing range of at most 90 days")
    # Millisecond timestamps in [from, to). Round both boundaries up.
    epoch = datetime(1970, 1, 1, tzinfo=UTC)
    return tuple(-((epoch - t) // timedelta(milliseconds=1)) for t in (start, end))


SAMPLES = " FROM measurements WHERE channel=? AND observed_at_ms>=? AND observed_at_ms<?"


@app.get("/api/v1/history")
def history(channel: Sensor, start: Start, to: AwareDatetime,
            limit: Annotated[int, Query(ge=1, le=2000)] = 500):
    lo, hi = bounds(start, to)
    width = max(1, (hi - lo + limit - 1) // limit)
    with database() as db:
        rows = db.execute(
            "SELECT (observed_at_ms-?)/? AS bucket, min(value), avg(value), max(value), "
            "count(value), count(*)" + SAMPLES + " GROUP BY bucket ORDER BY bucket",
            (lo, width, channel, lo, hi)).fetchall()
    return {"channel": channel, "unit": UNITS[channel], "bucket_ms": width,
            "points": [dict(start=utc(lo + i * width), min=a, mean=b, max=c,
                            valid_count=n, attempts=total) for i, a, b, c, n, total in rows]}


@app.get("/api/v1/history.csv")
def export(channel: Sensor, start: Start, to: AwareDatetime):
    with database() as db:
        rows = db.execute(
            "SELECT observed_at_ms, value, unit, quality" + SAMPLES +
            " ORDER BY observed_at_ms,id LIMIT 10001", (channel, *bounds(start, to))).fetchall()
    if len(rows) > 10000:
        raise HTTPException(422, "More than 10000 rows. Request a shorter interval.")
    output = io.StringIO()
    writer = csv.writer(output)
    writer.writerow(["observed_at", "channel", "value", "unit", "quality"])
    writer.writerows((utc(t), channel, v, unit, quality) for t, v, unit, quality in rows)
    return Response(output.getvalue(), media_type="text/csv",
                    headers={"Content-Disposition": f'attachment; filename="{channel}.csv"'})


def events(motion, start, end, before, limit, state=None, severity=None):
    filters = ["kind='motion'" if motion else "kind IN ('sensor_fault','high_temperature')"]
    params = []
    if start and end and start >= end:
        raise HTTPException(422, "from must precede to")
    for sql, value in [("opened_at_ms>=?", start), ("opened_at_ms<?", end),
                       ("id<?", before), ("severity=?", severity)]:
        if value is not None:
            filters.append(sql)
            params.append(round(value.timestamp() * 1000) if isinstance(value, datetime) else value)
    if state:
        filters.append("closed_at_ms IS NULL" if state == "open" else "closed_at_ms IS NOT NULL")
    with database() as db:
        db.row_factory = sqlite3.Row
        rows = db.execute("SELECT * FROM events WHERE " + " AND ".join(filters) +
                          " ORDER BY id DESC LIMIT ?", [*params, limit + 1]).fetchall()
    items = []
    for row in rows[:limit]:
        item = dict(row)
        item["opened_at"] = utc(item.pop("opened_at_ms"))
        closed = item.pop("closed_at_ms")
        item["closed_at"] = utc(closed) if closed is not None else None
        items.append(item)
    return {"items": items, "next_before": items[-1]["id"] if len(rows) > limit else None}


@app.get("/api/v1/alerts")
def alerts(start: Annotated[AwareDatetime | None, Query(alias="from")] = None,
           to: AwareDatetime | None = None, before: Before = None, limit: Limit = 50,
           state: Literal["open", "closed"] | None = None,
           severity: Literal["info", "warning", "critical"] | None = None):
    return events(False, start, to, before, limit, state, severity)


@app.get("/api/v1/motion/summary")
def motion_summary():
    end = time.time_ns() // 1_000_000
    start = end - 3_600_000
    previous = None
    minutes = set()
    pulses = periods = longest = 0
    # Use the existing retention index. Motion is a point event.
    with database() as db:
        for at, count in db.execute(
            "SELECT opened_at_ms, pulse_count FROM events WHERE kind='motion' "
            "AND COALESCE(closed_at_ms, opened_at_ms)>=? "
            "AND COALESCE(closed_at_ms, opened_at_ms)<? ORDER BY COALESCE(closed_at_ms, opened_at_ms)",
            (start, end)
        ):
            gap = at - (previous if previous is not None else start)
            if previous is None or gap >= 300_000:
                periods += 1
            longest = max(longest, gap)
            minutes.add((at - start) // 60_000)
            pulses += count
            previous = at
    longest = max(longest, end - (previous if previous is not None else start))
    return dict(end=utc(end), last=utc(previous) if previous is not None else None,
                active_minutes=len(minutes), periods=periods, longest_gap_s=longest // 1000,
                pulses=pulses)


@app.get("/api/v1/motion")
def motion(start: Annotated[AwareDatetime | None, Query(alias="from")] = None,
           to: AwareDatetime | None = None, before: Before = None, limit: Limit = 50):
    return events(True, start, to, before, limit)


def mqtt_status():
    # The optional service owns this runtime directory. No broker calls here.
    try:
        state, updated = Path("/run/exomonitor-mqtt/status").read_text(encoding="ascii").split()
        if state in ("connected", "connecting", "disconnected") and 0 <= time.monotonic() - float(updated) < 45:
            return state
    except FileNotFoundError:
        return "stopped" if Path("/etc/exomonitor/mqtt.conf").is_file() else "disabled"
    except (OSError, ValueError):
        pass
    return "unknown"


@app.get("/api/v1/health")
def health():
    result = dict(api="ok", storage="unavailable", collector="unknown", mqtt=mqtt_status(), metrics=None)
    try:
        with database() as db:
            clock_ok = synchronized(db)
            db.row_factory = sqlite3.Row
            row = db.execute("SELECT * FROM health ORDER BY id DESC LIMIT 1").fetchone()
    except sqlite3.Error:
        return result
    result["storage"] = "readable"
    if row:
        metrics = dict(row)
        observed = metrics.pop("observed_at_ms")
        metrics["observed_at"] = utc(observed)
        result["metrics"] = metrics
        age = datetime.now(UTC).timestamp() - observed / 1000
        if clock_ok and age >= 0:
            result["collector"] = "stale" if age >= 90 else "fresh"
    return result
