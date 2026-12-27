import { useEffect, useState } from "react";
import { PageCache } from "./page-cache";
import type { Snapshot } from "./startup";
export interface CollectionPage extends Snapshot { mediaCursor?: string; mediaMore?: boolean }
declare global {
  var __trofyCollection: {
    request(kind: string, game: string, cursor: string): boolean;
    poll(): CollectionPage | null;
    cancel?(kind?: string, game?: string, cursor?: string): void;
  } | undefined;
}
const pages = new PageCache<CollectionPage>(2 * 1024 * 1024, 48);
const references = new Map<string, number>();
let tail: Promise<unknown> = Promise.resolve();
function estimatePageBytes(value: CollectionPage): number {
  let bytes = 128;
  for (const g of value.games) bytes += 256 + (g.title?.length ?? 0) * 2 + (g.description?.length ?? 0) * 2;
  for (const t of value.trophies) bytes += 160 + (t.title?.length ?? 0) * 2 + (t.description?.length ?? 0) * 2;
  for (const m of value.memories) bytes += 160 + (m.id?.length ?? 0) * 2 + (m.title?.length ?? 0) * 2;
  return bytes;
}
export function hasCollectionPage(kind: "game" | "media" | `trophy:${string}`, game: string, cursor = "") {
  return pages.get(`${kind}:${game}:${cursor}`) !== undefined;
}
export function peekCollectionPage(kind: "game" | "media" | `trophy:${string}`, game: string, cursor = "") {
  return pages.get(`${kind}:${game}:${cursor}`);
}
export function invalidateCollectionCache(gameId?: string) {
  if (!gameId) { pages.clear(); return; }
  pages.deletePrefix(`media:${gameId}:`);
  pages.deletePrefix(`game:${gameId}:`);
}
function load(kind: string, game: string, cursor: string, alive: () => boolean) {
  const key = `${kind}:${game}:${cursor}`;
  const cached = pages.get(key);
  if (cached) return Promise.resolve(cached);
  return pages.read(key, () => {
    const job = tail.catch(() => {}).then(() => new Promise<CollectionPage>((resolve, reject) => {
      if (!alive()) { reject(new Error("PAGE:CANCELED")); return; }
      const started = Date.now(); let sent = false;
      const poll = () => {
        if (!alive()) {
          if (sent) { try { globalThis.__trofyCollection?.cancel?.(kind, game, cursor); } catch {} }
          reject(new Error("PAGE:CANCELED"));
          return;
        }
        try {
          if (!sent) sent = globalThis.__trofyCollection?.request(kind, game, cursor) === true;
          const value = sent ? globalThis.__trofyCollection?.poll() : null;
          if (value) {
            if (!Array.isArray(value.games) || !Array.isArray(value.trophies) || !Array.isArray(value.memories)) throw new Error("PAGE:FORMAT");
            resolve(value); return;
          }
        } catch (error) { reject(error); return; }
        if (Date.now() - started > 8000) {
          if (sent) { try { globalThis.__trofyCollection?.cancel?.(kind, game, cursor); } catch {} }
          reject(new Error("PAGE:TIMEOUT"));
          return;
        }
        setTimeout(poll, sent ? 35 : 25);
      };
      poll();
    }));
    tail = job; return job;
  }, estimatePageBytes);
}
export function useCollectionPage(kind: "game" | "media" | `trophy:${string}`, game: string, cursor = "", enabled = true) {
  const key = `${kind}:${game}:${cursor}`;
  const [state, setState] = useState<{ key: string; value?: CollectionPage; error?: boolean }>({ key: "" });
  const cached = enabled ? pages.get(key) : undefined;
  useEffect(() => {
    if (!enabled || !/^(PPSA|CUSA|CUST)\d{5}$/.test(game) || !globalThis.__trofyCollection) return;
    if (pages.get(key)) return;
    let active = true;
    references.set(key,(references.get(key)??0)+1);
    load(kind, game, cursor, () => (references.get(key)??0)>0).then(
      (value) => { if (active) setState({ key, value }); },
      (error) => { if (active && String(error?.message ?? "") !== "PAGE:CANCELED") setState({ key, error: true }); },
    );
    return () => {
      active = false;
      const count=(references.get(key)??1)-1;
      if(count)references.set(key,count);
      else {
        references.delete(key);
        try { globalThis.__trofyCollection?.cancel?.(kind, game, cursor); } catch {}
      }
    };
  }, [kind, game, cursor, enabled]);
  return { value: cached ?? (state.key === key ? state.value : undefined), error: state.key === key && state.error };
}
