import { useEffect, useState } from "react";

/** Every hue in the UI comes from the cover (see ../../../DESIGN.md). */
export interface Palette {
  accent: string;
  accent2: string;
  /** Dark field colour laid over the blurred cover. */
  tint: string;
}

export const NEUTRAL: Palette = { accent: "#c8b6ff", accent2: "#7fd1ff", tint: "#14121c" };

function rgbToHsv(r: number, g: number, b: number): [number, number, number] {
  const max = Math.max(r, g, b);
  const min = Math.min(r, g, b);
  const d = max - min;
  let h = 0;
  if (d > 0) {
    if (max === r) h = ((g - b) / d + 6) % 6;
    else if (max === g) h = (b - r) / d + 2;
    else h = (r - g) / d + 4;
    h /= 6;
  }
  return [h, max === 0 ? 0 : d / max, max];
}

function hsl(h: number, s: number, l: number) {
  return `hsl(${Math.round(h * 360)} ${Math.round(s * 100)}% ${Math.round(l * 100)}%)`;
}

/**
 * The two strongest hues of the cover: pixels are binned by hue and weighted by
 * saturation × brightness, so a vivid patch beats a big grey area. If the two
 * are almost the same hue, the second becomes the neighbouring one.
 */
function extract(img: HTMLImageElement): Palette {
  const n = 40;
  const c = document.createElement("canvas");
  c.width = n;
  c.height = n;
  const ctx = c.getContext("2d", { willReadFrequently: true });
  if (!ctx) return NEUTRAL;
  ctx.drawImage(img, 0, 0, n, n);
  const data = ctx.getImageData(0, 0, n, n).data;

  const bins = 24;
  const weight = new Array(bins).fill(0);
  const sat = new Array(bins).fill(0);
  let darkSum = 0;
  for (let i = 0; i < data.length; i += 4) {
    const [h, s, v] = rgbToHsv(data[i] / 255, data[i + 1] / 255, data[i + 2] / 255);
    darkSum += v;
    const w = s * s * v;
    const b = Math.floor(h * bins) % bins;
    weight[b] += w;
    sat[b] += s * w;
  }
  const order = weight.map((w, i) => [w, i]).sort((a, b) => b[0] - a[0]);
  const [w1, b1] = order[0];
  if (w1 < 0.5) {
    // Black and white cover: stay neutral, a little warm.
    return NEUTRAL;
  }
  const far = order.find(([w, b]) => w > w1 * 0.08 && Math.min(Math.abs(b - b1), bins - Math.abs(b - b1)) > 2);
  const h1 = (b1 + 0.5) / bins;
  const h2 = far ? (far[1] + 0.5) / bins : (h1 + 0.13) % 1;
  const s1 = Math.min(0.95, Math.max(0.55, sat[b1] / w1));
  const avgV = darkSum / (data.length / 4);
  return {
    accent: hsl(h1, s1, 0.68),
    accent2: hsl(h2, Math.max(0.5, s1 - 0.1), 0.66),
    tint: hsl(h1, 0.35, 0.06 + avgV * 0.06),
  };
}

export function usePalette(cover: string | null): Palette {
  const [palette, setPalette] = useState<Palette>(NEUTRAL);
  useEffect(() => {
    if (!cover) {
      setPalette(NEUTRAL);
      return;
    }
    let alive = true;
    const img = new Image();
    img.onload = () => alive && setPalette(extract(img));
    img.src = cover;
    return () => {
      alive = false;
    };
  }, [cover]);
  return palette;
}
