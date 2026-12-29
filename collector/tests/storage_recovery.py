"""Opt-in Linux check of writer contention and process restart on a private database."""

import argparse
from contextlib import closing, contextmanager
from datetime import datetime
from pathlib import Path
import sqlite3
import subprocess
import tempfile


@contextmanager
def collect(command):
    with subprocess.Popen(command, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                          text=True) as proc:
        try:
            yield proc
        finally:
            if proc.poll() is None:
                proc.kill()


def rows(db):
    with closing(sqlite3.connect(db)) as conn:
        assert conn.execute("PRAGMA integrity_check").fetchone() == ("ok",)
        return conn.execute("SELECT * FROM measurements ORDER BY id").fetchall()


def snapshot(proc, expected, *, first):
    latest = {}
    counts = {"THA": 0, "Light": 0}
    delays = []
    locked = False
    for line in proc.stdout:
        if " late_us=" in line:
            timestamp, channel = line.split()[:2]
            counts[channel] += 1
            read = datetime.fromisoformat(timestamp[:-1] + "+00:00")
            latest[channel] = round(read.timestamp() * 1000)
            delays.append(float(line.split("late_us=")[1].split()[0]))
        if line.startswith("Snapshot not saved:"):
            print(line.strip())
            locked = "database is locked" in line
        if " write_us=" in line:
            print(line.strip(), f"reads={len(delays)} max_late_us={max(delays):.2f}", flush=True)
            assert line.startswith(expected) and locked == (expected == "Snapshot failed")
            # Both channels sample at startup, then every 1 s and 2 s.
            assert counts == {"THA": 10 + int(first), "Light": 5 + int(first)}, counts
            return latest
    raise RuntimeError("Collector exited before the expected snapshot")


def check_snapshot(records, times):
    assert len(records) == 4
    assert {row[1]: row[2] for row in records} == {
        "temperature": times["THA"], "humidity": times["THA"],
        "voc_index": times["THA"], "light": times["Light"],
    }


def run(command, db):
    with collect(command) as proc:
        for line in proc.stdout:
            if "SQLite database opened" in line:
                break
            if "Continuing without storage" in line:
                raise RuntimeError(line)
        with closing(sqlite3.connect(db)) as writer:
            writer.execute("BEGIN IMMEDIATE")
            snapshot(proc, "Snapshot failed", first=True)
            assert not rows(db)
            writer.rollback()
        saved = snapshot(proc, "Snapshot saved", first=False)
        proc.kill()  # Stop only our test child, without running SQLite cleanup.
        proc.wait()

    before = rows(db)
    check_snapshot(before, saved)
    with collect(command) as proc:
        restarted = snapshot(proc, "Snapshot saved", first=True)
        proc.terminate()
        output, _ = proc.communicate(timeout=4)
        assert proc.returncode == 0 and output.count("Missed deadlines: 0") == 2
    after = rows(db)
    assert after[:4] == before
    check_snapshot(after[4:], restarted)
    print("Restart preserved four rows and added four. Integrity check passed.")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("collector", type=Path)
    parser.add_argument("--hardware", action="store_true", help="use live Pi sensors")
    args = parser.parse_args()
    # Use the current filesystem so that the Pi test exercises its microSD card.
    with tempfile.TemporaryDirectory(dir=".") as folder:
        path = Path(folder) / "test.db"
        cmd = [args.collector.resolve(), "--timing", "--database", path]
        if not args.hardware:
            fixtures = Path(__file__).resolve().parents[2] / "tests/fixtures"
            cmd.extend([fixtures / "synthetic-tha.txt", fixtures / "synthetic-light.txt"])
        run(cmd, path)
