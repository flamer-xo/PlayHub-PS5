import { useEffect, useState } from "react";
import { PageCache } from "./page-cache";
import type { Snapshot } from "./startup";
export interface CollectionPage extends Snapshot { mediaCursor?: string; mediaMore?: boolean }
declare global {
  var __trofyCollection: {
    request(kind: string, game: string, cursor: string): boolean;
    poll(): CollectionPage | null;
  } | undefined;
}
const pages = new PageCache<CollectionPage>(2 * 1024 * 1024, 48);
const references = new Map<string, number>();
let tail: Promise<unknown> = Promise.resolve();
function load(kind: string, game: string, cursor: string, alive: () => boolean) {
  const key = `${kind}:${game}:${cursor}`;
  const cached = pages.get(key);
  if (cached) return Promise.resolve(cached);
  return pages.read(key, () => {
    const job = tail.catch(() => {}).then(() => new Promise<CollectionPage>((resolve, reject) => {
      if (!alive()) { reject(new Error("PAGE:CANCELED")); return; }
      const started = Date.now(); let sent = false;
      const poll = () => {
        if (!sent && !alive()) { reject(new Error("PAGE:CANCELED")); return; }
        try {
          if (!sent) sent = globalThis.__trofyCollection?.request(kind, game, cursor) === true;
          const value = sent ? globalThis.__trofyCollection?.poll() : null;
          if (value) {
            if (!Array.isArray(value.games) || !Array.isArray(value.trophies) || !Array.isArray(value.memories)) throw new Error("PAGE:FORMAT");
            resolve(value); return;
          }
        } catch (error) { reject(error); return; }
        if (Date.now() - started > 8000) { reject(new Error("PAGE:TIMEOUT")); return; }
        setTimeout(poll, 50);
      };
      poll();
    }));
    tail = job; return job;
  }, (value) => JSON.stringify(value).length * 2);
}
export function useCollectionPage(kind: "game" | "media" | `trophy:${string}`, game: string, cursor = "", enabled = true) {
  const key = `${kind}:${game}:${cursor}`;
  const [state, setState] = useState<{ key: string; value?: CollectionPage; error?: boolean }>({ key: "" });
  const cached = enabled ? pages.get(key) : undefined;
  useEffect(() => {
    if (!enabled || !(kind === "game" ? /^(PPSA|CUSA|CUST)\d{5}$/ : /^(PPSA|CUSA)\d{5}$/).test(game) || !globalThis.__trofyCollection) return;
    let active = true;
    references.set(key,(references.get(key)??0)+1);
    load(kind, game, cursor, () => (references.get(key)??0)>0).then(
      (value) => { if (active) setState({ key, value }); },
      () => { if (active) setState({ key, error: true }); },
    );
    return () => { active = false;const count=(references.get(key)??1)-1;if(count)references.set(key,count);else references.delete(key); };
  }, [kind, game, cursor, enabled]);
  return { value: cached ?? (state.key === key ? state.value : undefined), error: state.key === key && state.error };
}
