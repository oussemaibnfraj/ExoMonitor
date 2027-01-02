"""Exercise the dashboard mix with synthetic PCM only. No sound card or mixer."""
import os
from pathlib import Path
import struct
import subprocess
import tempfile


config = Path(__file__).resolve().parents[2] / "deploy/microphone.conf"
# Load only the conversion stage. Replace dmic_sv with a file over ALSA null.
mix = config.read_text().split("pcm.exomonitor_mic", 1)[1]
fixture = """
pcm.dmic_sv {
    type file
    slave.pcm { type null }
    file "/dev/null"
    infile "input.raw"
    format "raw"
}
pcm.exomonitor_mic""" + mix

with tempfile.TemporaryDirectory() as folder:
    path = Path(folder) / "alsa.conf"
    path.write_text(fixture)
    for left, right in [(1, 0), (0, 1), (1, 1), (0, 0)]:
        # Two half-second plateaus reveal changes in gain, polarity or sample rate.
        samples = b"".join(struct.pack("<ii", left * level, right * level) * 22050
                           for level in (1 << 30, -(1 << 30)))
        (path.parent / "input.raw").write_bytes(samples)
        raw = subprocess.check_output(
            ["arecord", "-q", "-D", "exomonitor_mic", "-f", "S16_LE", "-c", "1",
             "-r", "48000", "-t", "raw", "-d", "1"],
            env=dict(os.environ, ALSA_CONFIG_PATH=str(path)), cwd=folder, timeout=5)
        assert len(raw) == 48000 * 2, len(raw)
        expected = (left + right) * 8192
        for frame, target in [(23000, expected), (25000, -expected)]:
            sample = struct.unpack_from("<h", raw, frame * 2)[0]
            assert abs(sample - target) <= 2, (left, right, frame, sample, target)
        print(f"PASS left={left} right={right}, 48000 mono frames")
