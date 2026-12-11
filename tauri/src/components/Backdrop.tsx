import { useEffect, useState } from "react";
import type { Palette } from "../lib/palette";

/**
 * The field behind everything, bottom to top: the blurred cover as the light
 * source, the sharp cover drifting slowly (when there is no clip), the music
 * video (`children`, when found), then the cover's tint: lighter over the
 * video. Covers crossfade on a track change.
 */
export function Backdrop({
  cover,
  palette,
  clipShowing,
  children,
}: {
  cover: string | null;
  palette: Palette;
  clipShowing: boolean;
  children?: React.ReactNode;
}) {
  // Keep the previous cover a moment so the new one can fade in over it.
  const [layers, setLayers] = useState<{ src: string; id: number }[]>([]);
  useEffect(() => {
    if (!cover) {
      setLayers([]);
      return;
    }
    setLayers((l) => [...l.slice(-1), { src: cover, id: Date.now() }]);
  }, [cover]);

  return (
    <div
      className={"backdrop" + (clipShowing ? " backdrop-clip" : "")}
      style={{ "--tint": palette.tint } as React.CSSProperties}
    >
      {layers.map((l) => (
        <div key={l.id} className="backdrop-layer">
          <div className="backdrop-blur" style={{ backgroundImage: `url("${l.src}")` }} />
          <div className="backdrop-sharp" style={{ backgroundImage: `url("${l.src}")` }} />
        </div>
      ))}
      <div className="backdrop-video">{children}</div>
      <div className="backdrop-tint" />
    </div>
  );
}
