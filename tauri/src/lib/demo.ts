// A made-up track for working on the UI in a plain browser (`npm run dev`),
// where there is no Tauri core to ask.
import { isTauri } from "@tauri-apps/api/core";
import type { NowPlaying } from "./media";
import type { Lyrics } from "./lyrics";

export const inBrowser = !isTauri();

const COVER =
  "data:image/svg+xml;utf8," +
  encodeURIComponent(
    `<svg xmlns="http://www.w3.org/2000/svg" width="300" height="300">
      <defs><radialGradient id="g" cx="30%" cy="30%" r="80%">
        <stop offset="0" stop-color="#ff8a5c"/><stop offset=".5" stop-color="#b3306b"/><stop offset="1" stop-color="#2a1747"/>
      </radialGradient></defs>
      <rect width="300" height="300" fill="url(#g)"/>
      <circle cx="210" cy="200" r="60" fill="#ffd27a" opacity=".55"/>
    </svg>`,
  );

const started = Date.now();

export function demoNowPlaying(): NowPlaying {
  return {
    source: "Демо",
    sourceId: "demo",
    title: "Ночная комната",
    artist: "Afterglow",
    album: "Демо",
    durationMs: 60_000,
    positionMs: (Date.now() - started) % 60_000,
    sampledAt: Date.now(),
    playing: true,
    cover: COVER,
    canSeek: false,
    canNext: false,
    canPrev: false,
  };
}

const LINES = [
  "Свет от пластинки",
  "ложится на стекло",
  "в комнате ночью",
  "только этот цвет",
  "и музыка",
  "держит до утра",
  "Свет от пластинки",
  "ложится на стекло",
];

export const demoLyrics: Lyrics = {
  synced: true,
  source: "demo",
  lines: LINES.map((text, i) => ({ timeMs: 2000 + i * 6500, text })),
};
