import { useEffect, useState } from "react";
import { getCurrentWindow } from "@tauri-apps/api/window";
import { inBrowser } from "../lib/demo";
import { Icon } from "./Icon";

// Looked up on use: outside Tauri (demo in a browser) there is no window to ask.
const win = () => getCurrentWindow();

/** Whether the window is maximised, kept current as it is resized. */
function useMaximized() {
  const [maximized, setMaximized] = useState(false);
  useEffect(() => {
    if (inBrowser) return;
    const w = win();
    const check = () => w.isMaximized().then(setMaximized).catch(() => {});
    check();
    const off = w.onResized(check);
    return () => void off.then((f) => f());
  }, []);
  return maximized;
}

/** F11: full screen on and off (over the taskbar, unlike maximise). */
function useFullscreenKey() {
  useEffect(() => {
    if (inBrowser) return;
    const onKey = async (e: KeyboardEvent) => {
      if (e.key !== "F11") return;
      e.preventDefault();
      const w = win();
      await w.setFullscreen(!(await w.isFullscreen()));
    };
    window.addEventListener("keydown", onKey);
    return () => window.removeEventListener("keydown", onKey);
  }, []);
}

/**
 * Drag strip along the top; window buttons show on hover. Double-clicking the
 * strip maximises: Tauri's drag region does that by itself, so no handler here
 * (a second one would toggle it straight back).
 */
export function TitleBar() {
  const maximized = useMaximized();
  useFullscreenKey();
  if (inBrowser) return null;
  return (
    <div className="titlebar" data-tauri-drag-region>
      <div className="titlebar-buttons">
        <button className="win-btn" onClick={() => win().minimize()} aria-label="Свернуть">
          <Icon kind="minimize" size={14} />
        </button>
        <button
          className="win-btn"
          onClick={() => win().toggleMaximize()}
          aria-label={maximized ? "Восстановить" : "Развернуть"}
        >
          <Icon kind={maximized ? "restore" : "maximize"} size={14} />
        </button>
        <button className="win-btn win-close" onClick={() => win().close()} aria-label="Закрыть">
          <Icon kind="close" size={14} />
        </button>
      </div>
    </div>
  );
}
