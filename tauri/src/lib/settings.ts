import { useCallback, useEffect, useState } from "react";
import { STYLES, type StyleSetting } from "./kinetic";

const KEY = "afterglow.lyricsStyle";
const ORDER: StyleSetting[] = ["auto", ...STYLES];

function load(): StyleSetting {
  const v = localStorage.getItem(KEY) as StyleSetting | null;
  return v && ORDER.includes(v) ? v : "auto";
}

/** The lyric animation style the user picked ("auto" by default), kept between runs. */
export function useLyricsStyle(): [StyleSetting, (s: StyleSetting) => void, () => void] {
  const [style, setStyle] = useState<StyleSetting>(load);
  useEffect(() => localStorage.setItem(KEY, style), [style]);
  const next = useCallback(() => setStyle((s) => ORDER[(ORDER.indexOf(s) + 1) % ORDER.length]), []);
  return [style, setStyle, next];
}

export const STYLE_ORDER = ORDER;
