import { useEffect, useState } from 'react'

export class ApiError extends Error {
  constructor(
    public status: number,
    message: string,
  ) {
    super(message)
  }
}
const errors: Record<number, string> = {
  401: 'Sign in again.',
  403: 'Access denied.',
  404: 'Clip unavailable.',
  409: 'Device busy or settings changed.',
  422: 'Check the values and try again.',
  429: 'Wait a moment before trying again.',
  503: 'Service unavailable.',
}
export async function request(path: string, options: RequestInit = {}) {
  const headers = new Headers(options.headers)
  headers.set('X-ExoMonitor', '1')
  if (options.body && path !== 'session') headers.set('Content-Type', 'application/json')
  let response: Response
  const timeout = AbortSignal.timeout(15000)
  try {
    response = await fetch('/api/v1/' + path, {
      ...options,
      headers,
      mode: 'same-origin',
      cache: 'no-store',
      redirect: 'error',
      signal: options.signal ? AbortSignal.any([options.signal, timeout]) : timeout,
    })
  } catch {
    throw new ApiError(0, timeout.aborted ? 'Request timed out.' : 'Connection lost.')
  }
  if (!response.ok) {
    if (response.status === 401 && path !== 'session') window.dispatchEvent(new Event('session-end'))
    const message =
      path.startsWith('history.csv') && response.status === 422
        ? 'Choose a shorter range. CSV is limited to 10,000 rows.'
        : errors[response.status] || 'Request failed.'
    throw new ApiError(response.status, message)
  }
  return response
}
export async function json<T>(path: string, options?: RequestInit): Promise<T> {
  return (await request(path, options)).json()
}

// Retain the previous response on a failed refresh, never across a filter change.
export function useRead<T>(
  path: string | null,
  seconds = 0,
  revision = 0,
): { data?: T; error?: string } {
  const [result, set] = useState<{ path: string; data?: T; error?: string }>()
  useEffect(() => {
    if (!path) return
    const key = path
    let timer: number,
      busy = false
    const controller = new AbortController()
    const { signal } = controller
    async function refresh() {
      clearTimeout(timer)
      if (busy || signal.aborted || document.hidden) return
      busy = true
      try {
        const data = await json<T>(key, { signal })
        if (!signal.aborted) set({ path: key, data })
      } catch (e) {
        if (!signal.aborted)
          set((old) => ({
            path: key,
            data: old?.path === key ? old.data : undefined,
            error: (e as Error).message,
          }))
      } finally {
        busy = false
        if (seconds && !signal.aborted) timer = window.setTimeout(refresh, seconds * 1000)
      }
    }
    refresh()
    document.addEventListener('visibilitychange', refresh)
    return () => {
      controller.abort()
      clearTimeout(timer)
      document.removeEventListener('visibilitychange', refresh)
    }
  }, [path, seconds, revision])
  return result?.path === path ? result : {}
}
export const channels = ['temperature', 'humidity', 'voc_index', 'light'] as const
export type Channel = (typeof channels)[number]
export const names = {
  temperature: 'Temperature',
  humidity: 'Humidity',
  voc_index: 'VOC index',
  light: 'Light',
}
export const units = { temperature: '°C', humidity: '%RH', voc_index: '', light: 'lx' }
export const hour = 3600000
export const clock = (ms: number | string) => new Date(ms).toISOString().slice(11, 19)
export const date = (ms: number | string) =>
  new Date(ms).toLocaleDateString('en-GB', {
    day: 'numeric',
    month: 'short',
    year: 'numeric',
    timeZone: 'UTC',
  })
export const stamp = (ms: number | string) => date(ms) + ' · ' + clock(ms)
export const range = (start: number, end: number) =>
  new URLSearchParams({
    from: new Date(start).toISOString(),
    to: new Date(end).toISOString(),
  }).toString()
export const value = (c: Channel, n: number) => n.toFixed(c === 'temperature' ? 1 : 0)
export interface Reading {
  id: Channel
  observed_at: string | null
  value: number | null
  quality: 'ok' | 'unreadable' | 'malformed' | 'unavailable'
  freshness: 'unknown' | 'fresh' | 'stale'
}
export interface Snapshot {
  source?: 'live' | 'stored'
  server_time: string
  channels: Reading[]
}
export interface Episode {
  id: number
  kind: 'sensor_fault' | 'high_temperature'
  channel: string
  opened_at: string
  closed_at: string | null
  severity: string
  trigger_value: number | null
  unit: string | null
  details: string | null
}
export type Events<T> = { items: T[]; next_before: number | null }
export type Motion = { id: number; opened_at: string; pulse_count: number }
export type Settings = {
  revision: number
  snapshot_s: number
  history_days: number
  event_days: number
  high_enabled: boolean
  high_c: number
  clear_c: number
  hold_s: number
  audible: boolean
}
export type Point = {
  start: string
  mean: number | null
  min: number | null
  max: number | null
  attempts: number
  valid_count: number
}
export type HistoryData = { channel: Channel; bucket_ms: number; points: Point[] }
export type WindowRange = { start: number; end: number }
export function buckets(h: HistoryData, start: number, end: number) {
  const points: (Point | null)[] = Array(Math.ceil((end - start) / h.bucket_ms)).fill(null)
  for (const p of h.points) points[Math.round((Date.parse(p.start) - start) / h.bucket_ms)] = p
  return points
}
export function summary(points: Point[]) {
  let sum = 0,
    count = 0,
    min = Infinity,
    max = -Infinity
  for (const p of points)
    if (p.mean !== null && p.min !== null && p.max !== null) {
      count += p.valid_count
      sum += p.mean * p.valid_count
      min = Math.min(min, p.min)
      max = Math.max(max, p.max)
    }
  return count ? { min, max, mean: sum / count } : null
}
export function eventName(e: Episode) {
  if (e.kind === 'high_temperature') return 'High temperature'
  return e.channel === 'light' ? 'Light sensor fault' : 'Temperature, humidity and VOC fault'
}
