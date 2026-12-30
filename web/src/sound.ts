let context: AudioContext | undefined
let lastDial = -Infinity

// Only called from direct user interactions. Leave polling and navigation silent.
export function feedback(kind: 'dial' | 'sensor') {
  if (localStorage.getItem('sounds') !== 'on' || !window.AudioContext) return
  const dial = kind === 'dial'
  const now = performance.now()
  if (dial && now - lastDial < 115) return
  if (dial) lastDial = now

  const audio = (context ??= new AudioContext())
  if (audio.state === 'suspended') void audio.resume().catch(() => {})
  const start = audio.currentTime
  const end = start + (dial ? 0.09 : 0.16)
  const tone = audio.createOscillator()
  const volume = audio.createGain()
  // A rounded attack and a short downward glide avoid a sharp click.
  tone.frequency.setValueAtTime(dial ? 410 : 540, start)
  tone.frequency.exponentialRampToValueAtTime(dial ? 345 : 430, end)
  volume.gain.setValueAtTime(0, start)
  volume.gain.linearRampToValueAtTime(dial ? 0.035 : 0.055, start + 0.014)
  volume.gain.exponentialRampToValueAtTime(0.0001, end)
  tone.connect(volume).connect(audio.destination)
  tone.start(start)
  tone.stop(end)
}
