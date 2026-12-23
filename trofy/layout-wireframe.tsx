import { View } from "@ps5-react/core";
import type { Colors } from "./ui";
import type { UiLayoutId } from "./ui-config";

// Pure-View miniature wireframe preview diagrams for all 10 gaming UI layouts.
// Zero image assets, zero texture allocations, instant render on PS5 QuickJS.
export function LayoutWireframe({
  id,
  p,
  active = false,
  width = 148,
  height = 70,
}: {
  id: UiLayoutId;
  p: Colors;
  active?: boolean;
  width?: number;
  height?: number;
}) {
  const hi = active ? p.onAccent : p.accent;
  const blk = active ? "#FFFFFF55" : p.line;
  const dim = active ? "#FFFFFF30" : p.soft;
  const r = 2;

  const box = (x: number, y: number, w: number, h: number, color = blk, key?: string) => (
    <View
      key={key}
      style={{
        position: "absolute",
        left: Math.round(x * width),
        top: Math.round(y * height),
        width: Math.max(2, Math.round(w * width)),
        height: Math.max(2, Math.round(h * height)),
        backgroundColor: color,
        borderRadius: r,
      }}
    />
  );

  return (
    <View
      style={{
        position: "relative",
        width,
        height,
        borderRadius: 5,
        backgroundColor: active ? "#00000038" : p.bg,
        borderWidth: 1,
        borderColor: active ? "#FFFFFF66" : p.line,
        overflow: "hidden",
      }}
    >
      {id === "classic" && (
        <>
          {box(0.04, 0.08, 0.34, 0.62, hi, "h")}
          {box(0.42, 0.08, 0.54, 0.14, dim, "m")}
          {box(0.42, 0.28, 0.32, 0.42, blk, "t")}
          {box(0.77, 0.28, 0.19, 0.42, dim, "s")}
          {box(0.04, 0.76, 0.92, 0.17, blk, "b")}
        </>
      )}
      {id === "horizon" && (
        <>
          {box(0.06, 0.24, 0.14, 0.34, dim, "1")}
          {box(0.23, 0.16, 0.20, 0.48, hi, "2")}
          {box(0.46, 0.24, 0.14, 0.34, blk, "3")}
          {box(0.63, 0.24, 0.14, 0.34, dim, "4")}
          {box(0.80, 0.24, 0.14, 0.34, dim, "5")}
          {box(0.06, 0.72, 0.88, 0.18, blk, "bar")}
        </>
      )}
      {id === "switch" && (
        <>
          {box(0.05, 0.12, 0.36, 0.10, blk, "t")}
          {box(0.05, 0.30, 0.20, 0.44, hi, "1")}
          {box(0.28, 0.30, 0.20, 0.44, blk, "2")}
          {box(0.51, 0.30, 0.20, 0.44, dim, "3")}
          {box(0.74, 0.30, 0.20, 0.44, dim, "4")}
          {box(0.05, 0.82, 0.90, 0.08, dim, "f")}
        </>
      )}
      {id === "steamdeck" && (
        <>
          {box(0.04, 0.08, 0.92, 0.28, hi, "hero")}
          {[0, 1, 2, 3, 4].map(c => box(0.04 + c * 0.19, 0.44, 0.16, 0.40, blk, `c${c}`))}
          {[0, 1, 2, 3, 4].map(c => box(0.04 + c * 0.19, 0.86, 0.16, 0.06, hi, `b${c}`))}
        </>
      )}
      {id === "xmb_split" && (
        <>
          {[0, 1, 2, 3, 4].map(rIdx =>
            box(0.04, 0.10 + rIdx * 0.17, 0.36, 0.12, rIdx === 0 ? hi : blk, `l${rIdx}`),
          )}
          {box(0.45, 0.10, 0.51, 0.52, dim, "sp")}
          {box(0.45, 0.67, 0.51, 0.10, hi, "sb")}
          {box(0.45, 0.82, 0.51, 0.10, blk, "st")}
        </>
      )}
      {id === "bento" && (
        <>
          {box(0.04, 0.08, 0.48, 0.46, hi, "h")}
          {box(0.55, 0.08, 0.19, 0.21, blk, "s1")}
          {box(0.77, 0.08, 0.19, 0.21, dim, "s2")}
          {box(0.55, 0.33, 0.19, 0.21, dim, "s3")}
          {box(0.77, 0.33, 0.19, 0.21, blk, "s4")}
          {[0, 1, 2, 3, 4].map(c =>
            box(0.04 + c * 0.19, 0.61, 0.16, 0.31, blk, `b${c}`),
          )}
        </>
      )}
      {id === "cinema" && (
        <>
          {box(0.04, 0.08, 0.92, 0.42, hi, "banner")}
          {[0, 1, 2].map(c => box(0.04 + c * 0.315, 0.57, 0.29, 0.26, blk, `w${c}`))}
          {[0, 1, 2].map(c => box(0.04 + c * 0.315, 0.86, 0.20, 0.07, dim, `t${c}`))}
        </>
      )}
      {id === "trophy_hunter" && (
        <>
          {box(0.04, 0.08, 0.58, 0.34, hi, "h")}
          {box(0.65, 0.08, 0.31, 0.34, blk, "cab")}
          {[0, 1, 2, 3].map(c => box(0.04 + c * 0.235, 0.50, 0.21, 0.32, blk, `p${c}`))}
          {[0, 1, 2, 3].map(c => box(0.04 + c * 0.235, 0.85, 0.21, 0.07, hi, `pb${c}`))}
        </>
      )}
      {id === "collectors_wall" && (
        <>
          {[0, 1, 2].map(row =>
            [0, 1, 2, 3, 4, 5].map(col =>
              box(
                0.03 + col * 0.16,
                0.08 + row * 0.24,
                0.14,
                0.20,
                row === 0 && col === 1 ? hi : blk,
                `g${row}${col}`,
              ),
            ),
          )}
          {box(0.03, 0.82, 0.94, 0.12, dim, "hud")}
        </>
      )}
      {id === "compact_list" && (
        <>
          {[0, 1, 2, 3, 4].map(row => box(0.04, 0.10 + row * 0.17, 0.08, 0.11, row === 0 ? hi : blk, `a${row}`))}
          {[0, 1, 2, 3, 4].map(row => box(0.14, 0.12 + row * 0.17, 0.36, 0.07, row === 0 ? hi : blk, `t${row}`))}
          {[0, 1, 2, 3, 4].map(row => box(0.54, 0.12 + row * 0.17, 0.26, 0.07, dim, `b${row}`))}
          {[0, 1, 2, 3, 4].map(row => box(0.84, 0.12 + row * 0.17, 0.12, 0.07, row === 0 ? hi : dim, `p${row}`))}
        </>
      )}
    </View>
  );
}
