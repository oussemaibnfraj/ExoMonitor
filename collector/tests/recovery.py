"""Exercise the real collector with replaceable files, without touching hardware."""

import signal
import subprocess
import sys
import tempfile
import time
import unittest
from pathlib import Path


class DatabaseTest(unittest.TestCase):
    def test_open_and_reopen(self):
        with tempfile.TemporaryDirectory() as folder:
            tha = Path(folder) / "tha"
            tha.write_text("12 2750 2315 4130 5245 26381 102\n")
            db = Path(folder) / "test.db"
            self.check_open(tha, db, "SQLite database opened")
            self.assertTrue(db.is_file())
            self.check_open(tha, db, "SQLite database opened")
            self.check_open(tha, Path(folder) / "missing" / "test.db", "Cannot open database")

    def check_open(self, tha, path, expected):
        with subprocess.Popen(
            [executable, "--database", path, tha],
            stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True,
        ) as proc:
            try:
                self.assertIn("THA (1 s)", proc.stdout.readline())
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
