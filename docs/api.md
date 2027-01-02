# HTTPS API

## Programmatic access

API clients use `Authorization: Bearer <token>`. The token in
`/etc/exomonitor/owner` grants full owner access, including settings and
the microphone. Keep it out of URLs, Git, shell history and logs. The
following Pi command pipes the header directly to curl.

```sh
sudo sed 's/^/Authorization: Bearer /' /etc/exomonitor/owner | curl -fsS --cacert /etc/exomonitor/server.crt -H @- https://127.0.0.1:8443/api/v1/sensors/latest
```

On another LAN device use the Pi's address in place of 127.0.0.1.
Obtain the public certificate via trusted SSH and use it with `--cacert`.
Use a private credential store for the token. Rotate it on the Pi with
`sudo openssl rand -hex -out /etc/exomonitor/owner 32` and restart
`exomonitor-api`. Only one owner identity is supported.

## Browser sessions

The dashboard sends the password as the UTF-8 `text/plain` body of
`POST /api/v1/session` over HTTPS. A successful login returns 204 and
a Secure, HttpOnly, SameSite=Strict cookie. GET checks that cookie
and DELETE revokes it. The integration token cannot create a session.
Login and cookie-authenticated writes require the exact HTTPS Origin
and `X-ExoMonitor: 1`. Keep the dashboard and API on the same origin.

The single API process holds at most 16 sessions. They expire after
eight hours or when the API restarts. Five consecutive failed attempts
within a minute temporarily limit dashboard login across all clients.
Token-based integrations keep working during this cooldown.

## Routes

Paths below are relative to `/api/v1`. Time filters accept ISO 8601
timestamps with an offset. Include the start and exclude the end.
For example, `history?channel=light&from=2026-12-29T06:00:00Z&to=2026-12-29T07:00:00Z&limit=60`
requests up to 60 one-minute buckets.

| Route | Behavior |
| --- | --- |
| GET sensors/latest | Four newest stored attempts with age and quality |
| GET sensors/live | Same fields plus `source`. Returns the collector’s latest attempts (`live`) or the latest saved readings (`stored`) if the collector cannot respond. Returns 503 if neither source is available. |
| GET history | Required channel, from and to. Up to 90 days and 1–2000 buckets (default 500). Empty buckets are omitted. Min, mean and max ignore failed attempts. |
| GET history.csv | Same time and channel filters. More than 10000 rows returns 422. Shorten the range to export all rows in parts. |
| GET alerts | Optional state (open or closed), severity and opening time filters. |
| GET motion | PIR rising-edge counts with optional time filters. Both event routes return newest IDs first. Pass next_before as before for another page, up to 200 entries. |
| GET motion/summary | Last detection in the past hour, active minutes, activity periods, longest gap in seconds and total pulses across all records. |
| GET health | API availability, storage readability, last device metrics and collector freshness (90 seconds). The optional MQTT publisher reports its connection state. |
| GET / PUT settings | Read or replace the full configuration. Send the current revision. The collector validates, persists and acknowledges the update. |
| POST device/beep or device/blink | One 100 ms beep or one 1 s LED pulse. Active alerts and recording take priority. |
| POST recording | Send `{"seconds":10}` or `{}` for the default. Accepts 1–60 seconds. Only an explicit request starts capture. |
| GET recording | Check recording, ready, empty or failed state and remaining clip lifetime. |
| GET recording.wav | Play or add `?download=true` to download. |
| DELETE recording | Discard a completed clip. |

The `mqtt` field in `GET health` is `disabled` without a [publisher](mqtt.md)
configuration, `stopped` when configured without a runtime file, or
`connecting`, `connected` or `disconnected` from the publisher. A malformed,
unreadable or expired heartbeat (45 seconds) gives `unknown`. The dashboard
hides the MQTT row for unconfigured installations. [Disabling the systemd
service](mqtt.md#pause-disable-or-resume) keeps the configuration, so the
API reports `stopped`.

Overview divides the past hour into 60 one-minute windows. Each window
with a detection counts once. A gap of at least five minutes separates
activity periods. Gaps include time at the start and end of the hour.
Missing data can also produce gaps. PIR activity cannot establish occupancy.

**History recording interval** controls how often readings are saved.
While visible, Overview requests live readings every two seconds.
Live readings become stale after six seconds when the clock is synchronized.
Check each channel’s quality and observation time even when the source is live.
With the service socket enabled, settings control `snapshot_s` (1–300),
`history_days` (1–90), `event_days` (1–365), `high_enabled`, `high_c` and
`clear_c` (−40 to 125 °C, clear below high), `hold_s` (1–86400) and
`audible`. Heat and audible alerts default to off. Reducing retention can
permanently remove older records during cleanup. The one-second THA
schedule stays fixed. Standalone CLI runs without the socket keep their
original defaults and optional `--high-temp` flag.

A stale revision or busy device returns 409, invalid input 422, rapid
output commands 429 and an unavailable collector 503. After a timeout,
read settings again before retrying. The collector starts a bounded
arecord child with the indicator lit. It keeps a single PCM clip in
anonymous memory and the API packages it as WAV. The clip is discarded
after five minutes, replacement, deletion or collector exit. Downloads
remain on the client. LED and buzzer tests succeeded on the board.
The API returns mono, 16-bit, 48 kHz WAV audio. See [dashboard recording](hardware.md#dashboard-recording)
for the two-channel microphone input and its conversion to mono.
