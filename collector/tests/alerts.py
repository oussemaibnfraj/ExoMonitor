"""Exercise alert transitions across real collector restarts with synthetic THA records."""
import sqlite3
import subprocess
import sys
import tempfile
from contextlib import closing
from pathlib import Path


def run(temperature, until, enable_heat=True):
    record = f"12 2750 {temperature} 4130 5245 26381 102" if temperature else "bad"
    tha.write_text(record + "\n")
    options = ["--high-temp", "35", "32", "1"] if enable_heat else []
    command = [sys.argv[1], "--database", db, *options, tha]
    with subprocess.Popen(command, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                          text=True) as proc:
        try:
            for line in proc.stdout:
                if not enable_heat:
                    assert "high_temperature" not in line
                if until in line:
                    # Wait for the next read so the transition has been written.
                    for following in proc.stdout:
                        if "Z  THA  " in following:
                            proc.terminate()
                            proc.communicate(timeout=3)
                            assert proc.returncode == 0
                            return
                if "Cannot " in line:
                    raise RuntimeError(line)
            raise RuntimeError(f"Stopped before {until}")
        finally:
            if proc.poll() is None:
                proc.kill()


def events():
    with closing(sqlite3.connect(db)) as conn:
        assert conn.execute("PRAGMA user_version").fetchone() == (4,)
        return conn.execute("SELECT id,kind,channel,opened_at_ms,closed_at_ms,trigger_value,unit "
                            "FROM events ORDER BY id").fetchall()


with tempfile.TemporaryDirectory() as folder:
    tha = Path(folder) / "tha"
    db = Path(folder) / "test.db"
    migration = Path(__file__).resolve().parents[2] / "db/migrations/001_initial.sql"
    with closing(sqlite3.connect(db)) as conn:
        conn.executescript(migration.read_text())
        conn.execute("INSERT INTO events(kind,channel,severity,opened_at_ms,pulse_count) "
                     "VALUES ('motion','pir','info',123,3)")
        conn.commit()

    run(3600, "Alert opened: high_temperature")
    run(None, "Alert opened: sensor_fault", enable_heat=False)
    motion, heat, fault = events()
    assert motion[:5] == (1, "motion", "pir", 123, None)
    assert heat[1:3] == ("high_temperature", "temperature")
    assert heat[4:] == (None, 36, "°C")
    assert fault[1:3] == ("sensor_fault", "tha")
    assert fault[4:] == (None, 3, "failures")

    run(3100, "Alert cleared: sensor_fault", enable_heat=False)
    assert events()[1] == heat
    run(3100, "Alert cleared: high_temperature")
    original, recovered_heat, recovered_fault = events()
    assert original == motion
    for opened, closed in [(heat, recovered_heat), (fault, recovered_fault)]:
        assert opened[:4] == closed[:4] and closed[4] > opened[3]
