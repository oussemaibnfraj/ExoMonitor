import { useEffect, useState, lazy, Suspense, type FormEvent } from 'react'
import { createRoot } from 'react-dom/client'
import {
  ArrowRight,
  Bell,
  ChartSpline,
  House,
  Settings as Gear,
  Mic,
  Moon,
  Sun,
  LogOut,
  Eye,
  EyeOff,
} from 'lucide-react'
import {
  ApiError,
  request,
  useRead,
  clock,
  channels,
  hour,
  type Settings,
  type Episode,
  type Events,
  type Channel,
  type Snapshot,
  type WindowRange,
} from './api'
import { Overview } from './Overview'
import { feedback } from './sound'
import { Alerts, Preferences } from './Manage'
import { Controls, Health, Modal } from './Device'
import './style.css'

const History = lazy(() => import('./History'))
const pages = ['Overview', 'History', 'Alerts', 'Settings'] as const
type Page = (typeof pages)[number]
const icons = [House, ChartSpline, Bell, Gear]
function Logo() {
  return (
    <div className="brand">
      <svg
        viewBox="0 0 36 36"
        width="32"
        height="32"
        aria-hidden="true"
        fill="none"
        stroke="currentColor"
        strokeLinecap="round"
        strokeWidth={3.1}
      >
        {[0, 7, 14].map((y) => (
          <path
            key={y}
            d={`M3 ${14 + y} C14 ${14 + y} 15 ${2 + y} 25 ${6 + y} Q29 ${8 + y} 33 ${6 + y}`}
          />
        ))}
      </svg>
      ExoMonitor
    </div>
  )
}
function SignIn({ enter, message }: { enter: () => void; message: string }) {
  const [busy, setBusy] = useState(false)
  const [show, toggle] = useState(false)
  const [error, setError] = useState(message)
  async function login(e: FormEvent<HTMLFormElement>) {
    e.preventDefault()
    const field = e.currentTarget.elements.namedItem('owner') as HTMLInputElement
    if (busy || !field.value) return
    setBusy(true)
    setError('')
    let signedIn = false
    try {
      await request('session', {
        method: 'POST',
        body: field.value,
      })
      signedIn = true
      await request('session')
      enter()
    } catch (e) {
      setError(
        e instanceof ApiError && e.status === 401
          ? signedIn
            ? 'Allow cookies to stay signed in.'
            : 'Incorrect password. Try again.'
          : e instanceof ApiError && e.status === 429
            ? 'Too many attempts. Try again in a minute.'
            : (e as Error).message,
      )
    } finally {
      field.value = ''
      setBusy(false)
    }
  }
  return (
    <main className="welcome">
      <div className="emblem">
        <svg viewBox="-160 -160 320 320" aria-hidden="true">
          {Array.from({ length: 144 }, (_, i) => {
            const a = i * 2.5,
              b =
                12 +
                35 * (0.5 + 0.37 * Math.sin((a * Math.PI) / 90) + 0.09 * Math.sin((a * Math.PI) / 16))
            return (
              <line
                key={i}
                x1="0"
                x2="0"
                y1="-103"
                y2={-103 - b}
                transform={`rotate(${a})`}
                stroke="currentColor"
                strokeWidth="2.1"
                strokeLinecap="round"
                opacity={0.28 + b / 72}
              />
            )
          })}
          <circle r="94" stroke="var(--rule)" fill="var(--panel)" />
          <circle cy="-101" r="4" fill="var(--pin)" />
        </svg>
        <Logo />
      </div>
      <form className="login" onSubmit={login}>
        <h1>Owner sign-in</h1>
        <label htmlFor="owner">Password</label>
        <div className="password">
          <input
            id="owner"
            name="owner"
            type={show ? 'text' : 'password'}
            autoComplete="current-password"
            spellCheck={false}
            required
            autoCapitalize="none"
          />
          <button
            type="button"
            aria-label={show ? 'Hide password' : 'Show password'}
            onClick={() => toggle(!show)}
          >
            {show ? <EyeOff /> : <Eye />}
          </button>
        </div>
        {error && <p role="alert">{error}</p>}
        <button className="solid" disabled={busy}>
          {busy ? 'Signing in…' : 'Sign in'}
          <ArrowRight size={18} />
        </button>
      </form>
    </main>
  )
}
function Dashboard({
  exit,
  dark,
  setDark,
  still,
  setStill,
}: {
  exit: () => void
  dark: boolean
  setDark: (v: boolean) => void
  still: boolean
  setStill: (v: boolean) => void
}) {
  const [page, go] = useState<Page>('Overview')
  const [channel, select] = useState<Channel>(channels[0])
  const [panel, open] = useState<'controls' | 'health' | null>(null)
  const [notice, notify] = useState('')
  const [settings, setSettings] = useState<Settings>()
  const [windowRange, zoom] = useState<WindowRange>()
  const [cursor, inspect] = useState<number | null>(null)
  const [refresh, reload] = useState(0)
  const [recording, setRecording] = useState(false)
  const config = useRead<Settings>('settings', 0, refresh)
  useEffect(() => {
    if (config.data) setSettings(config.data)
  }, [config.data])
  const period = settings?.snapshot_s ?? 10
  const overview = page === 'Overview'
  const latest = useRead<Snapshot>(overview ? 'sensors/live' : 'sensors/latest', overview ? 2 : period)
  const alerts = useRead<Events<Episode>>('alerts?state=open', Math.min(30, Math.max(5, period)))
  const now = latest.data ? Date.parse(latest.data.server_time) : Date.now()
  const active = alerts.data?.items ?? []
  function chooseSensor(next: Channel) {
    if (next !== channel) {
      select(next)
      feedback('sensor')
    }
  }
  function navigate(next: Page) {
    go(next)
    window.scrollTo(0, 0)
    notify('')
    if (next === 'Settings') reload((r) => r + 1)
  }
  function history(next: Channel, at: number | null, duration: number) {
    select(next)
    inspect(at)
    const end = at === null ? now : Math.min(now, at + duration / 2)
    zoom({ start: end - duration, end })
    navigate('History')
  }
  async function logout() {
    try {
      await request('session', { method: 'DELETE' })
      exit()
    } catch (e) {
      if (e instanceof ApiError && e.status === 401) exit()
      else notify('Sign-out failed. Reconnect and try again.')
    }
  }

  return (
    <div className="shell">
      <div className="mast">
        <Logo />
        <nav aria-label="Main">
          {pages.map((name, i) => {
            const Icon = icons[i]
            return (
              <button
                key={name}
                className={page === name ? 'here' : ''}
                aria-current={page === name ? 'page' : undefined}
                onClick={() => navigate(name)}
              >
                <Icon size={19} />
                {name}
                {i === 2 && active.length > 0 && <b className="badgedot" />}
              </button>
            )
          })}
        </nav>
        <div className="mastActions">
          <button
            className="square"
            aria-label={dark ? 'Switch to light mode' : 'Switch to dark mode'}
            onClick={() => setDark(!dark)}
          >
            {dark ? <Sun size={19} /> : <Moon size={19} />}
          </button>
          <button
            className={'controlsBtn' + (recording ? ' recording' : '')}
            onClick={() => open('controls')}
          >
            <Mic size={17} />
            {recording ? 'Recording' : 'Device controls'}
          </button>
        </div>
      </div>
      <main key={page}>
        {notice && <p role="alert">{notice}</p>}
        {latest.error && (
          <div className="warning" role="alert">
            {latest.error} {latest.data && 'Last update ' + clock(now) + ' UTC'}
          </div>
        )}
        {page === 'Overview' && (
          <Overview
            snapshot={latest.data}
            failed={!!latest.error}
            channel={channel}
            select={chooseSensor}
            alerts={alerts.data?.items}
            alertsError={alerts.error}
            onAlerts={() => navigate('Alerts')}
            health={() => open('health')}
            history={(at) => history(channel, at, 24 * hour)}
          />
        )}
        {page === 'History' && (
          <Suspense fallback={<p>Loading history…</p>}>
            <History
              channel={channel}
              select={chooseSensor}
              initial={windowRange ?? { start: now - 6 * hour, end: now }}
              at={cursor}
              now={now}
              dark={dark}
            />
          </Suspense>
        )}
        {page === 'Alerts' && <Alerts now={now} history={history} />}
        {page === 'Settings' && (
          <>
            <header>
              <h1>Settings</h1>
              <button className="outline" onClick={logout}>
                <LogOut size={16} />
                Sign out
              </button>
            </header>
            <Preferences
              dark={dark}
              still={still}
              setDark={setDark}
              setStill={setStill}
              config={settings}
              error={config.error}
              reload={() => reload((r) => r + 1)}
              applied={setSettings}
            />
          </>
        )}
      </main>
      {panel === 'health' && (
        <Modal title="Device health" close={() => open(null)}>
          <Health />
        </Modal>
      )}
      <Controls
        show={panel === 'controls'}
        close={() => open(null)}
        active={active.length > 0}
        onCapture={setRecording}
      />
    </div>
  )
}
function App() {
  const [auth, setAuth] = useState<'checking' | 'in' | 'out'>('checking')
  const [message, setMessage] = useState('')
  const [dark, setDark] = useState(() => localStorage.getItem('theme') === 'dark')
  const [still, setStill] = useState(() => localStorage.getItem('motion') === 'reduce')
  useEffect(() => {
    document.body.classList.toggle('dark', dark)
    document.body.classList.toggle('still', still)
    localStorage.setItem('theme', dark ? 'dark' : 'light')
    localStorage.setItem('motion', still ? 'reduce' : 'auto')
  }, [dark, still])
  useEffect(() => {
    function expired() {
      setAuth('out')
      setMessage('Session expired. Sign in again.')
    }
    function check() {
      request('session')
        .then(() => setAuth('in'))
        .catch((e) => {
          setMessage(e.status === 401 ? '' : e.message)
          setAuth('out')
        })
    }
    function restored(e: PageTransitionEvent) {
      if (e.persisted) location.reload()
    }
    check()
    window.addEventListener('pageshow', restored)
    window.addEventListener('session-end', expired)
    return () => {
      window.removeEventListener('pageshow', restored)
      window.removeEventListener('session-end', expired)
    }
  }, [])
  if (auth === 'checking')
    return (
      <main className="loading">
        <Logo />
      </main>
    )
  if (auth === 'out') return <SignIn enter={() => setAuth('in')} message={message} />
  return (
    <Dashboard
      exit={() => {
        setAuth('out')
        setMessage('')
      }}
      dark={dark}
      still={still}
      setDark={setDark}
      setStill={setStill}
    />
  )
}
createRoot(document.getElementById('root')!).render(<App />)
