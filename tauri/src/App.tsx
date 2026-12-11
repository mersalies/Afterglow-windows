import { useCallback, useEffect, useState } from "react";
import { positionAt, useNowPlaying, usePosition } from "./lib/media";
import { useLyrics } from "./lib/lyrics";
import { usePalette } from "./lib/palette";
import { useLyricsStyle } from "./lib/settings";
import { useClip, useClipsEnabled } from "./lib/clip";
import { Backdrop } from "./components/Backdrop";
import { ClipChip } from "./components/ClipChip";
import { Clock } from "./components/Clock";
import { Spectrum } from "./components/Spectrum";
import { Stage } from "./components/Stage";
import { Transport } from "./components/Transport";
import { TitleBar } from "./components/TitleBar";
import { VideoBackdrop } from "./components/VideoBackdrop";

export default function App() {
  const np = useNowPlaying();
  const pos = usePosition(np);
  const clock = useCallback(() => positionAt(np), [np]);
  const lyrics = useLyrics(np);
  const palette = usePalette(np?.cover ?? null);
  const [style, setStyle, nextStyle] = useLyricsStyle();
  const [clipsOn, toggleClips] = useClipsEnabled();
  const clip = useClip(np, clipsOn);
  const [clipShowing, setClipShowing] = useState(false);
  const [hovered, setHovered] = useState(false);

  // Keys by position, so they work in any layout: S next lyric style, C clips on/off.
  useEffect(() => {
    const onKey = (e: KeyboardEvent) => {
      if (e.ctrlKey || e.altKey || e.metaKey || e.target instanceof HTMLInputElement) return;
      if (e.code === "KeyS") nextStyle();
      else if (e.code === "KeyC") toggleClips();
    };
    window.addEventListener("keydown", onKey);
    return () => window.removeEventListener("keydown", onKey);
  }, [nextStyle, toggleClips]);

  const showClip = clipsOn && clip.status === "ready";

  return (
    <div
      className="app"
      onMouseEnter={() => setHovered(true)}
      onMouseLeave={() => setHovered(false)}
      style={
        {
          "--accent": palette.accent,
          "--accent2": palette.accent2,
          "--tint": palette.tint,
        } as React.CSSProperties
      }
    >
      <Backdrop cover={np?.cover ?? null} palette={palette} clipShowing={showClip && clipShowing}>
        {showClip && <VideoBackdrop clip={clip} np={np} onShowing={setClipShowing} />}
      </Backdrop>
      <Spectrum visible={!!np} />
      <TitleBar />
      <ClipChip clip={clip} enabled={clipsOn} onToggle={toggleClips} hovered={hovered} hasTrack={!!np} />
      <aside className="side">
        <Clock />
      </aside>
      <main className="stage-area">
        <Stage np={np} lyrics={lyrics} pos={pos} clock={clock} styleSetting={style} sphere />
      </main>
      <footer className="bottom">
        <Transport np={np} pos={pos} style={style} onStyle={setStyle} />
      </footer>
    </div>
  );
}
