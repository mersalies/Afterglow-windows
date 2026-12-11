import { memo, useEffect, useLayoutEffect, useMemo, useRef } from "react";
import { sampleAudio } from "../lib/audio";
import {
  ENTER_EASE,
  ENTER_MS,
  EXIT_EASE,
  EXIT_MS,
  type Layout,
  type Style,
  effect,
  enterDelay,
  layoutPhrase,
  leaveDelay,
  popAt,
} from "../lib/kinetic";

export const DISPLAY_FAMILY = '"Yeseva One", Georgia, serif';

interface Props {
  words: { text: string; atMs: number }[];
  /** false: every word lit from the start (titles). */
  timed: boolean;
  style: Style;
  /** performance.now() when the phrase started leaving, else null. */
  leavingAt: number | null;
  width: number;
  height: number;
  maxFont: number;
  sphere: boolean;
  /** Track position now, in ms. */
  clock: () => number;
  onLayout?: (l: Layout) => void;
}

const clamp01 = (x: number) => (x < 0 ? 0 : x > 1 ? 1 : x);

/**
 * One phrase on the stage, built from single letters so each style can move
 * them on their own. Positions are laid out once; every frame a loop writes
 * each letter's transform straight to the DOM (no React work per frame).
 */
export const KineticPhrase = memo(function KineticPhrase(p: Props) {
  const layout = useMemo(
    () => layoutPhrase(p.words.map((w) => w.text), p.style, p.width, p.height, p.maxFont, DISPLAY_FAMILY),
    // eslint-disable-next-line react-hooks/exhaustive-deps
    [p.words, p.style, p.width, p.height, p.maxFont],
  );
  useLayoutEffect(() => p.onLayout?.(layout), [layout]); // eslint-disable-line react-hooks/exhaustive-deps

  const root = useRef<HTMLDivElement>(null);
  const els = useRef<(HTMLDivElement | null)[]>([]);
  const live = useRef(p);
  live.current = p;

  useEffect(() => {
    const born = performance.now();
    const litAt: number[] = layout.letters.map(() => NaN);
    const wasLit: boolean[] = layout.letters.map(() => false);
    let raf = 0;

    const tick = (now: number) => {
      const { style, timed, words, leavingAt, sphere, width, clock } = live.current;
      const audio = sampleAudio(now);
      const pos = clock();
      const frame = { t: now / 1000, bass: audio.bass, kick: audio.kick, width, layout, sphere };
      const el = root.current;
      if (el) {
        el.style.setProperty("--bass", audio.bass.toFixed(3));
        el.style.setProperty("--step", (0.8 + audio.bass * 0.7).toFixed(3));
      }

      for (const L of layout.letters) {
        const node = els.current[L.index];
        if (!node) continue;
        const lit = !timed || pos >= (words[L.wi]?.atMs ?? 0);
        if (lit !== wasLit[L.index]) {
          wasLit[L.index] = lit;
          node.classList.toggle("lit", lit);
          // Pop only when a word is sung, not for titles or on a seek backwards.
          litAt[L.index] = lit && timed ? now : NaN;
        }
        const pop = Number.isNaN(litAt[L.index]) ? 0 : popAt(now - litAt[L.index]);

        let i: number;
        let o = 0;
        if (leavingAt === null) {
          i = ENTER_EASE[style](clamp01((now - born - enterDelay(style, L)) / ENTER_MS[style]));
        } else {
          i = 1;
          o = EXIT_EASE[style](clamp01((now - leavingAt - leaveDelay(style, L)) / EXIT_MS[style]));
        }

        const fx = effect(style, L, i, o, pop, lit, frame);
        node.style.transform =
          `translate(${fx.dx.toFixed(2)}px, ${fx.dy.toFixed(2)}px) perspective(900px) ` +
          `rotateX(${fx.rx.toFixed(2)}deg) rotateY(${fx.ry.toFixed(2)}deg) rotate(${fx.rot.toFixed(2)}deg) scale(${fx.sc.toFixed(4)})`;
        node.style.opacity = clamp01(fx.op).toFixed(3);
        node.style.filter = fx.blur > 0.02 ? `blur(${(Math.min(1, fx.blur) * 18).toFixed(1)}px)` : "";
        if (style === "glitch") {
          node.style.setProperty("--split", (1.5 + audio.kick * 9 * (0.5 + 0.5 * Math.abs(L.r1))).toFixed(2));
        }
      }
      raf = requestAnimationFrame(tick);
    };
    raf = requestAnimationFrame(tick);
    return () => cancelAnimationFrame(raf);
  }, [layout]);

  const warmRow = p.style === "ball" && layout.letters.length > 4;
  return (
    <div className={`kinetic kinetic-${p.style}`} ref={root}>
      {layout.letters.map((L) => (
        <div
          key={L.index}
          ref={(n) => {
            els.current[L.index] = n;
          }}
          className={"letter" + (warmRow && L.row === 0 ? " warm" : "")}
          style={{
            left: L.x,
            top: L.y,
            width: L.width,
            height: L.height,
            fontSize: L.fs,
            lineHeight: `${layout.lineEm}em`,
            opacity: 0,
          }}
        >
          {p.style === "extrude"
            ? Array.from({ length: 7 }, (_, k) => (
                <span key={k} className="extr" style={{ "--k": 7 - k, "--shade": k } as React.CSSProperties}>
                  {L.ch}
                </span>
              ))
            : [2, 1, 0].map((k) => (
                <span key={k} className="depth" style={{ "--k": k + 1, "--a": 0.18 + (2 - k) * 0.08 } as React.CSSProperties}>
                  {L.ch}
                </span>
              ))}
          {p.style === "glitch" && (
            <>
              <span className="split split-r">{L.ch}</span>
              <span className="split split-c">{L.ch}</span>
            </>
          )}
          <span className="glyph">{L.ch}</span>
        </div>
      ))}
    </div>
  );
});
