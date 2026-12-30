import { useEffect, useMemo, useRef, useState } from 'react'
import { ChartNoAxesCombined, ChevronLeft, ChevronRight, Download } from 'lucide-react'
import { init, use } from 'echarts/core'
import { LineChart } from 'echarts/charts'
import { GridComponent } from 'echarts/components'
import { CanvasRenderer } from 'echarts/renderers'
import {
  buckets,
  channels,
  clock,
  date,
  hour,
  names,
  range,
  request,
  stamp,
  summary,
  units,
  useRead,
  value,
  type Channel,
  type Events,
  type HistoryData,
  type Motion,
  type Point,
  type WindowRange,
} from './api'
import { symbols } from './Overview'
use([GridComponent, LineChart, CanvasRenderer])

function Plot({
  series,
  selected,
  compare,
  index,
  dark,
}: {
  series: (Point | null)[]
  selected: boolean
  compare: boolean
  index: number
  dark: boolean
}) {
  const ref = useRef<HTMLDivElement>(null)
  useEffect(() => {
    const el = ref.current!,
      chart = init(el)
    const style = getComputedStyle(el)
    const color = style.color
    chart.setOption({
      animation: false,
      grid: { top: 10, bottom: 10, left: compare ? 2 : 48, right: 2 },
      xAxis: { type: 'category', boundaryGap: false, data: series.map((_, i) => i), show: false },
      yAxis: {
        type: 'value',
        scale: true,
        splitNumber: selected ? 3 : 1,
        axisLabel: { show: !compare, color: style.getPropertyValue('--soft').trim(), fontSize: 11 },
        splitLine: { lineStyle: { color: style.getPropertyValue('--rule').trim() } },
      },
      series: [
        {
          type: 'line',
          data: series.map((p) => p?.mean ?? null),
          showSymbol: true,
          symbol: 'circle',
          symbolSize: (_: unknown, params: { dataIndex: number }) => {
            const i = params.dataIndex
            return series[i - 1]?.mean == null && series[i + 1]?.mean == null ? 5 : 0
          },
          silent: true,
          lineStyle: { width: selected ? 2.2 : 1.6, color },
          itemStyle: { color },
          areaStyle: { color, opacity: 0.09 },
        },
      ],
    })
    const observer = new ResizeObserver(() => chart.resize())
    observer.observe(el)
    return () => {
      observer.disconnect()
      chart.dispose()
    }
  }, [series, selected, compare, dark])
  const stats = useMemo(() => summary(series.filter((p) => p != null)), [series])
  return (
    <div className="plot">
      <div className="canvas" ref={ref} />
      {stats ? (
        <i
          className="hair"
          style={{
            left: `calc(${compare ? 2 : 48}px + (100% - ${compare ? 4 : 50}px) * ${index / Math.max(1, series.length - 1)})`,
          }}
        />
      ) : (
        <span>No valid data</span>
      )}
    </div>
  )
}
const text = (c: Channel, n: number | null | undefined) =>
  n == null ? '—' : value(c, n) + ' ' + units[c]
const iso = (ms: number) => new Date(ms).toISOString().slice(0, 16)
function Track({
  c,
  start,
  end,
  active,
  compare,
  index,
  select,
  dark,
}: {
  c: Channel
  active: boolean
  compare: boolean
  index: number
  select: () => void
  dark: boolean
} & WindowRange) {
  const { data, error } = useRead<HistoryData>(
    'history?channel=' + c + '&' + range(start, end) + '&limit=360',
  )
  const series = useMemo(() => (data ? buckets(data, start, end) : []), [data, start, end])
  const stats = data ? summary(data.points) : null
  const point = series[index]
  const Icon = symbols[c]
  return (
    <section className={'trace ' + c + (active ? ' selected' : '')}>
      {compare && (
        <button onClick={select} aria-pressed={active}>
          <span>
            <Icon size={16} />
            {names[c]}
          </span>
          <strong>{text(c, point?.mean)}</strong>
        </button>
      )}
      {error ? (
        <p role="alert">{error}</p>
      ) : data ? (
        <Plot series={series} selected={active} compare={compare} index={index} dark={dark} />
      ) : (
        <p>Loading…</p>
      )}
      {active && data && (
        <div className="summary">
          <div className="stats">
            {stats &&
              Object.entries(stats).map(([k, v]) => (
                <span key={k}>
                  {k}
                  <b>{text(c, v)}</b>
                </span>
              ))}
          </div>
          <div className="inspection">
            <b>{names[c]}</b> ·{' '}
            {point
              ? point.valid_count
                ? `Mean ${text(c, point.mean)} · ${point.valid_count}/${point.attempts} valid`
                : 'No valid readings'
              : 'No samples'}
          </div>
        </div>
      )}
    </section>
  )
}
function SampleTable({ c, start, end }: { c: Channel } & WindowRange) {
  const { data, error } = useRead<HistoryData>(
    'history?channel=' + c + '&' + range(start, end) + '&limit=360',
  )
  return error ? (
    <p role="alert">{error}</p>
  ) : (
    <div className="table">
      <table>
        <thead>
          <tr>
            {['UTC', 'Min', 'Mean', 'Max', 'Valid'].map((t) => (
              <th key={t}>{t}</th>
            ))}
          </tr>
        </thead>
        <tbody>
          {data?.points.map((p) => (
            <tr key={p.start}>
              <td>{stamp(p.start)}</td>
              {[p.min, p.mean, p.max].map((n, i) => (
                <td key={i}>{text(c, n)}</td>
              ))}
              <td>
                {p.valid_count}/{p.attempts}
              </td>
            </tr>
          ))}
        </tbody>
      </table>
    </div>
  )
}
export default function History({
  channel,
  select,
  initial,
  at,
  now,
  dark,
}: {
  channel: Channel
  select: (c: Channel) => void
  initial: WindowRange
  at: number | null
  now: number
  dark: boolean
}) {
  const [{ start, end }, setRange] = useState(initial)
  const [compare, toggle] = useState(false)
  const [table, expand] = useState(false)
  const [error, report] = useState('')
  const width = end - start,
    step = Math.ceil(width / 360),
    last = Math.ceil(width / step) - 1
  const [index, pick] = useState(
    at == null ? last : Math.min(last, Math.max(0, Math.floor((at - start) / step))),
  )
  const motion = useRead<Events<Motion>>(compare ? 'motion?' + range(start, end) + '&limit=200' : null)
  function update(a: number, b: number) {
    if (a >= b || b - a > 90 * 24 * hour || b > now) {
      report('Choose an increasing range of up to 90 days ending by now.')
      return
    }
    report('')
    setRange({ start: a, end: b })
    pick(Math.ceil((b - a) / Math.ceil((b - a) / 360)) - 1)
  }
  async function download() {
    report('')
    try {
      const response = await request('history.csv?channel=' + channel + '&' + range(start, end))
      const link = document.createElement('a')
      link.download = channel + '.csv'
      link.href = URL.createObjectURL(await response.blob())
      link.click()
      setTimeout(() => URL.revokeObjectURL(link.href), 5000)
    } catch (e) {
      report((e as Error).message)
    }
  }
  const tick = (ms: number) => (width > 24 * hour ? date(ms) : clock(ms).slice(0, width <= hour ? 8 : 5))
  return (
    <>
      <header>
        <h1>History</h1>
        <button className="outline" onClick={download}>
          <Download />
          Export CSV
        </button>
      </header>
      <div className="channels">
        {channels.map((c) => {
          const Icon = symbols[c]
          return (
            <button key={c} aria-pressed={c === channel} onClick={() => select(c)}>
              <Icon />
              {names[c]}
            </button>
          )
        })}
      </div>
      <section className="history">
        <div className="datebar">
          <div className="row">
            <button aria-label="Previous interval" onClick={() => update(start - width, start)}>
              <ChevronLeft />
            </button>
            <span>
              {stamp(start)} – {date(start) === date(end) ? clock(end) : stamp(end)} UTC
            </span>
            <button
              aria-label="Next interval"
              disabled={end >= now}
              onClick={() => {
                const b = Math.min(now, end + width)
                update(b - width, b)
              }}
            >
              <ChevronRight />
            </button>
          </div>
          <div className="range">
            {[1, 6, 24, 168].map((n) => (
              <button
                key={n}
                className={width === n * hour ? 'here' : ''}
                onClick={() => update(now - n * hour, now)}
              >
                {n === 168 ? '7d' : n + 'h'}
              </button>
            ))}
          </div>
        </div>
        <details>
          <summary>Custom interval</summary>
          <form
            key={start + ':' + end}
            className="custom"
            onSubmit={(e) => {
              e.preventDefault()
              const f = new FormData(e.currentTarget)
              update(Date.parse(f.get('from') + 'Z'), Date.parse(f.get('to') + 'Z'))
            }}
          >
            <label>
              From · UTC
              <input required type="datetime-local" name="from" defaultValue={iso(start)} />
            </label>
            <label>
              To · UTC
              <input required type="datetime-local" name="to" defaultValue={iso(end)} />
            </label>
            <button className="solid">Apply</button>
          </form>
        </details>
        {error && <p role="alert">{error}</p>}
        <div className="row chartHead">
          <b>{stamp(start + index * step)} UTC</b>
          <button className="outline" onClick={() => toggle(!compare)} aria-pressed={compare}>
            <ChartNoAxesCombined />
            {compare ? 'Single chart' : 'Compare'}
          </button>
        </div>
        <div className={compare ? 'plots compare' : 'plots'}>
          {(compare ? channels : [channel]).map((c) => (
            <Track
              key={c}
              c={c}
              start={start}
              end={end}
              active={channel === c}
              compare={compare}
              index={index}
              select={() => select(c)}
              dark={dark}
            />
          ))}
          <div
            className="scrub"
            tabIndex={0}
            role="slider"
            aria-label="Inspect history"
            aria-valuemin={0}
            aria-valuemax={last}
            aria-valuenow={index}
            aria-valuetext={stamp(start + index * step) + ' UTC'}
            onKeyDown={(e) => {
              const keys: Record<string, number> = {
                Home: 0,
                End: last,
                ArrowLeft: index - 1,
                ArrowRight: index + 1,
                ArrowUp: index + 1,
                ArrowDown: index - 1,
              }
              if (e.key in keys) {
                e.preventDefault()
                pick(Math.max(0, Math.min(last, keys[e.key])))
              }
            }}
            onPointerDown={(e) => {
              e.currentTarget.setPointerCapture(e.pointerId)
              scrub(e)
            }}
            onPointerMove={(e) => {
              if (e.currentTarget.hasPointerCapture(e.pointerId)) scrub(e)
            }}
          />
          {compare && motion.data && (
            <div className="pulses">
              Motion{' '}
              <div>
                {motion.data.items.map((m) => (
                  <i
                    key={m.id}
                    style={{ left: (100 * (Date.parse(m.opened_at) - start)) / width + '%' }}
                  />
                ))}
              </div>
            </div>
          )}
          <div className="axis">
            <span>{tick(start)}</span>
            <span>{tick((start + end) / 2)}</span>
            <span>{tick(end)}</span>
          </div>
        </div>
        {compare && motion.data?.next_before && <p>Showing only the 200 most recent motion events.</p>}
        {motion.error && compare && <p>Motion unavailable</p>}
        <button className="link" onClick={() => expand(!table)} aria-expanded={table}>
          {table ? 'Hide table' : 'View table'}
        </button>
        {table && <SampleTable c={channel} start={start} end={end} />}
      </section>
    </>
  )
  function scrub(e: React.PointerEvent<HTMLDivElement>) {
    const box = e.currentTarget.getBoundingClientRect()
    pick(Math.max(0, Math.min(last, Math.round(((e.clientX - box.left) / box.width) * last))))
  }
}
