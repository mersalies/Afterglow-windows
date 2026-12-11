import type { Clip } from "../lib/clip";
import { Icon } from "./Icon";

/**
 * Small glass chip in the top-right corner: what is on the backdrop, and
 * buttons for "another clip", "no clip for this track" and clips on/off.
 * Shows while the pointer is over the window or a clip is being looked up.
 */
export function ClipChip({
  clip,
  enabled,
  onToggle,
  hovered,
  hasTrack,
}: {
  clip: Clip;
  enabled: boolean;
  onToggle: () => void;
  hovered: boolean;
  hasTrack: boolean;
}) {
  const busy = enabled && (clip.status === "searching" || clip.status === "loading");
  const label = !enabled
    ? "Клипы выключены"
    : clip.status === "searching"
      ? "Ищу клип…"
      : clip.status === "loading"
        ? "Загружаю клип…"
        : clip.status === "ready"
          ? clip.title
          : clip.status === "none"
            ? clip.error
              ? "Клип не загрузился, на фоне обложка"
              : "Клипа нет, на фоне обложка"
            : "";
  const shown = hasTrack && label !== "" && (hovered || busy);

  return (
    <div className={"clip-chip glass" + (shown ? " clip-chip-shown" : "")} title={clip.error || undefined}>
      <span className={"clip-chip-icon" + (busy ? " spinning" : "")}>
        <Icon kind="film" size={18} />
      </span>
      <span className="clip-chip-label">{label}</span>
      {enabled && (
        <button className="icon-btn small" onClick={clip.next} title="Другой клип" aria-label="Другой клип">
          <Icon kind="refresh" size={18} />
        </button>
      )}
      {enabled && clip.status === "ready" && (
        <button className="icon-btn small" onClick={clip.hide} title="Без клипа для этого трека" aria-label="Без клипа для этого трека">
          <Icon kind="close" size={18} />
        </button>
      )}
      <button
        className={"icon-btn small" + (enabled ? " icon-btn-on" : "")}
        onClick={onToggle}
        title={enabled ? "Выключить клипы (C)" : "Включить клипы (C)"}
        aria-label={enabled ? "Выключить клипы" : "Включить клипы"}
      >
        <Icon kind="film" size={18} />
      </button>
    </div>
  );
}
