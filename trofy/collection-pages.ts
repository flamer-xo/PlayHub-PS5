import { useEffect, useState } from "react";
import { PageCache } from "./page-cache";
import type { Memory } from "./model";
import type { Snapshot } from "./startup";
export interface CollectionPage extends Snapshot { mediaCursor?: string; mediaMore?: boolean }
export interface MediaIndexEntry {
  total: number;
  photos: number;
  videos: number;
  memories: Memory[];
  mediaMore: boolean;
}
interface MediaIndexPayload {
  indexed?: boolean;
  partial?: boolean;
  allProfiles?: boolean;
  customRev?: string;
  mediaIndex?: Record<string, Partial<MediaIndexEntry>>;
}
declare global {
  var __trofyCollection: {
    request(kind: string, game: string, cursor: string): boolean;
    poll(): CollectionPage | null;
    cancel?(kind?: string, game?: string, cursor?: string): void;
    indexAllMedia?(): boolean;
    pollMediaIndex?(): MediaIndexPayload | null;
  } | undefined;
}
const pages = new PageCache<CollectionPage>(2 * 1024 * 1024, 48);
const references = new Map<string, number>();
let tail: Promise<unknown> = Promise.resolve();

const MEDIA_INDEX_BYTE_LIMIT = Math.floor(1.5 * 1024 * 1024);
const mediaIndex = new Map<string, MediaIndexEntry>();
let mediaIndexBytes = 0;
let mediaIndexReady = false;
let mediaIndexPartial = false;
let mediaIndexStarted = false;
let mediaIndexTimer: ReturnType<typeof setTimeout> | undefined;
let mediaIndexVersion = 0;
let contextInitialized = false;
let lastAllProfiles: boolean | undefined;
let lastCustomSig = "";
const mediaIndexListeners = new Set<() => void>();
function notifyMediaIndex() {
  mediaIndexVersion++;
  for (const listener of mediaIndexListeners) listener();
}
function estimateMemoriesBytes(memories: Memory[]): number {
  let bytes = 64;
  for (const m of memories) bytes += 140 + (m.id?.length ?? 0) * 2 + (m.title?.length ?? 0) * 2;
  return bytes;
}
function applyMediaIndex(payload: MediaIndexPayload) {
  if (!payload.indexed || !payload.mediaIndex || typeof payload.mediaIndex !== "object") {
    return;
  }
  mediaIndex.clear();
  mediaIndexBytes = 0;
  const map = payload.mediaIndex;
  for (const [gameId, raw] of Object.entries(map)) {
    if (!/^(PPSA|CUSA|CUST)\d{5}$/.test(gameId) || !raw || typeof raw !== "object") continue;
    const list = Array.isArray(raw.memories) ? raw.memories : [];
    const total = typeof raw.total === "number" ? raw.total : list.length;
    const photos = typeof raw.photos === "number" ? raw.photos : list.filter(m => m.kind !== "video").length;
    const videos = typeof raw.videos === "number" ? raw.videos : list.filter(m => m.kind === "video").length;
    const cost = estimateMemoriesBytes(list);
    const keepList = mediaIndexBytes + cost <= MEDIA_INDEX_BYTE_LIMIT;
    if (keepList) mediaIndexBytes += cost;
    const memories = keepList ? list : [];
    const mediaMore = Boolean(raw.mediaMore) || memories.length < total;
    mediaIndex.set(gameId, { total, photos, videos, memories, mediaMore });
  }
  mediaIndexPartial = payload.partial === true;
  if (typeof payload.allProfiles === "boolean" && lastAllProfiles !== undefined && payload.allProfiles !== lastAllProfiles) {
    // Native read preferences from disk that no longer match current UI state;
    // do not cache stale profile-filtered results.
    mediaIndex.clear();
    mediaIndexBytes = 0;
    mediaIndexReady = false;
    mediaIndexPartial = true;
    mediaIndexStarted = false;
    notifyMediaIndex();
    return;
  }
  mediaIndexReady = true;
  notifyMediaIndex();
}
export function syncMediaIndexContext(allProfiles: boolean, customSig: string): boolean {
  if (!contextInitialized) {
    contextInitialized = true;
    lastAllProfiles = allProfiles;
    lastCustomSig = customSig;
    return false;
  }
  if (allProfiles === lastAllProfiles && customSig === lastCustomSig) return false;
  lastAllProfiles = allProfiles;
  lastCustomSig = customSig;
  invalidateCollectionCache();
  return true;
}
export function startMediaIndex() {
  if (mediaIndexReady || mediaIndexStarted) return;
  const bridge = globalThis.__trofyCollection;
  if (!bridge?.indexAllMedia || !bridge?.pollMediaIndex) return;
  mediaIndexStarted = true;
  const startedAt = Date.now();
  let sent = false;
  const step = () => {
    mediaIndexTimer = undefined;
    try {
      if (!sent) sent = bridge.indexAllMedia!() === true;
      const payload = sent ? bridge.pollMediaIndex!() : null;
      if (payload && typeof payload === "object") {
        if (payload.indexed && payload.mediaIndex) applyMediaIndex(payload);
        else { mediaIndexStarted = false; }
        return;
      }
    } catch {
      mediaIndexStarted = false;
      return;
    }
    if (Date.now() - startedAt > 15000) {
      mediaIndexStarted = false;
      return;
    }
    mediaIndexTimer = setTimeout(step, 32);
  };
  step();
}
export function isMediaIndexed() { return mediaIndexReady; }
export function getIndexedMediaCounts(gameId: string): { total: number; photos: number; videos: number } | undefined {
  if (!mediaIndexReady || !/^(PPSA|CUSA|CUST)\d{5}$/.test(gameId)) return undefined;
  const entry = mediaIndex.get(gameId);
  if (entry) return { total: entry.total, photos: entry.photos, videos: entry.videos };
  // Never poison missing games with 0 when the background index was partial.
  return mediaIndexPartial ? undefined : { total: 0, photos: 0, videos: 0 };
}
export function getIndexedMediaMemories(gameId: string): Memory[] | undefined {
  if (!mediaIndexReady || !/^(PPSA|CUSA|CUST)\d{5}$/.test(gameId)) return undefined;
  const entry = mediaIndex.get(gameId);
  if (!entry) return mediaIndexPartial ? undefined : [];
  if (entry.total > 0 && entry.memories.length === 0) return undefined;
  return entry.memories;
}
function getIndexedMediaPage(gameId: string): CollectionPage | undefined {
  if (!mediaIndexReady || !/^(PPSA|CUSA|CUST)\d{5}$/.test(gameId)) return undefined;
  const entry = mediaIndex.get(gameId);
  if (!entry) {
    if (mediaIndexPartial) return undefined;
    return { mode: "live", profile: "", games: [], trophies: [], memories: [], mediaCursor: "", mediaMore: false };
  }
  if (entry.total > 0 && entry.memories.length === 0) return undefined;
  return {
    mode: "live",
    profile: "",
    games: [],
    trophies: [],
    memories: entry.memories,
    mediaCursor: "",
    mediaMore: entry.mediaMore,
  };
}
export function useMediaIndexVersion() {
  const [version, setVersion] = useState(mediaIndexVersion);
  useEffect(() => {
    const sync = () => setVersion(mediaIndexVersion);
    mediaIndexListeners.add(sync);
    return () => { mediaIndexListeners.delete(sync); };
  }, []);
  return version;
}
function estimatePageBytes(value: CollectionPage): number {
  let bytes = 128;
  for (const g of value.games) bytes += 256 + (g.title?.length ?? 0) * 2 + (g.description?.length ?? 0) * 2;
  for (const t of value.trophies) bytes += 160 + (t.title?.length ?? 0) * 2 + (t.description?.length ?? 0) * 2;
  for (const m of value.memories) bytes += 160 + (m.id?.length ?? 0) * 2 + (m.title?.length ?? 0) * 2;
  return bytes;
}
export function hasCollectionPage(kind: "game" | "media" | `trophy:${string}`, game: string, cursor = "") {
  if (pages.get(`${kind}:${game}:${cursor}`) !== undefined) return true;
  if (kind === "media" && cursor === "" && getIndexedMediaPage(game) !== undefined) return true;
  return false;
}
export function peekCollectionPage(kind: "game" | "media" | `trophy:${string}`, game: string, cursor = "") {
  const direct = pages.get(`${kind}:${game}:${cursor}`);
  if (direct !== undefined) return direct;
  if (kind === "media" && cursor === "") return getIndexedMediaPage(game);
  return undefined;
}
export function invalidateCollectionCache(gameId?: string) {
  if (mediaIndexTimer !== undefined) { clearTimeout(mediaIndexTimer); mediaIndexTimer = undefined; }
  if (!gameId) {
    pages.clear();
    mediaIndex.clear();
    mediaIndexBytes = 0;
    mediaIndexReady = false;
    mediaIndexPartial = false;
    mediaIndexStarted = false;
    notifyMediaIndex();
    return;
  }
  pages.deletePrefix(`media:${gameId}:`);
  pages.deletePrefix(`game:${gameId}:`);
  const prev = mediaIndex.get(gameId);
  if (prev) {
    mediaIndexBytes = Math.max(0, mediaIndexBytes - estimateMemoriesBytes(prev.memories));
    mediaIndex.delete(gameId);
    mediaIndexReady = false;
    mediaIndexPartial = false;
    mediaIndexStarted = false;
    notifyMediaIndex();
  }
}
function load(kind: string, game: string, cursor: string, alive: () => boolean) {
  const key = `${kind}:${game}:${cursor}`;
  // Paint the indexed prefix immediately. Only a direct page can supply
  // the opaque continuation cursor for a truncated index entry.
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
        setTimeout(poll, 16);
      };
      poll();
    }));
    tail = job; return job;
  }, estimatePageBytes);
}
export function useCollectionPage(kind: "game" | "media" | `trophy:${string}`, game: string, cursor = "", enabled = true) {
  const key = `${kind}:${game}:${cursor}`;
  const version = useMediaIndexVersion();
  const [state, setState] = useState<{ key: string; version: number; value?: CollectionPage; error?: boolean }>({ key: "", version: -1 });
  const indexed = enabled && kind === "media" && cursor === "" ? getIndexedMediaPage(game) : undefined;
  const cached = enabled ? (pages.get(key) ?? indexed) : undefined;
  useEffect(() => {
    if (!enabled || !/^(PPSA|CUSA|CUST)\d{5}$/.test(game) || !globalThis.__trofyCollection) return;
    if (pages.get(key) || (indexed && !indexed.mediaMore)) return;
    let active = true;
    references.set(key,(references.get(key)??0)+1);
    load(kind, game, cursor, () => (references.get(key)??0)>0).then(
      (value) => { if (active) setState({ key, version, value }); },
      (error) => { if (active && String(error?.message ?? "") !== "PAGE:CANCELED") setState({ key, version, error: true }); },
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
  }, [kind, game, cursor, enabled, version]);
  return { value: cached ?? (state.key === key && state.version === version ? state.value : undefined), error: state.key === key && state.version === version && state.error };
}
