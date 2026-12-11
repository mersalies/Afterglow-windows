import { useEffect, useRef, useState } from "react";
import { STYLE_NAMES, type StyleSetting } from "../lib/kinetic";
import { STYLE_ORDER } from "../lib/settings";
import { Icon } from "./Icon";

/** "Aa" in the transport bar: the lyric animation style. Opens inside the window, above the bar. */
export function StyleMenu({ value, onChange }: { value: StyleSetting; onChange: (s: StyleSetting) => void }) {
  const [open, setOpen] = useState(false);
  const box = useRef<HTMLDivElement>(null);

  useEffect(() => {
    if (!open) return;
    const close = (e: MouseEvent) => {
      if (!box.current?.contains(e.target as Node)) setOpen(false);
    };
    const esc = (e: KeyboardEvent) => e.key === "Escape" && setOpen(false);
    window.addEventListener("mousedown", close);
    window.addEventListener("keydown", esc);
    return () => {
      window.removeEventListener("mousedown", close);
      window.removeEventListener("keydown", esc);
    };
  }, [open]);

  return (
    <div className="style-menu" ref={box}>
      <button
        className={"icon-btn" + (open ? " icon-btn-on" : "")}
        onClick={() => setOpen((o) => !o)}
        aria-label="Анимация текста"
        title={`Анимация текста: ${STYLE_NAMES[value]} (S)`}
      >
        <Icon kind="style" size={20} />
      </button>
      {open && (
        <div className="menu glass" role="menu">
          <div className="menu-heading">Анимация текста</div>
          {STYLE_ORDER.map((s) => (
            <button
              key={s}
              role="menuitemradio"
              aria-checked={s === value}
              className={"menu-item" + (s === value ? " menu-item-on" : "")}
              onClick={() => {
                onChange(s);
                setOpen(false);
              }}
            >
              <span>{STYLE_NAMES[s]}</span>
              {s === value && <Icon kind="check" size={16} />}
            </button>
          ))}
        </div>
      )}
    </div>
  );
}
