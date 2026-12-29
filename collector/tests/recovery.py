"""Exercise the real collector with replaceable files, without touching hardware."""

import signal
import sqlite3
from contextlib import closing
from datetime import datetime
import subprocess
import sys
import tempfile
import time
import unittest
from pathlib import Path


class DatabaseTest(unittest.TestCase):
    def test_snapshot_matches_terminal(self):
        with tempfile.TemporaryDirectory() as folder:
            tha = Path(folder) / "tha"
            light = Path(folder) / "light"
            db = Path(folder) / "unavailable" / "test.db"
            tha.write_text("12 2750 2315 4130 5245 26381 102\n")
            light.write_text("bad\n")
            with subprocess.Popen(
                [executable, "--timing", "--database", db, tha, light],
                stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True,
            ) as proc:
                latest = {}
                failures = 0
                recovered = False
                counts = {"THA": 0, "Light": 0}
                try:
                    for line in proc.stdout:
                        if "Cannot open database" in line:
                            failures += 1
                            if failures == 2:
                                db.parent.mkdir()
                        if "SQLite database opened after retry" in line:
                            self.assertGreaterEqual(counts["THA"], 2)
                            recovered = True
                        if line.startswith("Snapshot saved"):
                            break
                        if " late_us=" in line:
                            stamp, channel = line.split()[:2]
                            counts[channel] += 1
                            utc = datetime.fromisoformat(stamp[:-1] + "+00:00")
                            latest[channel] = round(utc.timestamp() * 1000)
                finally:
                    proc.terminate()
                    proc.communicate(timeout=3)

            self.assertEqual(failures, 2)
            self.assertTrue(recovered)
            self.assertEqual(counts, {"THA": 11, "Light": 6})
            self.check_open(tha, db, "SQLite database opened", restored="sensor_fault (light)")
            with closing(sqlite3.connect(db)) as conn:
                faults = conn.execute("SELECT channel,details,closed_at_ms FROM events "
                                      "WHERE kind='sensor_fault'")
                self.assertEqual(faults.fetchall(), [("light", "malformed", None)])
                rows = conn.execute("SELECT channel, observed_at_ms, value, unit, quality "
                                    "FROM measurements ORDER BY id")
                self.assertEqual(rows.fetchall(), [
                    ("temperature", latest["THA"], 23.15, "°C", "ok"),
                    ("humidity", latest["THA"], 52.45, "%RH", "ok"),
                    ("voc_index", latest["THA"], 102, "index", "ok"),
                    ("light", latest["Light"], None, "lx", "malformed"),
                ])

    def test_open_and_reopen(self):
        with tempfile.TemporaryDirectory() as folder:
            tha = Path(folder) / "tha"
            tha.write_text("12 2750 2315 4130 5245 26381 102\n")
            db = Path(folder) / "test.db"
            self.check_open(tha, db, "SQLite database opened")
            with closing(sqlite3.connect(db)) as conn:
                self.assertEqual(conn.execute("PRAGMA user_version").fetchone(), (4,))
                self.assertEqual(conn.execute("PRAGMA journal_mode").fetchone(), ("wal",))
                columns = conn.execute("PRAGMA index_info(measurements_channel_time)")
                self.assertEqual([row[2] for row in columns], ["channel", "observed_at_ms"])
                insert = ("INSERT INTO measurements(channel, observed_at_ms, value, unit, quality) "
                          "VALUES ('light', 1234, ?, 'lx', ?)")
                conn.execute(insert, (0, "ok"))
                conn.execute(insert, (None, "malformed"))
                for invalid in [(0, "unreadable"), (None, "ok")]:
                    with self.assertRaises(sqlite3.IntegrityError):
                        conn.execute(insert, invalid)
                motion = ("INSERT INTO events(kind,channel,severity,opened_at_ms,pulse_count) "
                          "VALUES ('motion','pir','info',1235,?)")
                conn.execute(motion, (3,))
                with self.assertRaises(sqlite3.IntegrityError):
                    conn.execute(motion, (0,))
                conn.commit()
            self.check_open(tha, db, "SQLite database opened")
            with closing(sqlite3.connect(db)) as conn:
                rows = conn.execute("SELECT value, quality FROM measurements ORDER BY id")
                self.assertEqual(rows.fetchall(), [(0, "ok"), (None, "malformed")])
                self.assertEqual(conn.execute("SELECT pulse_count FROM events").fetchall(), [(3,)])
                conn.execute("PRAGMA user_version=5")
            self.check_open(tha, db, "unsupported schema version 5")
            with closing(sqlite3.connect(db)) as conn:
                self.assertEqual(conn.execute("PRAGMA user_version").fetchone(), (5,))
            self.check_open(tha, Path(folder) / "missing" / "test.db", "Cannot open database")
            self.check_open(tha, ":memory:", "WAL unavailable")

    def test_failed_migration_rolls_back_on_close(self):
        migration = Path(__file__).resolve().parents[2] / "db/migrations/001_initial.sql"
        with tempfile.TemporaryDirectory() as folder:
            db = Path(folder) / "rollback.db"
            with closing(sqlite3.connect(db)) as conn:
                # Force the second CREATE TABLE to fail after the first succeeds.
                conn.execute("CREATE TABLE events(dummy INTEGER)")
                with self.assertRaisesRegex(sqlite3.OperationalError, "already exists"):
                    conn.executescript(migration.read_text())
            with closing(sqlite3.connect(db)) as conn:
                self.assertEqual(conn.execute("PRAGMA user_version").fetchone(), (0,))
                self.assertEqual(conn.execute("SELECT name FROM sqlite_schema").fetchall(), [("events",)])

    def check_open(self, tha, path, expected, restored=None):
        with subprocess.Popen(
            [executable, "--database", path, tha],
            stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True,
        ) as proc:
            try:
                self.assertIn("THA (1 s)", proc.stdout.readline())
                if restored:
                    self.assertIn("Restored " + restored, proc.stdout.readline())
                self.assertIn(expected, proc.stdout.readline())
                self.assertIn("THA  23.15 C", proc.stdout.readline())
                proc.terminate()
                proc.communicate(timeout=3)
                self.assertEqual(proc.returncode, 0)
            finally:
                if proc.poll() is None:
                    proc.kill()


class CollectorTest(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.tha = Path(folder.name) / "tha"
        self.light = Path(folder.name) / "light"
        self.valid = "12 2750 2315 4130 5245 26381 102\n"
        self.tha.write_text(self.valid)
        self.started = time.time()
        self.proc = subprocess.Popen(
            [executable, "--timing", self.tha, self.light],
            stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True,
        )
        self.addCleanup(self.cleanup_process)
        self.assertIn("THA (1 s)", self.proc.stdout.readline())
        self.assertIn("Light (2 s)", self.proc.stdout.readline())

    def cleanup_process(self):
        if self.proc.poll() is None:
            self.proc.kill()
        self.proc.wait()
        self.proc.stdout.close()

    def expect(self, message):
        line = self.proc.stdout.readline()
        self.assertIn(message, line)
        self.assertRegex(line, r"^\d{4}-\d\d-\d\dT\d\d:\d\d:\d\d\.\d{3}Z  ")
        observed = datetime.fromisoformat(line[:23] + "+00:00").timestamp()
        self.assertGreaterEqual(observed, self.started - 0.001)
        self.assertLessEqual(observed, time.time())
        self.assertRegex(line, r"late_us=\d+\.\d+ read_us=\d+\.\d+")
        return line

    def stop(self, sig):
        self.proc.send_signal(sig)
        output, _ = self.proc.communicate(timeout=3)
        self.assertEqual(self.proc.returncode, 0)
        self.assertIn("Stopped.", output)
        return output

    def test_channel_recovery(self):
        self.expect("THA  23.15 C")
        self.expect("Light  Unreadable file")
        self.light.write_text("12\n34\n")
        self.expect("THA  23.15 C")
        self.expect("THA  23.15 C")
        self.expect("Light  Malformed record")

        self.tha.unlink()
        self.light.write_text("0\n")
        self.expect("THA  Unreadable file")
        self.tha.write_text("12 2750")
        self.expect("THA  Malformed record")
        self.expect("Light  0.00 lx")

        self.tha.write_text(self.valid)
        self.light.write_text("12345\n")
        self.expect("THA  23.15 C")
        self.expect("THA  23.15 C")
        self.expect("Light  123.45 lx")
        summary = self.stop(signal.SIGTERM)
        self.assertIn("THA | Samples: 5 | Errors: 2 | Missed deadlines: 0", summary)
        self.assertIn("Light | Samples: 2 | Errors: 2 | Missed deadlines: 0", summary)

    def test_pause_skips_elapsed_ticks(self):
        self.expect("THA  23.15 C")
        self.expect("Light  Unreadable file")
        self.proc.send_signal(signal.SIGSTOP)
        time.sleep(4.25)
        self.proc.send_signal(signal.SIGCONT)
        self.expect("THA  23.15 C")
        self.expect("Light  Unreadable file")
        summary = self.stop(signal.SIGINT)
        # One delayed read per channel on resume. No replay of the skipped ticks.
        self.assertIn("THA | Samples: 2 | Errors: 0 | Missed deadlines: 3", summary)
        self.assertIn("Light | Samples: 0 | Errors: 2 | Missed deadlines: 1", summary)


if __name__ == "__main__":
    executable = sys.argv.pop(1)
    unittest.main()
