import { useEffect, useRef } from "react";
import { type NowPlaying, positionAt } from "../lib/media";
import type { Clip } from "../lib/clip";

/**
 * The track's music video, muted and cropped to fill the window. Follows the
 * player: plays and pauses with it and is nudged back when it drifts more than
 * 1.5 s from the track position. Clips that cannot follow the track just loop.
 * Fades in once frames arrive.
 */
export function VideoBackdrop({
  clip,
  np,
  onShowing,
}: {
  clip: Clip;
  np: NowPlaying | null;
  onShowing: (showing: boolean) => void;
}) {
  const video = useRef<HTMLVideoElement>(null);
  const live = useRef({ clip, np });
  live.current = { clip, np };

  const follow = (force: boolean) => {
    const v = video.current;
    const { clip, np } = live.current;
    if (!v || !clip.url || !np) return;
    if (np.playing) {
      if (v.paused) v.play().catch(() => {});
    } else if (!v.paused) {
      v.pause();
    }
    if (clip.synced && v.readyState >= 1) {
      const target = positionAt(np) / 1000;
      if (target < v.duration && (force || Math.abs(v.currentTime - target) > 1.5)) v.currentTime = target;
    }
  };

  // Play, pause and seeks of the player; a check every second for drift.
  useEffect(() => follow(false), [np]); // eslint-disable-line react-hooks/exhaustive-deps
  useEffect(() => {
    if (!clip.url) {
      onShowing(false);
      return;
    }
    const t = setInterval(() => follow(false), 1000);
    return () => clearInterval(t);
  }, [clip.url]); // eslint-disable-line react-hooks/exhaustive-deps

  const update = () => {
    const v = video.current;
    const np = live.current.np;
    onShowing(!!v && v.currentTime > 0.3 && (!v.paused || !np?.playing));
  };

  if (!clip.url) return null;
  return (
    <div className="video-backdrop">
      <video
        key={clip.url}
        ref={video}
        src={clip.url}
        muted
        playsInline
        loop={!clip.synced}
        preload="auto"
        onLoadedMetadata={() => follow(true)}
        onTimeUpdate={update}
        onPause={update}
        onError={() => {
          console.warn("Afterglow clip:", video.current?.error?.message);
          onShowing(false);
        }}
      />
      {/* Keeps text readable over bright footage. */}
      <div className="video-shade" />
    </div>
  );
}
