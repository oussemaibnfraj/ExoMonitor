# Exo Sense Pi hardware

Install the [Sfera Labs kernel module](https://github.com/sfera-labs/exo-sense-pi-kernel-module)
and follow its calibration steps. ExoMonitor uses the onboard sensors.
For recorded measurements and limitations, see the [hardware report](phase-1.md).

## Manual collector run

Build the [collector](installation.md) first. Do not run a second hardware
collector alongside the installed service. On an uninstalled Pi, run
`./build/cmake/exo-collector` without fixture paths. Cover the light sensor
or walk past the board. Press Ctrl+C to see the counters.

Add `--timing` to see how late each read started and how long it took,
plus the duration of each snapshot attempt, all in microseconds.
The UTC timestamps show when the program read the
data. The driver caches temperature, humidity and VOC readings.

## Outputs and microphone

The dashboard offers a brief LED blink and buzzer beep. Dashboard recording
requires an explicit action and lights the indicator during capture.
Only record where you have permission.

### Microphone setup and manual check

Follow the [Sfera Labs microphone instructions](https://github.com/sfera-labs/exo-sense-pi-kernel-module#microphone)
through the **software volume control** steps. The `asoundrc` file comes
from the kernel module repository. If you already have a `~/.asoundrc`,
preserve your settings and merge the microphone definitions.

1. Run `arecord -l` to check for the `exosensepimic` capture card.
2. After configuring `~/.asoundrc`, run `arecord -L` as the same login user.
   Look for both `dmic_hw` and `dmic_sv`. Neither listing records audio.
3. For an authorized test, choose a private directory outside the checkout
   with no existing `rec-vol.wav`. The following command produced clean audio
   on the project Pi. Press **Ctrl+C** to stop. This standalone command
   bypasses the dashboard indicator and leaves a WAV file on disk.

   ```sh
   arecord -D dmic_sv -c2 -r 44100 -f S32_LE -t wav -V mono -v rec-vol.wav
   ```

4. To adjust the capture level, open `alsamixer` after the first capture.
   Use **F6** to select `exosensepi-mic`, then **F4** for Capture. Adjust
   with the arrow keys and press **Esc**. Keep the test file private and
   delete it when finished.

The [arecord options](https://manpages.debian.org/trixie/alsa-utils/arecord.1.en.html)
request two channels at 44.1 kHz with 32-bit samples. `-V mono` selects
the level meter display. The file still contains two channels.

### Dashboard recording

The [collector](../collector/src/control.cpp) runs as `exomonitor`. Its
[ALSA configuration](../deploy/microphone.conf) selects the card by name
(`exosensepimic`) so the numeric card index can change. It uses the same
`dmic_sv` software volume control as the manual test. The service loads
`/etc/exomonitor/microphone.conf` independently of your `~/.asoundrc`.

The card number and audio channels are separate. The `exomonitor_mic`
device takes both channels at 44.1 kHz, 32-bit, through `dmic_sv`. ALSA
averages the channels and converts the result to mono, 48 kHz, 16-bit
for playback and download. This keeps the mic audible on both speakers
whether the signal arrives on the first or second channel. If only one
channel carries a signal, its amplitude halves in the mix.

A listening check on the project Pi confirmed clear audio from a dashboard
recording with this configuration.
