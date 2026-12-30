import { useEffect, useState, type FormEvent } from 'react'
import { feedback } from './sound'
import {
  ArrowUpRight,
  ChevronLeft,
  ChevronRight,
  Sun,
  Thermometer,
  TriangleAlert,
  Wind,
} from 'lucide-react'
import {
  ApiError,
  clock,
  date,
  eventName,
  hour,
  json,
  stamp,
  useRead,
  type Channel,
  type Episode,
  type Events,
  type Settings,
} from './api'
import { Modal } from './Device'

function Switch({ label, on, set }: { label: string; on: boolean; set: (v: boolean) => void }) {
  return (
    <button
      className="preference"
      type="button"
      aria-checked={on}
      role="switch"
      onClick={() => set(!on)}
    >
      {label}
      <span className="toggle" />
    </button>
  )
}
const labels = {
  snapshot_s: 'History recording interval',
  history_days: 'Data retention',
  high_c: 'Trigger above',
  clear_c: 'Clear below',
  hold_s: 'Hold for',
}
type Field = keyof typeof labels
function DeviceForm({
  config,
  applied,
  reload,
}: {
  config: Settings
  applied: (s: Settings) => void
  reload: () => void
}) {
  const [draft, change] = useState(config)
  const [message, setMessage] = useState('')
  const [conflict, setConflict] = useState(false)
  const [busy, setBusy] = useState(false)
  const [confirm, ask] = useState(false)
  const changed = config.revision !== draft.revision
  const dirty = Object.keys(config).some(
    (k) => config[k as keyof Settings] !== draft[k as keyof Settings],
  )
  const previousDays = Math.max(config.history_days, config.event_days)
  const shortening = draft.history_days === draft.event_days && draft.history_days < previousDays
  const invalid = draft.clear_c >= draft.high_c
  function update(part: Partial<Settings>) {
    setMessage('')
    change({ ...draft, ...part })
  }
  function number(id: Field, unit: string, min: number, max: number) {
    return (
      <label>
        {labels[id]}
        <span className="numeric">
          <input
            type="number"
            value={Number.isNaN(draft[id]) ? '' : draft[id]}
            required
            min={min}
            max={max}
            step={unit === '°C' ? 'any' : 1}
            inputMode={unit === '°C' ? 'decimal' : 'numeric'}
            onChange={(e) => {
              const n = e.currentTarget.valueAsNumber
              update(id === 'history_days' ? { history_days: n, event_days: n } : { [id]: n })
            }}
          />
          <em>{unit}</em>
        </span>
      </label>
    )
  }
  async function save() {
    ask(false)
    setBusy(true)
    try {
      const saved = await json<Settings>('settings', { method: 'PUT', body: JSON.stringify(draft) })
      applied(saved)
      change(saved)
      setMessage('Saved')
    } catch (e) {
      if (e instanceof ApiError && [0, 409, 503].includes(e.status)) {
        setConflict(true)
        setMessage(e.status === 409 ? 'Settings changed elsewhere.' : 'Save unconfirmed.')
      } else setMessage((e as Error).message)
    } finally {
      setBusy(false)
    }
  }
  function submit(e: FormEvent) {
    e.preventDefault()
    if (invalid || !dirty || busy || conflict || changed) return
    if (shortening) ask(true)
    else save()
  }
  return (
    <form className="deviceSettings" onSubmit={submit}>
      <div className="row">
        <h2>Device</h2>
        <span>Revision {config.revision}</span>
      </div>
      <fieldset disabled={busy || conflict || changed}>
        {number('snapshot_s', 's', 1, 300)}
        {number('history_days', 'days', 1, 90)}
        {draft.history_days !== draft.event_days && Number.isFinite(draft.history_days) && (
          <p>
            Older settings keep events for {draft.event_days} days.{' '}
            <button
              type="button"
              className="link"
              onClick={() => update({ event_days: draft.history_days })}
            >
              Use {draft.history_days} days for all
            </button>
          </p>
        )}
        <Switch
          label="High temperature"
          on={draft.high_enabled}
          set={(on) =>
            update(
              on
                ? { high_enabled: true }
                : {
                    high_enabled: false,
                    high_c: config.high_c,
                    clear_c: config.clear_c,
                    hold_s: config.hold_s,
                  },
            )
          }
        />
        {draft.high_enabled && (
          <div className="fields heat">
            {number('high_c', '°C', -40, 125)}
            {number('clear_c', '°C', -40, 125)}
            {number('hold_s', 's', 1, 86400)}
          </div>
        )}
        {invalid && <p role="alert">Clear temperature must be below the trigger.</p>}
        <Switch label="Audible alerts" on={draft.audible} set={(audible) => update({ audible })} />
      </fieldset>
      <div className="saveRow">
        <span role="status">
          {changed ? 'Settings changed elsewhere.' : message || (dirty ? 'Unsaved changes' : '')}
        </span>
        {conflict || changed ? (
          <button type="button" onClick={reload} className="outline">
            Reload settings
          </button>
        ) : (
          <>
            <button
              className="link"
              type="button"
              disabled={!dirty || busy}
              onClick={() => update(config)}
            >
              Discard
            </button>
            <button className="solid" disabled={!dirty || invalid || busy}>
              {busy ? 'Saving…' : 'Save changes'}
            </button>
          </>
        )}
      </div>
      {confirm && !changed && (
        <Modal title="Shorten retention?" close={() => ask(false)}>
          <p>Cleanup can permanently delete older records. Open alerts are kept.</p>
          <div className="pair">
            Data retention<b>{draft.history_days} days</b>
          </div>
          <div className="row">
            <button type="button" className="outline" onClick={() => ask(false)}>
              Cancel
            </button>
            <button type="button" className="solid danger" onClick={save}>
              Shorten retention
            </button>
          </div>
        </Modal>
      )}
    </form>
  )
}
export function Preferences({
  dark,
  still,
  setDark,
  setStill,
  config,
  error,
  applied,
  reload,
}: {
  dark: boolean
  still: boolean
  setDark: (v: boolean) => void
  setStill: (v: boolean) => void
  config?: Settings
  error?: string
  applied: (s: Settings) => void
  reload: () => void
}) {
  const [retryFrom, retry] = useState<Settings>()
  const [sounds, setSounds] = useState(() => localStorage.getItem('sounds') === 'on')
  useEffect(() => {
    if (config !== retryFrom) retry(undefined)
  }, [config, retryFrom])
  return (
    <div className="settingGrid">
      <section>
        <h2>Interface</h2>
        <Switch label="Dark mode" on={dark} set={setDark} />
        <Switch label="Reduce motion" on={still} set={setStill} />
        <Switch
          label="Interface sounds"
          on={sounds}
          set={(on) => {
            setSounds(on)
            localStorage.setItem('sounds', on ? 'on' : 'off')
            if (on) feedback('sensor')
          }}
        />
      </section>
      {error ? (
        <div>
          <p role="alert">{error}</p>
          <button className="link" onClick={reload}>
            Retry
          </button>
        </div>
      ) : config && config !== retryFrom ? (
        <DeviceForm
          config={config}
          applied={applied}
          reload={() => {
            retry(config)
            reload()
          }}
        />
      ) : (
        <p>Loading settings…</p>
      )}
    </div>
  )
}

export function Alerts({
  now,
  history,
}: {
  now: number
  history: (c: Channel, at: number, hours: number) => void
}) {
  const [state, filter] = useState('')
  const [severity, level] = useState('')
  const [hours, period] = useState(0)
  const [before, paginate] = useState<number[]>([])
  const [anchor, setAnchor] = useState(now)
  const params = new URLSearchParams({ limit: '8' })
  if (state) params.set('state', state)
  if (severity) params.set('severity', severity)
  if (hours) params.set('from', new Date(anchor - hours * hour).toISOString())
  if (before.length) params.set('before', String(before.at(-1)))
  const { data, error } = useRead<Events<Episode>>('alerts?' + params, 30)
  function reset() {
    paginate([])
    setAnchor(now)
  }
  return (
    <>
      <header>
        <div>
          <h1>Alerts</h1>
          <p>UTC</p>
        </div>
      </header>
      <div className="eventFilters">
        <div className="range">
          {['', 'open', 'closed'].map((item, i) => (
            <button
              key={item}
              aria-pressed={state === item}
              className={state === item ? 'here' : ''}
              onClick={() => {
                reset()
                filter(item)
              }}
            >
              {['All', 'Open', 'Resolved'][i]}
            </button>
          ))}
        </div>
        <select
          aria-label="Severity"
          value={severity}
          onChange={(e) => {
            reset()
            level(e.target.value)
          }}
        >
          <option value="">All severities</option>
          <option value="info">Info</option>
          <option value="warning">Warning</option>
          <option value="critical">Critical</option>
        </select>
        <select
          aria-label="Opening time"
          value={hours}
          onChange={(e) => {
            reset()
            period(+e.target.value)
          }}
        >
          <option value={0}>All time</option>
          <option value={1}>Last hour</option>
          <option value={24}>Last 24h</option>
          <option value={168}>Last 7 days</option>
        </select>
      </div>
      {error && <p role="alert">{error}</p>}
      <section className="episodes">
        {data?.items.map((e) => {
          const open = !e.closed_at
          const Icon = open
            ? TriangleAlert
            : e.channel === 'light'
              ? Sun
              : e.channel === 'tha'
                ? Wind
                : Thermometer
          return (
            <article className={'event' + (open ? ' isOpen' : '')} key={e.id}>
              <span className="eventIcon">
                <Icon />
              </span>
              <div>
                <div className="row">
                  <h3>{eventName(e)}</h3>
                  <span className="badge">{open ? 'Open' : 'Resolved'}</span>
                </div>
                <p>
                  {e.trigger_value != null && `${e.trigger_value} ${e.unit ?? ''} · `}
                  {e.details && `${e.details} · `}
                  {e.severity}
                </p>
                <div className="dates">
                  <span>
                    Opened <b>{stamp(e.opened_at)}</b>
                  </span>
                  {e.closed_at && (
                    <span>
                      Recovered{' '}
                      <b>
                        {date(e.closed_at) === date(e.opened_at)
                          ? clock(e.closed_at)
                          : stamp(e.closed_at)}
                      </b>
                    </span>
                  )}
                </div>
              </div>
              <button
                className="link"
                onClick={() =>
                  history(e.channel === 'light' ? 'light' : 'temperature', Date.parse(e.opened_at), hour)
                }
              >
                Inspect history
                <ArrowUpRight size={16} />
              </button>
            </article>
          )
        })}
        {!error && !data && <p className="empty">Loading alerts…</p>}
        {data && !data.items.length && <p className="empty">No matching alerts.</p>}
        {(before.length > 0 || data?.next_before) && (
          <div className="pages row">
            <button disabled={!before.length} onClick={() => paginate(before.slice(0, -1))}>
              <ChevronLeft />
              Newer
            </button>
            Page {before.length + 1}
            <button
              disabled={!data?.next_before}
              onClick={() => paginate([...before, data!.next_before!])}
            >
              Older
              <ChevronRight />
            </button>
          </div>
        )}
      </section>
    </>
  )
}
