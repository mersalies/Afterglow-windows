import { useCallback, useEffect, useRef, useState } from "react";
import { convertFileSrc, invoke } from "@tauri-apps/api/core";
import type { NowPlaying } from "./media";
import { inBrowser } from "./demo";

/** A YouTube upload the core found (src-tauri/src/clips.rs). */
export interface Candidate {
  id: string;
  title: string;
  duration: number;
  score: number;
  clip: boolean;
}

interface Pick {
  chosen: Candidate | null;
  candidates: Candidate[];
  hidden: boolean;
}

export type ClipStatus = "idle" | "searching" | "loading" | "ready" | "none";

export interface Clip {
  status: ClipStatus;
  /** Title of the clip on the backdrop (or being loaded). */
  title: string;
  /** clip:// URL of the cached file (served by the core), when ready. */
  url: string;
  /** About as long as the track: follows its position. Otherwise it loops. */
  synced: boolean;
  /** Another clip for this track (searches first if needed); remembered. */
  next: () => void;
  /** No clip for this track, remembered. */
  hide: () => void;
  error: string;
}

const KEY = "afterglow.clips";

/** Clips on or off (C), kept between runs. */
export function useClipsEnabled(): [boolean, () => void] {
  const [on, setOn] = useState(() => localStorage.getItem(KEY) !== "off");
  useEffect(() => localStorage.setItem(KEY, on ? "on" : "off"), [on]);
  return [on, useCallback(() => setOn((v) => !v), [])];
}

/**
 * The music video for the playing track: the remembered pick, else a search;
 * then the download into the cache. A track change cancels whatever answer is
 * still on its way for the previous one.
 */
export function useClip(np: NowPlaying | null, enabled: boolean): Clip {
  const artist = np?.artist ?? "";
  const title = np?.title ?? "";
  const durationMs = np?.durationMs ?? 0;
  const key = title ? `${artist}\u0001${title}` : "";

  const [status, setStatus] = useState<ClipStatus>("idle");
  const [clip, setClip] = useState<Candidate | null>(null);
  const [url, setUrl] = useState("");
  const [error, setError] = useState("");
  const candidates = useRef<Candidate[]>([]);
  const choice = useRef(-1);
  // Bumped on every new request; late answers for an older one are dropped.
  const ticket = useRef(0);
  const track = useRef({ artist, title, durationMs });
  track.current = { artist, title, durationMs };

  // Id of the clip on screen (for "another clip").
  const current = useRef<string | null>(null);

  const use = useCallback((c: Candidate, t: number) => {
    current.current = c.id;
    setClip(c);
    setUrl("");
    setStatus("loading");
    invoke<string>("clip_fetch", { id: c.id })
      .then((name) => {
        if (t !== ticket.current) return;
        setUrl(convertFileSrc(name, "clip"));
        setStatus("ready");
      })
      .catch((e) => {
        if (t !== ticket.current) return;
        setError(String(e));
        setStatus("none");
      });
  }, []);

  const find = useCallback(
    (any: boolean, exclude: string | null = null) => {
      const t = ++ticket.current;
      const { artist, title, durationMs } = track.current;
      setStatus("searching");
      setError("");
      invoke<Pick>("clip_pick", { artist, title, durationMs, any, exclude })
        .then((p) => {
          if (t !== ticket.current) return;
          if (p.candidates.length) {
            candidates.current = p.candidates;
            choice.current = p.chosen ? p.candidates.findIndex((c) => c.id === p.chosen!.id) : -1;
          }
          if (p.chosen) use(p.chosen, t);
          else {
            setClip(null);
            setStatus("none");
          }
        })
        .catch((e) => {
          if (t !== ticket.current) return;
          setError(String(e));
          setStatus("none");
        });
    },
    [use],
  );

  // New track: forget the old clip, look again after a short pause (skipping
  // through tracks should not start a search for each).
  useEffect(() => {
    ticket.current++;
    candidates.current = [];
    choice.current = -1;
    current.current = null;
    setClip(null);
    setUrl("");
    setError("");
    setStatus("idle");
    if (!key || !enabled || inBrowser) return;
    const t = setTimeout(() => find(false), 1200);
    return () => clearTimeout(t);
  }, [key, enabled, find]);

  const next = useCallback(() => {
    if (!key) return;
    if (!candidates.current.length) {
      // The clip on screen came from memory: search, and skip it.
      find(true, current.current);
      return;
    }
    const t = ++ticket.current;
    choice.current = (choice.current + 1) % candidates.current.length;
    const c = candidates.current[choice.current];
    const { artist, title } = track.current;
    invoke("clip_remember", { artist, title, clip: c });
    use(c, t);
  }, [key, find, use]);

  const hide = useCallback(() => {
    if (!key) return;
    ticket.current++;
    const { artist, title } = track.current;
    invoke("clip_remember", { artist, title, clip: null });
    setUrl("");
    setStatus("none");
  }, [key]);

  const synced = !!clip && clip.duration > 0 && durationMs > 0 && Math.abs(clip.duration - durationMs / 1000) < 25;
  return { status, title: clip?.title ?? "", url, synced, next, hide, error };
}
