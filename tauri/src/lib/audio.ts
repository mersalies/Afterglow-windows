// The beat, from the core's `audio://levels` events (src-tauri/src/audio.rs).
// Kept outside React: animations read it every frame without re-rendering.
import { listen } from "@tauri-apps/api/event";
import { inBrowser } from "./demo";

export const BARS = 24;

interface Levels {
  bars: number[];
  bass: number;
  energy: number;
  kick: number | null;
}

const state = {
  bars: new Array<number>(BARS).fill(0),
  rawBass: 0,
  energy: 0,
  /** Smoothed bass, 0..1 (follows within ~110 ms). */
  bass: 0,
  kickAt: -1e9,
  kickAmp: 0,
  last: performance.now(),
};

function onLevels(l: Levels) {
  state.bars = l.bars;
  state.rawBass = l.bass;
  state.energy = l.energy;
  if (l.kick != null) {
    state.kickAt = performance.now();
    state.kickAmp = Math.min(1, 0.5 + l.kick * 0.6);
  }
}

if (!inBrowser) {
  listen<Levels>("audio://levels", (e) => onLevels(e.payload));
} else {
  // Demo: a 120 bpm kick and a moving spectrum, so the styles can be judged.
  let beat = 0;
  setInterval(() => {
    const t = performance.now() / 1000;
    const phase = (t * 2) % 1;
    const bars = Array.from({ length: BARS }, (_, i) => {
      const low = i < 5 ? Math.max(0, 1 - phase * 2.2) * 0.9 : 0;
      return Math.min(1, low + 0.25 + 0.2 * Math.sin(t * 3 + i * 0.7) * (1 - i / BARS));
    });
    const b = Math.floor(t * 2);
    onLevels({ bars, bass: (bars[0] + bars[1] + bars[2] + bars[3]) / 4, energy: 0.4, kick: b !== beat ? 0.8 : null });
    beat = b;
  }, 1000 / 45);
}

const easeOutCubic = (x: number) => 1 - (1 - x) ** 3;

/** Advance the smoothing; call once per frame before reading. */
export function sampleAudio(now = performance.now()) {
  const dt = Math.max(0, now - state.last);
  state.last = now;
  state.bass += (state.rawBass - state.bass) * (1 - Math.exp(-dt / 55));
  const k = Math.min(1, (now - state.kickAt) / 380);
  return {
    bass: state.bass,
    /** Kick pulse, 0..1, decaying over 380 ms. */
    kick: state.kickAmp * (1 - easeOutCubic(k)),
    bars: state.bars,
    energy: state.energy,
  };
}
