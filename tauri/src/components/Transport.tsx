import { useRef } from "react";
import { type NowPlaying, control, formatTime, seek } from "../lib/media";
import { Icon } from "./Icon";
import { StyleMenu } from "./StyleMenu";
import type { StyleSetting } from "../lib/kinetic";

/**
 * The glass pill at the bottom: source dot, controls, a mini now-playing with
 * a hairline progress (click to seek).
 */
export function Transport(props: {
  np: NowPlaying | null;
  pos: number;
  style: StyleSetting;
  onStyle: (s: StyleSetting) => void;
}) {
  const { np, pos } = props;
  const bar = useRef<HTMLDivElement>(null);
  const progress = np && np.durationMs > 0 ? Math.min(1, pos / np.durationMs) : 0;

  const onSeek = (e: React.MouseEvent) => {
    if (!np?.canSeek || !np.durationMs || !bar.current) return;
    const r = bar.current.getBoundingClientRect();
    seek(((e.clientX - r.left) / r.width) * np.durationMs);
  };

  return (
    <div className="transport glass">
      <div className={"source" + (np?.playing ? " source-live" : "")} title={np?.sourceId}>
        <span className="source-dot" />
        <span className="source-name">{np?.source ?? "—"}</span>
      </div>

      <div className="controls">
        <button className="icon-btn" disabled={!np?.canPrev} onClick={() => control("previous")} aria-label="Назад">
          <Icon kind="prev" size={20} />
        </button>
        <button className="icon-btn play-btn" disabled={!np} onClick={() => control("toggle")} aria-label="Пауза">
          <Icon kind={np?.playing ? "pause" : "play"} size={22} />
        </button>
        <button className="icon-btn" disabled={!np?.canNext} onClick={() => control("next")} aria-label="Дальше">
          <Icon kind="next" size={20} />
        </button>
      </div>

      <div className="mini">
        <div className="mini-cover">
          {np?.cover ? <img src={np.cover} alt="" /> : <Icon kind="music" size={18} />}
        </div>
        <div className="mini-text">
          <div className="mini-title">{np?.title || "Ничего не играет"}</div>
          <div className="mini-artist">{np?.artist}</div>
          <div className={"progress" + (np?.canSeek ? " progress-seekable" : "")} ref={bar} onClick={onSeek}>
            <div className="progress-fill" style={{ transform: `scaleX(${progress})` }} />
          </div>
        </div>
        <div className="mini-time">
          {np && np.durationMs > 0 ? `${formatTime(pos)} / ${formatTime(np.durationMs)}` : ""}
        </div>
      </div>

      <StyleMenu value={props.style} onChange={props.onStyle} />
    </div>
  );
}
