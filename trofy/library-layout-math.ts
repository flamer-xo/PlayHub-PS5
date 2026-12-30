import { getLibraryLayout, type LibraryLayoutId } from "./ui-config.ts";

export function libraryIndex(index:number,total:number):number {
  if (!Number.isFinite(index) || !Number.isFinite(total)) return 0;
  return Math.max(0, Math.min(Math.trunc(index), Math.trunc(total) - 1));
}

export interface LibraryWindow {
  start: number;
  end: number;
  count: number;
}

/**
 * Computes the deterministic visible slice [start, end) for any of the 11
 * Library layouts across 0, 1, 34, or 500+ games without mounting hidden cards.
 */
export function computeLibraryWindow(
  layoutId: LibraryLayoutId,
  index: number,
  total: number,
): LibraryWindow {
  total = Number.isFinite(total) ? Math.trunc(total) : 0;
  if (total <= 0) return { start: 0, end: 0, count: 0 };
  const cfg = getLibraryLayout(layoutId);
  const pos = libraryIndex(index,total);
  if (layoutId === "cover_flow") {
    const start = Math.max(0, Math.min(pos - 3, Math.max(0, total - 7)));
    const end = Math.min(total, start + 7);
    return { start, end, count: end - start };
  }
  if (cfg.navMode === "horizontal" || cfg.navMode === "vertical") {
    const half = Math.floor(cfg.visibleCount / 2);
    const start = Math.max(0, Math.min(pos - half, Math.max(0, total - cfg.visibleCount)));
    const end = Math.min(total, start + cfg.visibleCount);
    return { start, end, count: end - start };
  }
  if (cfg.navMode === "bento") {
    const page = Math.floor(pos / cfg.visibleCount);
    const start = page * cfg.visibleCount;
    const end = Math.min(total, start + cfg.visibleCount);
    return { start, end, count: end - start };
  }
  if (layoutId === "classic_grid") {
    const start = Math.max(0, Math.floor(pos / 4) - 1) * 4;
    const end = Math.min(total, start + cfg.visibleCount);
    return { start, end, count: end - start };
  }
  const page = Math.floor(pos / cfg.visibleCount);
  const start = page * cfg.visibleCount;
  const end = Math.min(total, start + cfg.visibleCount);
  return { start, end, count: end - start };
}

/**
 * Pure 1:1 snapped D-pad & L2/R2 navigation resolver for all 11 Library layouts.
 * Returns null when moving upward past the top row (caller focuses filter bar),
 * or the next clamped game index.
 */
export function resolveLibraryMove(
  layoutId: LibraryLayoutId,
  index: number,
  total: number,
  action: "left" | "right" | "up" | "down" | "l2" | "r2",
): number | null {
  total = Number.isFinite(total) ? Math.trunc(total) : 0;
  if (total <= 0) return null;
  const cfg = getLibraryLayout(layoutId);
  const pos = libraryIndex(index,total);
  if (action === "l2") return Math.max(0, pos - cfg.pageStride);
  if (action === "r2") return Math.min(total - 1, pos + cfg.pageStride);

  if (cfg.navMode === "horizontal") {
    if (action === "right") return Math.min(total - 1, pos + 1);
    if (action === "left") return Math.max(0, pos - 1);
    if (action === "up") return null;
    return pos;
  }
  if (cfg.navMode === "vertical") {
    if (action === "down") return Math.min(total - 1, pos + 1);
    if (action === "up") return pos > 0 ? pos - 1 : null;
    return pos;
  }
  if (cfg.navMode === "bento") {
    const pageStart = Math.floor(pos / cfg.visibleCount) * cfg.visibleCount;
    const rel = pos - pageStart;
    const pageLen = Math.min(cfg.visibleCount, total - pageStart);
    if (action === "right") {
      if (rel === 0) return pageLen > 1 ? pageStart + 1 : pos;
      if (rel === 3 || rel === 6) return pageStart + cfg.visibleCount < total ? Math.min(total - 1, pageStart + cfg.visibleCount) : pos;
      return rel + 1 < pageLen ? pageStart + rel + 1 : pos;
    }
    if (action === "left") {
      if (rel === 0) return pageStart > 0 ? Math.max(0, pageStart - cfg.visibleCount) : pos;
      if (rel === 1 || rel === 4) return pageStart;
      return pageStart + rel - 1;
    }
    if (action === "down") {
      if (rel >= 1 && rel <= 3 && rel + 3 < pageLen) return pageStart + rel + 3;
      if (rel === 0 || rel >= 4) {
        return pageStart + cfg.visibleCount < total ? Math.min(total - 1, pageStart + cfg.visibleCount) : pos;
      }
      return pos;
    }
    if (action === "up") {
      if (rel >= 4) return pageStart + rel - 3;
      return null;
    }
    return pos;
  }

  // Standard rectangular grid (also handles single-row steam_poster shelf with ±cols jumps).
  const cols = cfg.cols;
  if (action === "right") return pos + 1 < total && pos % cols < cols - 1 ? pos + 1 : pos;
  if (action === "left") return pos % cols > 0 ? pos - 1 : pos;
  if (action === "down") {
    const nextRow = Math.floor(pos / cols) + 1;
    const maxRow = Math.floor((total - 1) / cols);
    return nextRow <= maxRow ? Math.min(total - 1, pos + cols) : pos;
  }
  // up
  return pos >= cols ? pos - cols : null;
}
