import { useState, type PointerEvent } from 'react'
import {
  Activity,
  ArrowUpRight,
  ChevronDown,
  ChevronRight,
  CircleCheck,
  Cpu,
  Droplets,
  SunMedium,
  Thermometer,
  TriangleAlert,
  Wind,
} from 'lucide-react'
import {
  buckets,
  channels,
  clock,
  date,
  eventName,
  hour,
  names,
  range,
  stamp,
  summary,
  units,
  useRead,
  value,
  type Channel,
  type Episode,
  type Events,
  type HistoryData,
  type Motion,
  type Point,
  type Snapshot,
} from './api'
import { Modal } from './Device'
import { feedback } from './sound'

export const symbols = {
  temperature: Thermometer,
  humidity: Droplets,
  voc_index: Wind,
  light: SunMedium,
}

function Spark({ points }: { points: (Point | null)[] }) {
  const stats = summary(points.filter((p) => p !== null))
  if (!stats) return null
  let d = '',
    move = true
  points.forEach((p, i) => {
    if (p?.mean == null) {
      move = true
      return
    }
    const y = stats.max === stats.min ? 15 : 29 - (28 * (p.mean - stats.min)) / (stats.max - stats.min)
    d += (move ? 'M' : 'L') + i + ' ' + y.toFixed(2)
    move = false
  })
  return (
    <svg
      className="spark"
      viewBox={`0 0 ${points.length} 30`}
      preserveAspectRatio="none"
      aria-hidden="true"
    >
      <path
        d={d}
        fill="none"
        stroke="currentColor"
        strokeWidth="1.6"
        vectorEffect="non-scaling-stroke"
      />
    </svg>
  )
}
const angle = (r: number, i: number) => ({
  x: 200 + r * Math.sin((i * Math.PI) / 144),
  y: 200 - r * Math.cos((i * Math.PI) / 144),
})
function Dial({
  snapshot,
  channel,
  start,
  points,
  at,
  pick,
  failed,
}: {
  snapshot: Snapshot
  channel: Channel
  start: number
  points: (Point | null)[]
  at: number | null
  pick: (i: number | null) => void
  failed: boolean
}) {
  const current = snapshot.channels.find((c) => c.id === channel)!
  const stats = summary(points.filter((p) => p !== null))
  const Icon = symbols[channel]
  const i = at === null ? 288 : Math.max(0, Math.min(287, Math.floor((at - start) / 300000)))
  const p = points[i]
  const n = at === null ? current.value : p?.mean
  const when =
    at === null ? current.observed_at : (p?.start ?? new Date(start + i * 300000).toISOString())
  const missing = at === null ? current.quality : p ? 'No valid data' : 'No data'
  function seek(index: number) {
    if (index === i) return
    pick(index === 288 ? null : start + index * 300000)
    feedback('dial')
  }
  function move(e: PointerEvent<HTMLDivElement>) {
    const box = e.currentTarget.getBoundingClientRect(),
      x = (e.clientX - box.left) / box.width - 0.5,
      y = (e.clientY - box.top) / box.height - 0.5
    if (Math.hypot(x, y) < 0.23) return
    const a = (Math.atan2(x, -y) * 144) / Math.PI
    seek(Math.round(a <= 0 ? a + 288 : a))
  }
  const label =
    (n == null ? missing : value(channel, n) + ' ' + units[channel]) +
    (when ? ' · ' + stamp(when) + ' UTC' : '')
  return (
    <div className="dialarea">
      <div
        role="slider"
        className="dial"
        tabIndex={0}
        aria-label={names[channel] + ' over 24 hours'}
        aria-valuemin={0}
        aria-valuemax={288}
        aria-valuenow={i}
        aria-valuetext={label}
        onPointerDown={(e) => {
          e.currentTarget.setPointerCapture(e.pointerId)
          move(e)
        }}
        onPointerMove={(e) => {
          if (e.currentTarget.hasPointerCapture(e.pointerId)) move(e)
        }}
        onKeyDown={(e) => {
          const k: Record<string, number> = {
            Home: 0,
            End: 288,
            ArrowLeft: i - 1,
            ArrowRight: i + 1,
            ArrowUp: i + 1,
            ArrowDown: i - 1,
            PageUp: i + 12,
            PageDown: i - 12,
          }
          if (e.key in k) {
            e.preventDefault()
            seek(Math.max(0, Math.min(288, k[e.key])))
          }
        }}
      >
        <svg viewBox="-16 -16 432 432" aria-hidden="true">
          <circle cx="200" cy="200" r="104" className="inner" />
          {Array.from({ length: 288 }, (_, j) => {
            const mean = points[j]?.mean
            const r =
              mean == null || !stats
                ? 0
                : stats.max === stats.min
                  ? 0.5
                  : (mean - stats.min) / (stats.max - stats.min)
            const a = angle(112, j),
              b = angle(122 + 44 * r, j),
              t = angle(198, j)
            return (
              <g key={j}>
                {mean != null && (
                  <line
                    x1={a.x}
                    y1={a.y}
                    x2={b.x}
                    y2={b.y}
                    stroke="var(--accent)"
                    strokeWidth="2.2"
                    opacity={0.36 + 0.63 * r}
                    strokeLinecap="round"
                  />
                )}
                {j % 12 === 0 && (
                  <path d="M200 23V28" stroke="var(--soft)" transform={`rotate(${j * 1.25} 200 200)`} />
                )}
                {j % 36 === 0 && (
                  <text x={t.x} y={t.y} textAnchor="middle" dy=".35em" fill="var(--soft)" fontSize="12">
                    {j ? clock(start + j * 300000).slice(0, 5) : failed ? 'Last' : 'Now'}
                  </text>
                )}
              </g>
            )
          })}
          <g transform={`rotate(${i * 1.25} 200 200)`}>
            <path d="M200 30V103" stroke="var(--pin)" strokeWidth="2" />
            <circle cx="200" cy="30" r="4.6" fill="var(--pin)" />
          </g>
        </svg>
        <div className="hub">
          <Icon size={22} />
          <span>{names[channel]}</span>
          <strong className={n == null ? 'error' : String(value(channel, n)).length > 4 ? 'long' : ''}>
            {n == null ? (
              missing
            ) : (
              <>
                {value(channel, n)}
                <small>{units[channel]}</small>
              </>
            )}
          </strong>
          <span>{when && clock(when).slice(0, 5) + ' UTC'}</span>
          {at !== null && <span>5 min mean</span>}
        </div>
      </div>
      <div className="dialfoot">
        <span>
          Low <b>{stats ? value(channel, stats.min) + ' ' + units[channel] : '—'}</b>
        </span>
        {at === null ? (
          '24 hours'
        ) : (
          <button className="link" onClick={() => pick(null)}>
            Latest
          </button>
        )}
        <span>
          High <b>{stats ? value(channel, stats.max) + ' ' + units[channel] : '—'}</b>
        </span>
      </div>
    </div>
  )
}
type MotionSummary = {
  end: string
  last: string | null
  active_minutes: number
  periods: number
  longest_gap_s: number
  pulses: number
}
function motionLabel(summary: MotionSummary) {
  if (!summary.last) return 'No motion in the last hour'
  const seconds = Math.floor((Date.parse(summary.end) - Date.parse(summary.last)) / 1000)
  return seconds < 15
    ? 'Motion just detected'
    : 'Last motion · ' + (seconds < 60 ? seconds + 's' : Math.floor(seconds / 60) + 'm') + ' ago'
}
function MotionLog({ summary, close }: { summary: MotionSummary; close: () => void }) {
  const end = Date.parse(summary.end)
  const gap = summary.longest_gap_s
  const [pages, setPages] = useState<number[]>([])
  const before = pages.at(-1)
  const { data, error } = useRead<Events<Motion>>(
    'motion?' + range(end - hour, end) + '&limit=10' + (before ? '&before=' + before : ''),
  )
  return (
    <Modal title="Motion · Last hour" close={close}>
      <p>
        {clock(end - hour)} – {clock(end)} UTC
      </p>
      <div className="pair">
        Active minutes<b>{summary.active_minutes} of 60</b>
      </div>
      <div className="pair">
        Activity periods<b>{summary.periods}</b>
      </div>
      <div className="pair">
        Longest gap
        <b>
          {Math.floor(gap / 60)} min {gap % 60} s
        </b>
      </div>
      <p>Five minutes without a detection starts a new period.</p>
      <details>
        <summary>Sensor log · {summary.pulses} pulses</summary>
        {error && <p role="alert">{error}</p>}
        {data?.items.map((m) => (
          <div className="pair" key={m.id}>
            {clock(m.opened_at)} UTC{' '}
            <b>
              {m.pulse_count} {m.pulse_count === 1 ? 'pulse' : 'pulses'}
            </b>
          </div>
        ))}
        {!data && !error && <p>Loading…</p>}
        {data && !data.items.length && <p>No pulses recorded.</p>}
        <div className="row">
          <button className="link" disabled={!before} onClick={() => setPages(pages.slice(0, -1))}>
            Newer
          </button>
          <button
            className="link"
            disabled={!data?.next_before}
            onClick={() => setPages([...pages, data!.next_before!])}
          >
            Older
          </button>
        </div>
      </details>
    </Modal>
  )
}
export function Overview({
  snapshot,
  failed,
  channel,
  select,
  alerts,
  alertsError,
  onAlerts,
  health,
  history,
}: {
  snapshot?: Snapshot
  failed: boolean
  channel: Channel
  select: (c: Channel) => void
  alerts?: Episode[]
  alertsError?: string
  onAlerts: () => void
  health: () => void
  history: (at: number | null) => void
}) {
  const [at, pick] = useState<number | null>(null)
  const [log, show] = useState<MotionSummary>()
  const now = snapshot ? Date.parse(snapshot.server_time) : 0
  // All plots use identical bucket boundaries, even when fetched separately.
  const end = Math.floor(now / 60000) * 60000,
    start = end - 24 * hour
  const query = (c: Channel) =>
    snapshot ? 'history?channel=' + c + '&limit=288&' + range(start, end) : null
  const temperature = useRead<HistoryData>(query('temperature'))
  const humidity = useRead<HistoryData>(query('humidity'))
  const voc_index = useRead<HistoryData>(query('voc_index'))
  const light = useRead<HistoryData>(query('light'))
  const recent = useRead<MotionSummary>('motion/summary', 10)
  const charts = { temperature, humidity, voc_index, light }
  const chart = charts[channel]
  const motion = recent.data
  if (!snapshot) return <p>{failed ? 'Waiting for a snapshot.' : 'Loading readings…'}</p>
  const stored = snapshot.source === 'stored'
  return (
    <>
      <header>
        <div>
          <h1>Overview</h1>
          <p>{stamp(now)} UTC</p>
        </div>
        <button onClick={health} className="status">
          <i className={'dot' + (failed || stored ? ' off' : '')} />
          {failed ? 'Offline' : stored ? 'Saved' : 'Live'}
          <ChevronDown size={15} />
        </button>
      </header>
      {alerts?.map((e) => (
        <div key={e.id} className="warning">
          <TriangleAlert size={20} />
          <span>
            <b>{eventName(e)}</b> · {stamp(e.opened_at)} UTC
          </span>
          <button className="link" onClick={onAlerts}>
            View
          </button>
        </div>
      ))}
      <div className="alm">
        <section className="dialside" key={channel}>
          <Dial
            snapshot={snapshot}
            failed={failed || stored}
            channel={channel}
            start={start}
            points={chart.data ? buckets(chart.data, start, end) : []}
            at={at}
            pick={pick}
          />
          {chart.error && <p role="alert">History unavailable.</p>}
        </section>
        <section className="readings">
          <div className="row">
            <h2>{failed ? 'Last readings' : stored ? 'Saved readings' : 'Current readings'}</h2>
            <span>UTC</span>
          </div>
          {snapshot.channels.map((c) => {
            const Icon = symbols[c.id],
              series = charts[c.id].data
            return (
              <button
                key={c.id}
                className={'reading' + (c.id === channel ? ' sel' : '')}
                aria-pressed={c.id === channel}
                onClick={() => select(c.id)}
              >
                <span className="which">
                  <Icon size={21} />
                  <span>
                    {names[c.id]}
                    <small>
                      {c.observed_at
                        ? Date.parse(c.observed_at) < now - 24 * hour
                          ? stamp(c.observed_at)
                          : clock(c.observed_at)
                        : 'No observation'}
                    </small>
                  </span>
                </span>
                {series ? <Spark points={buckets(series, start, end)} /> : <span className="spark" />}
                <strong className={c.value == null ? 'error' : ''}>
                  {c.value == null ? (
                    c.quality
                  ) : (
                    <>
                      {value(c.id, c.value)}
                      <small>{units[c.id]}</small>
                    </>
                  )}
                  {c.observed_at && c.freshness !== 'fresh' && (
                    <em>{c.freshness === 'stale' ? 'Stale' : 'Age unknown'}</em>
                  )}
                </strong>
              </button>
            )
          })}
          <div className="under">
            <button className="link" onClick={() => history(at)}>
              View history <ArrowUpRight size={17} />
            </button>
          </div>
        </section>
      </div>
      <div className="facts">
        <button disabled={!motion} onClick={() => show(motion)}>
          <Activity />
          {recent.error ? 'Motion unavailable' : motion ? motionLabel(motion) : 'Loading motion…'}
          <ChevronRight />
        </button>
        <button onClick={onAlerts}>
          {alertsError || alerts?.length ? <TriangleAlert /> : <CircleCheck />}
          {alertsError
            ? 'Alerts unavailable'
            : !alerts
              ? 'Checking alerts…'
              : alerts.length
                ? `${alerts.length} open`
                : 'No open alerts'}
          <ChevronRight />
        </button>
        <button onClick={health}>
          <Cpu />
          Device health
          <ChevronRight />
        </button>
      </div>
      {log && <MotionLog summary={log} close={() => show(undefined)} />}
    </>
  )
}
