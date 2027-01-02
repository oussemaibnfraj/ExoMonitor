import { useEffect, useState, useRef, type ReactNode } from 'react'
import { X, AudioLines, Download, Lightbulb, Mic, Trash2, Volume2 } from 'lucide-react'
import { ApiError, json, request, useRead, stamp } from './api'

export function Modal({
  title,
  close,
  children,
}: {
  title: string
  close: () => void
  children: ReactNode
}) {
  const ref = useRef<HTMLDialogElement>(null)
  useEffect(() => {
    const el = ref.current!
    el.showModal()
    return () => el.close()
  }, [])
  return (
    <dialog ref={ref} aria-label={title} onCancel={close}>
      <div className="row">
        <h2>{title}</h2>
        <button type="button" className="square" aria-label="Close" onClick={close}>
          <X />
        </button>
      </div>
      {children}
    </dialog>
  )
}
type Report = {
  api: string
  storage: string
  collector: string
  mqtt: string
  metrics: null | {
    observed_at: string
    cpu_pct: number | null
    cpu_temp_c: number | null
    available_ram_bytes: number | null
    free_disk_bytes: number | null
    uptime_s: number | null
    missed_deadlines: number
    sensor_errors: number
    storage_errors: number
  }
}
function metric(n: number | null, unit: string, divisor = 1) {
  return n === null ? '—' : (n / divisor).toFixed(1) + ' ' + unit
}
export function Health() {
  const { data, error } = useRead<Report>('health', 30)
  const m = data?.metrics
  const rows = data
    ? [
        ['API', data.api],
        ['Storage', data.storage],
        ['Collector', data.collector],
      ]
    : []
  if (data?.mqtt && data.mqtt !== 'disabled') rows.push(['MQTT publisher', data.mqtt])
  if (m)
    rows.push(
      ['Observed', stamp(m.observed_at) + ' UTC'],
      ['CPU load', metric(m.cpu_pct, '%')],
      ['CPU temperature', metric(m.cpu_temp_c, '°C')],
      ['Available RAM', metric(m.available_ram_bytes, 'MiB', 2 ** 20)],
      ['Free disk', metric(m.free_disk_bytes, 'GiB', 2 ** 30)],
      ['Uptime', metric(m.uptime_s, 'h', 3600)],
      ['Missed deadlines', String(m.missed_deadlines)],
      ['Sensor errors', String(m.sensor_errors)],
      ['Storage errors', String(m.storage_errors)],
    )
  return (
    <>
      {error && <p role="alert">{error}</p>}
      {!data && !error && <p>Loading…</p>}
      {rows.map(([name, v]) => (
        <div key={name} className="pair">
          {name}
          <b>{v}</b>
        </div>
      ))}
    </>
  )
}

type Clip = {
  status: 'recording' | 'failed' | 'ready' | 'empty'
  duration_s: number | null
  expires_in_s: number | null
}
export function Controls({
  show,
  close,
  active,
  onCapture,
}: {
  show: boolean
  close: () => void
  active: boolean
  onCapture: (v: boolean) => void
}) {
  const [seconds, duration] = useState('5')
  const [clip, setClip] = useState<Clip>()
  const [deadline, setDeadline] = useState<number>()
  const [cooldown, lock] = useState(0)
  const [now, tick] = useState(Date.now)
  const [busy, wait] = useState(false)
  const [message, say] = useState('')
  const [confirm, ask] = useState(false)
  const [refresh, reload] = useState(0)
  const recording = clip?.status === 'recording'
  const ready = clip?.status === 'ready'
  const status = useRead<Clip>(show || recording ? 'recording' : null, recording ? 1 : 3, refresh)
  useEffect(() => {
    if (!show) {
      ask(false)
      say('')
      if (!recording && !busy) setClip(undefined)
    }
  }, [show, recording, busy])
  useEffect(() => {
    const c = status.data
    if (!c || busy || (!show && !recording)) return
    setClip(c)
    onCapture(c.status === 'recording')
    if (c.status === 'ready' && c.expires_in_s != null) setDeadline(Date.now() + c.expires_in_s * 1000)
    else if (c.status !== 'recording') {
      setDeadline(undefined)
      ask(false)
    }
  }, [status.data])
  useEffect(() => {
    if (!show) return
    tick(Date.now())
    const id = setInterval(() => tick(Date.now()), 500)
    return () => clearInterval(id)
  }, [show])
  async function send(action: 'beep' | 'blink' | 'record' | 'delete') {
    if (busy) return
    wait(true)
    say('')
    ask(false)
    const erase = action === 'delete',
      start = action === 'record'
    try {
      await request(erase || start ? 'recording' : 'device/' + action, {
        method: erase ? 'DELETE' : 'POST',
        body: start ? JSON.stringify({ seconds: +seconds }) : undefined,
      })
      if (!erase) lock(Date.now() + 2000)
      if (start) {
        setClip({ status: 'recording', duration_s: +seconds, expires_in_s: null })
        onCapture(true)
        setDeadline(Date.now() + Number(seconds) * 1000)
      } else if (erase) {
        setClip(undefined)
        say('Clip deleted.')
      } else say(action === 'blink' ? 'LED command sent.' : 'Beep command sent.')
    } catch (e) {
      say(
        e instanceof ApiError && e.status === 0
          ? 'Command unconfirmed. Check the device before retrying.'
          : (e as Error).message,
      )
      if (e instanceof ApiError && e.status === 429) lock(Date.now() + 2000)
    } finally {
      wait(false)
      reload((n) => n + 1)
    }
  }
  if (!show) return null
  const blocked = !!status.error || !clip || recording || busy || now < cooldown
  const left = deadline ? Math.max(0, Math.ceil((deadline - now) / 1000)) : null
  return (
    <Modal title="Device controls" close={close}>
      <section className="controls">
        <h3>
          <AudioLines />
          Audio recording
        </h3>
        {status.error ? (
          <p role="alert">{status.error}</p>
        ) : !clip ? (
          <p>Checking device…</p>
        ) : recording ? (
          <>
            <b>
              {left === null ? 'Recording…' : left ? `Recording · about ${left} s left` : 'Finishing…'}
            </b>
            <p>Closing this panel won’t stop recording.</p>
          </>
        ) : ready ? (
          <>
            <div className="row">
              <b>Clip ready</b>
              <span>Expires in {left} s</span>
            </div>
            <audio
              controls
              preload="none"
              src="/api/v1/recording.wav"
              onError={() => say('Playback unavailable. Check clip status.')}
            />
            {confirm ? (
              <>
                <p>Delete this clip for all signed-in clients?</p>
                <div className="row">
                  <button className="outline" onClick={() => ask(false)}>
                    Cancel
                  </button>
                  <button className="solid danger" onClick={() => send('delete')}>
                    Delete clip
                  </button>
                </div>
              </>
            ) : (
              <div className="row">
                <a href="/api/v1/recording.wav?download=true" download="recording.wav" className="link">
                  <Download />
                  Download WAV
                </a>
                <button disabled={busy} className="link danger" onClick={() => ask(true)}>
                  <Trash2 />
                  Delete
                </button>
              </div>
            )}
          </>
        ) : (
          <>
            {clip.status === 'failed' && <p role="alert">Recording failed.</p>}
            <label className="row">
              Duration (s)
              <input
                type="number"
                min="1"
                max="60"
                required
                value={seconds}
                onChange={(e) => duration(e.target.value)}
              />
            </label>
            <input
              type="range"
              aria-label="Duration in seconds"
              min="1"
              max="60"
              value={seconds}
              onChange={(e) => duration(e.target.value)}
            />
            <p>
              Recording can’t be stopped early. All signed-in clients can access the clip for five
              minutes.
            </p>
            <button
              className="solid start"
              disabled={blocked || !Number.isInteger(+seconds) || +seconds < 1 || +seconds > 60}
              onClick={() => send('record')}
            >
              <Mic />
              Start recording
            </button>
          </>
        )}
      </section>
      <section className="controls">
        <h3>Output tests</h3>
        <div className="row">
          <button className="outline" disabled={blocked || active} onClick={() => send('blink')}>
            <Lightbulb />
            Blink LED
          </button>
          <button className="outline" disabled={blocked || active} onClick={() => send('beep')}>
            <Volume2 />
            Beep
          </button>
        </div>
        <p role="status">
          {message ||
            (active ? 'Unavailable during an active alert.' : now < cooldown ? 'Please wait…' : '')}
        </p>
      </section>
    </Modal>
  )
}
