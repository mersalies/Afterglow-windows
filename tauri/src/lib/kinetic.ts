// Letter-level lyric styles, ported from LyricStage.qml. A phrase is laid out
// letter by letter; every frame each letter's motion is computed from its entry
// (inP 0→1), exit (outP 0→1), the "pop" when its word is sung, and the beat.

export const STYLES = ["fly", "extrude", "crumble", "wave", "glitch", "neon", "bounce", "ball"] as const;
export type Style = (typeof STYLES)[number];
export type StyleSetting = Style | "auto";

export const STYLE_NAMES: Record<StyleSetting, string> = {
  fly: "Полёт",
  extrude: "Объём и взрыв",
  crumble: "Осыпание",
  wave: "Волна",
  glitch: "Глитч",
  neon: "Неон",
  bounce: "Прыжки",
  ball: "Шар",
  auto: "Авто",
};

/** "auto": a different style for every phrase, never the same twice in a row. */
export function pickStyle(setting: StyleSetting, previous: Style | null): Style {
  if (setting !== "auto") return setting;
  const others = STYLES.filter((s) => s !== previous);
  return others[Math.floor(Math.random() * others.length)];
}

// ---------------------------------------------------------------- easing

type Ease = (x: number) => number;
const linear: Ease = (x) => x;
const outCubic: Ease = (x) => 1 - (1 - x) ** 3;
const inCubic: Ease = (x) => x * x * x;
const inQuad: Ease = (x) => x * x;
const outQuad: Ease = (x) => 1 - (1 - x) * (1 - x);
const outExpo: Ease = (x) => (x >= 1 ? 1 : 1 - 2 ** (-10 * x));
const outBack: Ease = (x) => {
  const c1 = 1.70158;
  const c3 = c1 + 1;
  return 1 + c3 * (x - 1) ** 3 + c1 * (x - 1) ** 2;
};
const outBounce: Ease = (x) => {
  const n1 = 7.5625;
  const d1 = 2.75;
  if (x < 1 / d1) return n1 * x * x;
  if (x < 2 / d1) return n1 * (x -= 1.5 / d1) * x + 0.75;
  if (x < 2.5 / d1) return n1 * (x -= 2.25 / d1) * x + 0.9375;
  return n1 * (x -= 2.625 / d1) * x + 0.984375;
};

export const ENTER_MS: Record<Style, number> = { fly: 700, extrude: 420, crumble: 380, wave: 600, glitch: 320, neon: 900, bounce: 760, ball: 640 };
export const EXIT_MS: Record<Style, number> = { fly: 600, extrude: 950, crumble: 1100, wave: 650, glitch: 420, neon: 650, bounce: 620, ball: 1000 };
export const ENTER_EASE: Record<Style, Ease> = { fly: outExpo, extrude: outBack, crumble: outCubic, wave: outCubic, glitch: linear, neon: linear, bounce: outBounce, ball: outBack };
export const EXIT_EASE: Record<Style, Ease> = { fly: inCubic, extrude: outCubic, crumble: inQuad, wave: inCubic, glitch: inCubic, neon: linear, bounce: inQuad, ball: outQuad };

/** Pop when a word is sung: up in 120 ms, back down in 380 ms. */
export function popAt(msSinceLit: number): number {
  if (msSinceLit < 0 || msSinceLit > 500) return 0;
  return msSinceLit < 120 ? outQuad(msSinceLit / 120) : 1 - outCubic((msSinceLit - 120) / 380);
}

// ---------------------------------------------------------------- layout

export const TRACKING = 0.04; // em

export interface LetterPlace {
  ch: string;
  /** Word and row it belongs to. */
  wi: number;
  row: number;
  fs: number;
  x: number;
  y: number;
  width: number;
  height: number;
  index: number;
  r1: number;
  r2: number;
  r3: number;
  w1: number;
  w2: number;
}

export interface Layout {
  size: number;
  top: number;
  bottom: number;
  /** Radius of the sphere the phrase is printed on (0: none). */
  radius: number;
  halfW: number;
  halfH: number;
  letters: LetterPlace[];
  /** Line box of the display face, in em: ascent + descent. */
  lineEm: number;
}

let ctx: CanvasRenderingContext2D | null = null;
function measurer(family: string) {
  ctx ??= document.createElement("canvas").getContext("2d");
  ctx!.font = `100px ${family}`;
  return ctx!;
}

/** Same pseudo-random as the QML (stable per phrase text). */
function rnd(seed: number, text: string) {
  const s = Math.sin(seed * 12.9898 + text.length * 78.233) * 43758.5453;
  return s - Math.floor(s);
}

export function layoutPhrase(
  words: string[],
  style: Style,
  width: number,
  height: number,
  maxFont: number,
  family: string,
): Layout {
  const m = measurer(family);
  const adv = (s: string) => m.measureText(s).width / 100;
  const box = m.measureText("Hgjй");
  const asc = (box.fontBoundingBoxAscent ?? 90) / 100;
  const desc = (box.fontBoundingBoxDescent ?? 25) / 100;
  const space = adv(" ");
  const unit = words.map((w) => adv(w) + Math.max(0, Array.from(w).length - 1) * TRACKING);
  const text = words.join(" ");

  const pos: { x: number; y: number; fs: number; row: number }[] = [];
  let size = maxFont;
  let top = 0;
  let bottom = 0;
  let radius = 0;
  let halfW = 0;
  let halfH = 0;

  if (style === "ball") {
    // A narrow stack: words join a row while it stays short, and every row is
    // scaled to the same width, so short words come out huge.
    const rows: { items: number[]; chars: number; w: number; fs: number; inkTop: number; inkBottom: number }[] = [];
    words.forEach((w, i) => {
      const last = rows[rows.length - 1];
      const n = Array.from(w).length;
      if (last && last.chars + 1 + n <= 7) {
        last.items.push(i);
        last.chars += 1 + n;
        last.w += space + unit[i];
      } else rows.push({ items: [i], chars: n, w: unit[i], fs: 0, inkTop: 0, inkBottom: 0 });
    });
    const blockW = Math.min(width * 0.5, maxFont * 4.4);
    const big = maxFont * 1.7;
    for (const r of rows) {
      r.fs = Math.min(big, blockW / Math.max(0.01, r.w));
      // Stack by the ink of the letters, not the font box.
      const ink = m.measureText(r.items.map((i) => words[i]).join(" "));
      r.inkTop = -ink.actualBoundingBoxAscent / 100;
      r.inkBottom = ink.actualBoundingBoxDescent / 100;
    }
    const gapOf = (r: { fs: number }) => r.fs * 0.06;
    const stackH = () => rows.reduce((h, r, ri) => h + (r.inkBottom - r.inkTop) * r.fs + (ri ? gapOf(r) : 0), 0);
    const fit = Math.min(1, (height * 0.8) / Math.max(1, stackH()));
    for (const r of rows) r.fs = Math.max(20, r.fs * fit);
    const blockH = stackH();
    top = (height - blockH) / 2;
    let y = top;
    rows.forEach((r, ri) => {
      if (ri) y += gapOf(r);
      const itemY = y - (asc + r.inkTop) * r.fs;
      let x = (width - r.w * r.fs) / 2;
      for (const i of r.items) {
        pos[i] = { x, y: itemY, fs: r.fs, row: ri };
        x += (unit[i] + space) * r.fs;
      }
      y += (r.inkBottom - r.inkTop) * r.fs;
    });
    bottom = top + blockH;
    size = rows[0]?.fs ?? maxFont;
    halfW = Math.max(...rows.map((r) => r.w * r.fs), 1) / 2;
    halfH = blockH / 2;
  } else {
    // Rows of at most three words, as large as the widest row allows.
    const maxW = width * 0.86;
    const n = words.length;
    const rowCount = Math.max(1, Math.ceil(n / 3));
    const perRow = Math.ceil(n / rowCount);
    const rows: { items: number[]; w: number }[] = [];
    for (let k = 0; k < n; k += perRow) {
      const items: number[] = [];
      for (let i = k; i < Math.min(n, k + perRow); i++) items.push(i);
      rows.push({ items, w: items.reduce((s, i, j) => s + unit[i] + (j ? space : 0), 0) });
    }
    const widest = Math.max(...rows.map((r) => r.w), 0.01);
    size = Math.max(24, Math.min(maxFont, maxW / widest, height / (rows.length * 1.2)));
    const lineH = size * 1.14;
    top = (height - rows.length * lineH) / 2;
    rows.forEach((r, ri) => {
      let x = (width - r.w * size) / 2;
      for (const i of r.items) {
        pos[i] = { x, y: top + ri * lineH, fs: size, row: ri };
        x += (unit[i] + space) * size;
      }
    });
    bottom = top + rows.length * lineH;
    radius = Math.max((widest * size) / 2, (rows.length * lineH) / 2);
    halfW = (widest * size) / 2;
    halfH = (bottom - top) / 2;
  }

  const letters: LetterPlace[] = [];
  words.forEach((w, wi) => {
    const p = pos[wi];
    if (!p) return;
    let pre = "";
    for (const ch of Array.from(w)) {
      const index = letters.length;
      letters.push({
        ch,
        wi,
        row: p.row,
        fs: p.fs,
        x: p.x + (adv(pre) + Array.from(pre).length * TRACKING) * p.fs,
        y: p.y,
        width: adv(ch) * p.fs,
        height: (asc + desc) * p.fs,
        index,
        r1: rnd(index * 1.7 + 1, text) * 2 - 1,
        r2: rnd(index * 2.3 + 5, text) * 2 - 1,
        r3: rnd(index * 3.1 + 9, text) * 2 - 1,
        w1: rnd(wi + 1, text) * 2 - 1,
        w2: rnd(wi + 7.3, text) * 2 - 1,
      });
      pre += ch;
    }
  });
  return { size, top, bottom, radius, halfW, halfH, letters, lineEm: asc + desc };
}

// ---------------------------------------------------------------- timing

export function enterDelay(style: Style, L: LetterPlace): number {
  switch (style) {
    case "extrude": return 120 + L.index * 22;
    case "crumble": return 120 + L.index * 18;
    case "wave": return 120 + L.index * 25;
    case "glitch": return 100 + Math.abs(L.r1) * 260;
    case "neon": return 80;
    case "bounce": return 140 + L.wi * 90;
    case "ball": return 90 + L.row * 110 + L.index * 6;
    default: return 160 + L.wi * 60;
  }
}

export function leaveDelay(style: Style, L: LetterPlace): number {
  switch (style) {
    case "crumble": return Math.abs(L.r2) * 350;
    case "wave": return L.index * 14;
    case "bounce": return L.wi * 40;
    case "fly": return L.wi * 20;
    case "ball": return Math.abs(L.r2) * 140;
    default: return 0;
  }
}

// ---------------------------------------------------------------- motion

export interface Fx {
  dx: number;
  dy: number;
  sc: number;
  rot: number;
  rx: number;
  ry: number;
  op: number;
  blur: number;
}

export interface Frame {
  /** Seconds, free-running. */
  t: number;
  bass: number;
  kick: number;
  width: number;
  layout: Layout;
  sphere: boolean;
}

/** The motion of one letter for `style`. i: entry 0→1, o: exit 0→1. */
export function effect(style: Style, L: LetterPlace, i: number, o: number, pop: number, lit: boolean, f: Frame): Fx {
  const e = 1 - i;
  const { kick: k, bass: b, t, layout, width } = f;
  let dx = 0, dy = 0, sc = 1, rot = 0, rx = 0, ry = 0, op = 1, blur = 0;
  const cx = () => L.x + L.width / 2 - width / 2;
  const cy = () => L.y + L.height / 2 - (layout.top + layout.bottom) / 2;

  switch (style) {
    case "extrude": {
      sc = Math.max(0, i) * (1 + pop * 0.12);
      op = Math.min(1, i * 1.5);
      dx = L.r1 * k * 3;
      dy = L.r2 * k * 3;
      if (o > 0) {
        // Explosion: straight out from the phrase's centre, tumbling.
        const x = cx(), y = cy();
        const len = Math.max(1, Math.hypot(x, y));
        const speed = 260 + Math.abs(L.r1) * 260;
        dx += (x / len) * speed * o + L.r2 * 70 * o;
        dy += (y / len) * speed * o + 160 * o * o;
        rot = L.r3 * 540 * o;
        sc *= 1 + 0.5 * o;
        op *= 1 - o * o;
        blur = o * 0.5;
      }
      break;
    }
    case "crumble": {
      dy = -26 * e;
      op = i;
      dx = lit ? 0 : L.r1 * k * 2;
      if (o > 0) {
        dy += (480 + 320 * Math.abs(L.r1)) * o * o;
        dx += L.r2 * 50 * o;
        rot = L.r3 * 160 * o;
        op *= 1 - Math.max(0, o - 0.5) * 2;
      }
      sc = 1 + pop * 0.1;
      break;
    }
    case "wave": {
      dy = 30 * e + Math.sin(t * 3.2 + L.index * 0.55) * (3 + b * 16);
      dy -= k * (lit ? 16 : 8) * (0.6 + 0.4 * Math.abs(L.r1));
      op = i;
      blur = e * 0.6;
      sc = 1 + pop * 0.1;
      if (o > 0) {
        dy -= 70 * o;
        op *= 1 - o;
        blur += o;
      }
      break;
    }
    case "glitch": {
      dx = i < 1 ? Math.round(L.r1 * 5) * 10 * e : 0;
      dx += Math.round(L.r2 * 2) * k * 8;
      op = i > 0.15 + 0.3 * Math.abs(L.r2) ? 1 : 0.25 * i;
      if (o > 0) {
        dx += L.r1 * 240 * o;
        op *= 1 - o;
        blur = o * 0.8;
      }
      break;
    }
    case "neon": {
      if (i < 0.98) op = i > Math.abs(L.r1) * 0.85 ? (Math.sin(i * 40 + L.index) > -0.2 ? 1 : 0.2) : 0.04;
      if (o > 0) op = o < Math.abs(L.r2) * 0.8 ? 1 : Math.sin(o * 50 + L.index) > 0.3 ? 0.5 : 0.03;
      sc = 1 + pop * 0.06;
      break;
    }
    case "bounce": {
      dy = -(180 + 60 * Math.abs(L.w1)) * e - k * 6;
      sc = 1 + k * (lit ? 0.1 : 0.04) + pop * 0.08;
      op = Math.min(1, i * 3);
      if (o > 0) {
        dy += 320 * o * o;
        op *= 1 - o;
        rot = L.w1 * 20 * o;
      }
      break;
    }
    case "ball": {
      // Rolls in from the left turning over, drifts slowly, bumps on kicks. At
      // the end it bursts: the middle sinks into the ball, the rest flies off.
      const unit = L.fs;
      dx = -unit * 1.6 * e + Math.sin(t * 0.55) * unit * 0.12;
      ry = -80 * e;
      sc = Math.max(0, i) * (1 + pop * 0.08 + k * 0.05);
      op = Math.min(1, i * 2);
      if (o > 0) {
        const x = cx(), y = cy();
        const near = Math.hypot(x / Math.max(1, layout.halfW), y / Math.max(1, layout.halfH));
        if (near < 0.38) {
          dx -= x * 0.6 * o;
          dy -= y * 0.6 * o;
          sc *= 1 - 0.95 * o;
          op *= 1 - o;
          blur = o * 0.7;
        } else {
          const side = Math.sign(x) || (L.r3 > 0 ? 1 : -1);
          dx += side * (90 + 160 * Math.abs(L.r3)) * o;
          if (L.r1 > 0) dy -= (260 + 260 * Math.abs(L.r2)) * o;
          else dy += (120 + 160 * Math.abs(L.r2)) * o + 520 * o * o;
          rot = L.r3 * 280 * o;
          sc *= 1 + 0.25 * o;
          op *= 1 - o * o;
          blur = o * 0.4;
        }
      }
      break;
    }
    default: {
      // fly
      dx = L.w1 * 60 * e;
      dy = (40 + L.w2 * 30) * e;
      sc = 1.45 - 0.45 * i + pop * 0.1;
      rx = L.w2 * 55 * e;
      ry = L.w1 * 45 * e;
      op = i;
      blur = e * 1.4;
      if (o > 0) {
        dx += L.w1 * 140 * o;
        dy += -90 * o;
        sc += 0.7 * o;
        rx += -L.w2 * 35 * o;
        ry += L.w1 * 40 * o;
        op *= 1 - o;
        blur += o * 1.4;
      }
    }
  }

  // Sphere: the phrase is printed on a sphere seen from the front. Each letter
  // turns with the surface under it; outer rows narrow like a drum, the middle
  // swells a little.
  if (f.sphere && style !== "ball" && layout.radius > 0) {
    const kc = 0.7;
    const R = layout.radius;
    const px = cx();
    const py = cy();
    const lon = Math.max(-1.3, Math.min(1.3, (px * kc) / R));
    const lat = Math.max(-1.2, Math.min(1.2, (py * kc) / R));
    const front = Math.cos(lat) * Math.cos(lon);
    const swell = 1 + 0.14 * front;
    const x = (R / kc) * Math.cos(lat) * Math.sin(lon) * swell;
    const y = (R / kc) * Math.sin(lat) * swell;
    dx += x - px;
    dy += y - py;
    sc *= swell * (0.55 + 0.45 * Math.cos(lat));
    ry += lon * 57.3 * 0.75;
    rx += -lat * 57.3 * 0.75;
    op *= 0.5 + 0.5 * front;
  }
  return { dx, dy, sc, rot, rx, ry, op, blur };
}
