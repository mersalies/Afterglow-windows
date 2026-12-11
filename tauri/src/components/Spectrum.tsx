import { useEffect, useRef } from "react";
import { BARS, sampleAudio } from "../lib/audio";

/** Bar spectrum rising from the bottom edge of the window, in the accent colour. */
export function Spectrum({ visible }: { visible: boolean }) {
  const canvas = useRef<HTMLCanvasElement>(null);

  useEffect(() => {
    const c = canvas.current;
    if (!c) return;
    const ctx = c.getContext("2d");
    if (!ctx) return;
    const shown = new Array<number>(BARS).fill(0);
    let raf = 0;
    let last = performance.now();
    let colour = "#fff";
    let colourAt = 0;

    const draw = (now: number) => {
      const dpr = window.devicePixelRatio || 1;
      const w = c.clientWidth;
      const h = c.clientHeight;
      if (c.width !== Math.round(w * dpr) || c.height !== Math.round(h * dpr)) {
        c.width = Math.round(w * dpr);
        c.height = Math.round(h * dpr);
      }
      if (now - colourAt > 500) {
        colourAt = now;
        colour = getComputedStyle(c).getPropertyValue("--accent").trim() || "#fff";
      }
      const { bars } = sampleAudio(now);
      const dt = now - last;
      last = now;
      const follow = 1 - Math.exp(-dt / 45); // ~90 ms

      ctx.setTransform(dpr, 0, 0, dpr, 0, 0);
      ctx.clearRect(0, 0, w, h);
      ctx.fillStyle = colour;
      const gap = 3;
      const bw = (w - gap * (BARS - 1)) / BARS;
      for (let i = 0; i < BARS; i++) {
        shown[i] += ((bars[i] ?? 0) - shown[i]) * follow;
        const v = shown[i];
        const bh = Math.max(2, h * v);
        ctx.globalAlpha = 0.35 + 0.65 * v;
        ctx.beginPath();
        ctx.roundRect(i * (bw + gap), h - bh, bw, bh, Math.min(bw / 2, 3));
        ctx.fill();
      }
      raf = requestAnimationFrame(draw);
    };
    raf = requestAnimationFrame(draw);
    return () => cancelAnimationFrame(raf);
  }, []);

  return <canvas className="spectrum" ref={canvas} style={{ opacity: visible ? 0.32 : 0 }} />;
}
