"""Exercise the read route with a separate WAL writer and synthetic data."""

from pathlib import Path
import sqlite3
from tempfile import TemporaryDirectory
import time
import unittest
from unittest.mock import patch

from api import main


class LatestTests(unittest.TestCase):
    def setUp(self):
        folder = self.enterContext(TemporaryDirectory())
        path = Path(folder) / "test history.db"
        self.enterContext(patch.object(main, "DATABASE", path))
        self.db = sqlite3.connect(path)
        self.addCleanup(self.db.close)
        self.db.execute("PRAGMA journal_mode=WAL")
        migrations = Path(__file__).resolve().parents[1] / "db/migrations"
        for migration in sorted(migrations.glob("*.sql")):
            self.db.executescript(migration.read_text(encoding="utf-8"))

    def test_motion_summary_includes_all_pages_and_separates_five_minute_gaps(self):
        end = 7_200_000
        start = end - 3_600_000
        times = [start - 1, *range(start, start + 201), start + 300_200, end]
        self.db.executemany(
            "INSERT INTO events(kind,channel,severity,opened_at_ms,pulse_count) "
            "VALUES ('motion','pir','info',?,2)", [(t,) for t in times])
        self.db.commit()
        with patch.object(main.time, "time_ns", return_value=end * 1_000_000):
            self.assertEqual(main.motion_summary(), {
                "end": main.utc(end), "last": main.utc(start + 300_200),
                "active_minutes": 2, "periods": 2, "longest_gap_s": 3299, "pulses": 404,
            })

    def test_latest_attempt_and_clock_sync(self):
        now = time.time_ns() // 1_000_000
        self.db.executemany(
            "INSERT INTO measurements(channel, observed_at_ms, value, unit, quality) "
            "VALUES (?, ?, ?, ?, ?)",
            [
                ("light", now, 0, "lx", "ok"),
                ("temperature", now + 5000, 22, "°C", "ok"),
                ("temperature", now, None, "°C", "malformed"),
                ("humidity", now - 45000, 49, "%RH", "ok"),
            ],
        )
        self.db.commit()
        result = {c.id: c for c in main.latest().channels}
        self.assertEqual(result["light"].value, 0)
        self.assertEqual(result["light"].freshness, "unknown")
        self.assertEqual(result["temperature"].quality, "malformed")
        self.assertIsNone(result["temperature"].value)
        self.assertEqual(result["voc_index"].quality, "unavailable")
        self.assertIsNone(result["voc_index"].observed_at)

        self.db.execute(
            "INSERT INTO events(kind, channel, severity, opened_at_ms, closed_at_ms, details) "
            "VALUES ('clock_sync', 'collector', 'info', ?, ?, 'UTC synchronized')", (now, now)
        )
        self.db.commit()
        result = {c.id: c for c in main.latest().channels}
        self.assertEqual(result["light"].freshness, "fresh")
        self.assertEqual(result["humidity"].freshness, "stale")
        self.assertEqual(result["humidity"].value, 49)

    def test_empty_and_missing_are_different(self):
        channels = main.latest().channels
        self.assertEqual(len(channels), 4)
        self.assertTrue(all(c.quality == "unavailable" for c in channels))
        missing = main.DATABASE.with_name("missing.db")
        with patch.object(main, "DATABASE", missing):
            with self.assertRaises(main.HTTPException) as caught:
                main.latest()
        self.assertEqual(caught.exception.status_code, 503)
        self.assertFalse(missing.exists())
