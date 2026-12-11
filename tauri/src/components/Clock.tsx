import { useEffect, useState } from "react";

const DATE = new Intl.DateTimeFormat("ru-RU", { weekday: "long", day: "numeric", month: "long" });

/** Date, then the tall condensed clock; tilted towards the stage. */
export function Clock() {
  const [now, setNow] = useState(() => new Date());
  useEffect(() => {
    const t = setInterval(() => setNow(new Date()), 1000);
    return () => clearInterval(t);
  }, []);
  const hh = String(now.getHours()).padStart(2, "0");
  const mm = String(now.getMinutes()).padStart(2, "0");
  return (
    <div className="clock">
      <div className="clock-date">{DATE.format(now)}</div>
      <div className="clock-time">
        {hh}
        <span className="clock-colon">:</span>
        {mm}
      </div>
    </div>
  );
}
