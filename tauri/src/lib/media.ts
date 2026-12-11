import { useEffect, useRef, useState } from "react";
import { invoke } from "@tauri-apps/api/core";
import { listen } from "@tauri-apps/api/event";
import { demoNowPlaying, inBrowser } from "./demo";

/** What the core reports for the current media session (src-tauri/src/media.rs). */
export interface NowPlaying {
  source: string;
  sourceId: string;
  title: string;
  artist: string;
  album: string;
  durationMs: number;
  positionMs: number;
  /** Unix ms at which positionMs was true. */
  sampledAt: number;
  playing: boolean;
  cover: string | null;
  canSeek: boolean;
  canNext: boolean;
  canPrev: boolean;
}

export type Action = "toggle" | "play" | "pause" | "next" | "previous";

export function control(action: Action) {
  return invoke("media_control", { action }).catch((e) => console.warn("media_control", e));
}

export function seek(positionMs: number) {
  return invoke("media_control", { action: "seek", positionMs: Math.round(positionMs) })
    .catch((e) => console.warn("seek", e));
}

/** The playing track, kept current by the core's events. */
export function useNowPlaying(): NowPlaying | null {
  const [np, setNp] = useState<NowPlaying | null>(null);
  useEffect(() => {
    if (inBrowser) {
      setNp(demoNowPlaying());
      const t = setInterval(() => setNp(demoNowPlaying()), 5000);
      return () => clearInterval(t);
    }
    let alive = true;
    invoke<NowPlaying | null>("now_playing").then((v) => alive && setNp(v));
    const off = listen<NowPlaying | null>("media://now-playing", (e) => setNp(e.payload));
    return () => {
      alive = false;
      off.then((f) => f());
    };
  }, []);
  return np;
}

/** Position at this moment, in ms. */
export function positionAt(np: NowPlaying | null, now = Date.now()): number {
  if (!np) return 0;
  let p = np.positionMs + (np.playing ? now - np.sampledAt : 0);
  if (np.durationMs > 0) p = Math.min(p, np.durationMs);
  return Math.max(0, p);
}

/** Position updated every animation frame (only while playing). */
export function usePosition(np: NowPlaying | null): number {
  const [pos, setPos] = useState(() => positionAt(np));
  const raf = useRef(0);
  useEffect(() => {
    setPos(positionAt(np));
    if (!np?.playing) return;
    const tick = () => {
      setPos(positionAt(np));
      raf.current = requestAnimationFrame(tick);
    };
    raf.current = requestAnimationFrame(tick);
    return () => cancelAnimationFrame(raf.current);
  }, [np]);
  return pos;
}

export function formatTime(ms: number): string {
  const s = Math.max(0, Math.floor(ms / 1000));
  return `${Math.floor(s / 60)}:${String(s % 60).padStart(2, "0")}`;
}
