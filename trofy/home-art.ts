import { useOriginalArtState } from "./original-art";
import { art } from "./art";
import type { Game } from "./model";

export interface HomeArt { source?: string; pending: boolean; wallpaper: boolean;width?:number;height?:number }
// Owned by App, not by the page that unmounts when a photo is opened.
// Keeps exactly one hero referenced. Other images remain in the bounded LRU.
export function useHomeArt(game?: Game): HomeArt {
  const key = game?.id ?? "";
  const native = /^(PPSA|CUSA|CUST)\d{5}$/.test(key);
  const background = useOriginalArtState("background", key, native && (!game?.custom || game.hasBackground !== false));
  const cover = useOriginalArtState("cover", key, native && !background.pending && !background.source);
  const bundled = art[`${key}_hero` as keyof typeof art];
  return {
    source: background.source ?? bundled ?? (!background.pending ? cover.source ?? game?.cover : undefined),
    pending: !!(background.pending || cover.pending),
    wallpaper: !!(background.source || bundled),
    width:background.source?background.width:bundled?800:cover.width,
    height:background.source?background.height:bundled?450:cover.height,
  };
}
