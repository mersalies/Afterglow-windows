import { useEffect, useState } from "react";
import { invoke } from "@tauri-apps/api/core";
import type { NowPlaying } from "./media";
import { demoLyrics, inBrowser } from "./demo";

export interface Line {
  timeMs: number;
  text: string;
}

export interface Lyrics {
  synced: boolean;
  lines: Line[];
  source: string;
}

export type LyricsState =
  | { status: "idle" }
  | { status: "loading" }
  | { status: "done"; lyrics: Lyrics };

/** Lyrics for the playing track, looked up once per track. */
export function useLyrics(np: NowPlaying | null): LyricsState {
  const [state, setState] = useState<LyricsState>({ status: "idle" });
  const artist = np?.artist ?? "";
  const title = np?.title ?? "";
  const album = np?.album ?? "";
  // Durations wobble by a few ms between updates: a 2 s bucket is the same track.
  const bucket = Math.round((np?.durationMs ?? 0) / 2000);

  useEffect(() => {
    if (!title) {
      setState({ status: "idle" });
      return;
    }
    if (inBrowser) {
      setState({ status: "done", lyrics: demoLyrics });
      return;
    }
    let alive = true;
    setState({ status: "loading" });
    invoke<Lyrics>("find_lyrics", { artist, title, album, durationMs: bucket * 2000 })
      .then((lyrics) => alive && setState({ status: "done", lyrics }))
      .catch(() => alive && setState({ status: "done", lyrics: { synced: false, lines: [], source: "" } }));
    return () => {
      alive = false;
    };
  }, [artist, title, album, bucket]);

  return state;
}

/** One phrase on the stage: at most six words, each with the moment it is sung. */
export interface Phrase {
  id: string;
  startMs: number;
  endMs: number;
  words: { text: string; atMs: number }[];
}

const PER_PHRASE = 6;

/**
 * Synced lines → stage phrases, as the QML version cut them: a line of more
 * than six words splits into even groups. Each word gets about 0.22 s plus
 * 0.05 s a letter of singing; if that overruns the line, everything is squeezed
 * to 92% of it, so words light at the pace they are sung and a pause after the
 * line stays a pause.
 */
export function toPhrases(lines: Line[], durationMs: number): Phrase[] {
  const out: Phrase[] = [];
  lines.forEach((line, i) => {
    const start = line.timeMs;
    const end = lines[i + 1]?.timeMs ?? (durationMs > start ? durationMs : start + 5000);
    const words = (line.text || "♪").split(/\s+/).filter(Boolean);
    if (!words.length) words.push("♪");
    const avail = Math.max(600, end - start) * 0.92;
    const need = words.map((w) => 220 + 50 * w.length);
    const sum = need.reduce((a, b) => a + b, 0) || 1;
    const squeeze = Math.min(1, avail / sum);
    let acc = start;
    const times = need.map((d) => {
      const t = acc;
      acc += d * squeeze;
      return t;
    });
    const groups = Math.ceil(words.length / PER_PHRASE);
    const size = Math.ceil(words.length / groups);
    const mine: Phrase[] = [];
    for (let k = 0; k < words.length; k += size) {
      mine.push({
        id: `${i}.${k}`,
        startMs: times[k],
        endMs: end,
        words: words.slice(k, k + size).map((text, j) => ({ text, atMs: times[k + j] })),
      });
    }
    mine.forEach((ph, k) => {
      if (k + 1 < mine.length) ph.endMs = mine[k + 1].startMs;
    });
    out.push(...mine);
  });
  return out;
}

/** Index of the phrase at `pos`, -1 before the first one. */
export function phraseAt(phrases: Phrase[], pos: number): number {
  let lo = 0;
  let hi = phrases.length - 1;
  let found = -1;
  while (lo <= hi) {
    const mid = (lo + hi) >> 1;
    if (phrases[mid].startMs <= pos) {
      found = mid;
      lo = mid + 1;
    } else hi = mid - 1;
  }
  return found;
}
