import { useEffect, useMemo, useRef, useState } from "react";
import type { NowPlaying } from "../lib/media";
import { type LyricsState, phraseAt, toPhrases } from "../lib/lyrics";
import { EXIT_MS, type Layout, type Style, type StyleSetting, pickStyle } from "../lib/kinetic";
import { DISPLAY_FAMILY, KineticPhrase } from "./Kinetic";

interface Entry {
  id: string;
  words: { text: string; atMs: number }[];
  timed: boolean;
  style: Style;
  leavingAt: number | null;
}

/** Layout needs the display face's real metrics: wait until it has loaded. */
function useFontReady() {
  const [ready, setReady] = useState(false);
  useEffect(() => {
    document.fonts.load(`100px ${DISPLAY_FAMILY}`).finally(() => setReady(true));
  }, []);
  return ready;
}

function useSize<T extends HTMLElement>() {
  const ref = useRef<T>(null);
  const [size, setSize] = useState({ w: 0, h: 0 });
  useEffect(() => {
    const el = ref.current;
    if (!el) return;
    const ro = new ResizeObserver(([e]) => setSize({ w: e.contentRect.width, h: e.contentRect.height }));
    ro.observe(el);
    return () => ro.disconnect();
  }, []);
  return [ref, size] as const;
}

/**
 * Centre stage. The current phrase of the synced lyrics (or the title, when
 * there are none yet) in one of the letter styles; each new phrase pushes the
 * old one into its exit. With "auto" every phrase gets another style.
 */
export function Stage(props: {
  np: NowPlaying | null;
  lyrics: LyricsState;
  pos: number;
  clock: () => number;
  styleSetting: StyleSetting;
  sphere: boolean;
}) {
  const { np, lyrics, pos, clock, styleSetting, sphere } = props;
  const fontReady = useFontReady();
  const [box, size] = useSize<HTMLDivElement>();

  const synced = lyrics.status === "done" && lyrics.lyrics.synced ? lyrics.lyrics : null;
  const phrases = useMemo(() => (synced ? toPhrases(synced.lines, np?.durationMs ?? 0) : []), [synced, np?.durationMs]);
  const idx = phrases.length ? phraseAt(phrases, pos) : -1;
  const lyricsMode = idx >= 0;
  const phrase = lyricsMode ? phrases[idx] : null;

  // What should be on stage; a new key swaps the phrase.
  const key = !np ? "" : phrase ? `L${phrase.id}\u0001${np.title}\u0001${np.artist}` : `T${np.title}\u0001${np.artist}`;
  const words = useMemo(
    () => (phrase ? phrase.words : (np?.title || "♪").split(/\s+/).filter(Boolean).map((text) => ({ text, atMs: 0 }))),
    [key], // eslint-disable-line react-hooks/exhaustive-deps
  );

  const [entries, setEntries] = useState<Entry[]>([]);
  const lastStyle = useRef<Style | null>(null);
  useEffect(() => {
    const now = performance.now();
    const style = key ? pickStyle(styleSetting, lastStyle.current) : null;
    if (style) lastStyle.current = style;
    setEntries((prev) => {
      const kept = prev.map((e) => (e.leavingAt === null ? { ...e, leavingAt: now } : e));
      if (!key || !style) return kept;
      return [...kept, { id: `${key}#${now}`, words, timed: !!phrase, style, leavingAt: null }];
    });
  }, [key, styleSetting]); // eslint-disable-line react-hooks/exhaustive-deps

  // Drop phrases whose exit is over.
  useEffect(() => {
    const leaving = entries.filter((e) => e.leavingAt !== null);
    if (!leaving.length) return;
    const due = Math.min(...leaving.map((e) => e.leavingAt! + EXIT_MS[e.style] + 450));
    const t = setTimeout(() => {
      const now = performance.now();
      setEntries((prev) => prev.filter((e) => e.leavingAt === null || now < e.leavingAt + EXIT_MS[e.style] + 450));
    }, Math.max(0, due - performance.now()) + 20);
    return () => clearTimeout(t);
  }, [entries]);

  const [textBottom, setTextBottom] = useState<number | null>(null);
  const base = Math.max(22, Math.min(72, size.h * 0.085));
  const maxFont = lyricsMode ? base : base * 0.8;

  return (
    <div className="stage" ref={box}>
      {fontReady &&
        size.w > 0 &&
        entries.map((e) => (
          <KineticPhrase
            key={e.id}
            words={e.words}
            timed={e.timed}
            style={e.style}
            leavingAt={e.leavingAt}
            width={size.w}
            height={size.h}
            maxFont={maxFont}
            sphere={sphere}
            clock={clock}
            onLayout={e.leavingAt === null ? (l: Layout) => setTextBottom(l.bottom) : undefined}
          />
        ))}

      {/* Artist under the title while the title holds the stage. */}
      <div
        className="stage-artist"
        style={{ top: (textBottom ?? size.h / 2) + 10, opacity: np && !lyricsMode ? 1 : 0 }}
      >
        {np?.artist}
        {np && lyrics.status === "loading" ? " · ищу текст…" : ""}
      </div>

      {!np && <div className="stage-empty">Включи музыку</div>}
    </div>
  );
}
