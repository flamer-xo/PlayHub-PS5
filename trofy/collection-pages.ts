import { useEffect, useState } from "react";
import { PageCache } from "./page-cache";
import { isVideoMemory, type Memory } from "./model";
import type { Snapshot } from "./startup";
export interface CollectionPage extends Snapshot {
  mediaCursor?: string;
  mediaMore?: boolean;
  mediaTotal?: number;
  mediaPhotos?: number;
  mediaVideos?: number;
  mediaCountsComplete?: boolean;
}
export interface MediaIndexEntry {
  total: number;
  photos: number;
  videos: number;
  memories: Memory[];
  mediaMore: boolean;
  mediaCursor?: string;
  countsComplete: boolean;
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
const GAME_MEDIA_ITEM_LIMIT = 512;
const GAME_MEDIA_PAGE_LIMIT = 64;
const mediaIndex = new Map<string, MediaIndexEntry>();
type Counts = Pick<MediaIndexEntry, "total" | "photos" | "videos">;
const confirmedCounts = new Map<string, Counts>();

function pageCounts(page: CollectionPage): Counts | undefined {
  const { mediaTotal: total, mediaPhotos: photos, mediaVideos: videos } = page;
  if (!page.mediaCountsComplete || typeof total !== "number" || typeof photos !== "number" ||
      typeof videos !== "number" || photos + videos !== total) return undefined;
  return { total, photos, videos };
}

export function galleryCounts(gameId: string) {
  const known = confirmedCounts.get(gameId) ?? getIndexedMediaCounts(gameId);
  if (known) return { ...known, complete: true };
  const entry = mediaIndex.get(gameId);
  // Show the index's per-kind tally while the targeted scan finishes.
  // A paginated list's visible length is never a game total.
  const photos = entry?.photos ?? 0;
  const videos = entry?.videos ?? 0;
  return { total: photos + videos, photos, videos, complete: false };
}

let mediaIndexBytes = 0;
let mediaIndexReady = false;
let mediaIndexPartial = false;
let mediaIndexStarted = false;
let mediaIndexTimer: ReturnType<typeof setTimeout> | undefined;
let mediaIndexVersion = 0;
let contextInitialized = false;
let lastAllProfiles: boolean | undefined;
let lastCustomSig = "";
// Monotonic token guarding async media index and active-game fetches against
// stale or out-of-order responses from previously focused games/contexts.
let mediaRequestEpoch = 0;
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
  const partial = payload.partial === true;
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
  mediaIndex.clear();
  mediaIndexBytes = 0;
  const map = payload.mediaIndex;
  for (const [gameId, raw] of Object.entries(map)) {
    if (!/^(PPSA|CUSA|CUST)\d{5}$/.test(gameId) || !raw || typeof raw !== "object") continue;
    const list = Array.isArray(raw.memories) ? raw.memories.filter(m => m && m.gameId === gameId) : [];
    const total = typeof raw.total === "number" ? raw.total : list.length;
    const photos = typeof raw.photos === "number" ? raw.photos : list.filter(m => m.kind !== "video").length;
    const videos = typeof raw.videos === "number" ? raw.videos : list.filter(m => m.kind === "video").length;
    const cost = estimateMemoriesBytes(list);
    const keepList = mediaIndexBytes + cost <= MEDIA_INDEX_BYTE_LIMIT;
    if (keepList) mediaIndexBytes += cost;
    const memories = keepList ? list : [];
    const mediaMore = Boolean(raw.mediaMore) || memories.length < total;
    // Only trust counts as authoritative when the index pass itself was complete
    // (or explicitly flagged complete by native).
    const countsComplete = (raw.countsComplete ?? !partial) && photos + videos === total &&
      (!raw.mediaMore || (raw.photos !== undefined && raw.videos !== undefined));
    if (countsComplete) confirmedCounts.set(gameId, { total, photos, videos });
    mediaIndex.set(gameId, { total, photos, videos, memories, mediaMore, countsComplete });
  }
  mediaIndexPartial = partial;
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
  const epoch = mediaRequestEpoch;
  const startedAt = Date.now();
  let sent = false;
  const step = () => {
    mediaIndexTimer = undefined;
    if (epoch !== mediaRequestEpoch) { mediaIndexStarted = false; return; }
    try {
      if (!sent) sent = bridge.indexAllMedia!() === true;
      const payload = sent ? bridge.pollMediaIndex!() : null;
      if (epoch !== mediaRequestEpoch) { mediaIndexStarted = false; return; }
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
  if (entry) {
    if (!entry.countsComplete) return undefined;
    return { total: entry.total, photos: entry.photos, videos: entry.videos };
  }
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
export function getRecentIndexedMemories(visibleIds: Set<string>, limit: number): Memory[] {
  if (!mediaIndexReady || limit <= 0) return [];
  const rows: Memory[] = [];
  for (const [gid, entry] of mediaIndex) {
    if (!visibleIds.has(gid) || !entry.memories.length) continue;
    for (const m of entry.memories) {
      rows.push(m);
      if (rows.length >= limit * 4) break;
    }
    if (rows.length >= 64) break;
  }
  return rows;
}
function getIndexedMediaPage(gameId: string): CollectionPage | undefined {
  if (!mediaIndexReady || !/^(PPSA|CUSA|CUST)\d{5}$/.test(gameId)) return undefined;
  const entry = mediaIndex.get(gameId);
  if (!entry) {
    if (mediaIndexPartial) return undefined;
    return { mode: "live", profile: "", games: [], trophies: [], memories: [], mediaCursor: "", mediaMore: false, mediaTotal: 0, mediaPhotos: 0, mediaVideos: 0, mediaCountsComplete: true };
  }
  if (entry.total > 0 && entry.memories.length === 0) return undefined;
  return {
    mode: "live",
    profile: "",
    games: [],
    trophies: [],
    memories: entry.memories,
    mediaCursor: entry.mediaCursor ?? "",
    mediaMore: entry.mediaMore,
    mediaTotal: entry.total,
    mediaPhotos: entry.photos,
    mediaVideos: entry.videos,
    mediaCountsComplete: entry.countsComplete,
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
  mediaRequestEpoch++;
  if (!gameId) {
    confirmedCounts.clear();
    pages.clear();
    mediaIndex.clear();
    mediaIndexBytes = 0;
    mediaIndexReady = false;
    mediaIndexPartial = false;
    mediaIndexStarted = false;
    notifyMediaIndex();
    return;
  }
  confirmedCounts.delete(gameId);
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
  const cached = pages.get(key);
  if (cached) return Promise.resolve(cached);
  const epoch = mediaRequestEpoch;
  return pages.read(key, () => {
    const job = tail.catch(() => {}).then(() => new Promise<CollectionPage>((resolve, reject) => {
      if (!alive() || epoch !== mediaRequestEpoch) { reject(new Error("PAGE:CANCELED")); return; }
      const started = Date.now(); let sent = false;
      const poll = () => {
        if (!alive() || epoch !== mediaRequestEpoch) {
          if (sent) { try { globalThis.__trofyCollection?.cancel?.(kind, game, cursor); } catch {} }
          reject(new Error("PAGE:CANCELED"));
          return;
        }
        try {
          if (!sent) sent = globalThis.__trofyCollection?.request(kind, game, cursor) === true;
          const value = sent ? globalThis.__trofyCollection?.poll() : null;
          if (epoch !== mediaRequestEpoch) { reject(new Error("PAGE:CANCELED")); return; }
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
    const epoch = mediaRequestEpoch;
    references.set(key, (references.get(key) ?? 0) + 1);
    load(kind, game, cursor, () => active && epoch === mediaRequestEpoch && (references.get(key) ?? 0) > 0).then(
      (value) => { if (active && epoch === mediaRequestEpoch) setState({ key, version, value }); },
      (error) => { if (active && epoch === mediaRequestEpoch && String(error?.message ?? "") !== "PAGE:CANCELED") setState({ key, version, error: true }); },
    );
    return () => {
      active = false;
      const count = (references.get(key) ?? 1) - 1;
      if (count > 0) references.set(key, count);
      else {
        references.delete(key);
        try { globalThis.__trofyCollection?.cancel?.(kind, game, cursor); } catch {}
      }
    };
  }, [kind, game, cursor, enabled, version]);
  return { value: cached ?? (state.key === key && state.version === version ? state.value : undefined), error: state.key === key && state.version === version && state.error };
}

export interface GameMediaState {
  gameId: string;
  memories: Memory[];
  total: number;
  photos: number;
  videos: number;
  countsComplete: boolean;
  complete: boolean;
  loading: boolean;
  error: boolean;
  hasMore: boolean;
  requestNext?: () => void;
}

function mergeUniqueMemories(current: Memory[], incoming: Memory[], gameId: string): Memory[] {
  const seen = new Set(current.map(m => m.id));
  const next = current.length ? [...current] : [];
  let added = false;
  for (const item of incoming) {
    if (!item || item.gameId !== gameId || seen.has(item.id)) continue;
    seen.add(item.id);
    next.push(item);
    added = true;
    if (next.length >= GAME_MEDIA_ITEM_LIMIT) break;
  }
  return added ? next : current;
}

function countByKind(rows: Memory[]): { total: number; photos: number; videos: number } {
  let photos = 0, videos = 0;
  for (const m of rows) { if (isVideoMemory(m)) videos++; else photos++; }
  return { total: rows.length, photos, videos };
}

let activeMediaToken = 0;

/**
 * Authoritative single-game capture loader for Gallery.
 *
 * - Guards every async page response with a monotonic request token + active gameId check
 *   so stale/out-of-order responses from previously focused games are ALWAYS discarded.
 * - Never reports a partial page slice length as the authoritative game total count.
 * - Progressively fetches all continuation pages for the active game so All / Photos / Videos
 *   counts and the rendered grid derive from ONE single authoritative capture list.
 */
export function useGameMediaLibrary(gameId: string, enabled: boolean): GameMediaState {
  const version = useMediaIndexVersion();
  const [state, setState] = useState<GameMediaState>(() => ({
    gameId: "",
    memories: [],
    total: 0,
    photos: 0,
    videos: 0,
    countsComplete: false,
    complete: false,
    loading: false,
    error: false,
    hasMore: false,
  }));

  const validId = /^(PPSA|CUSA|CUST)\d{5}$/.test(gameId);
  const indexed = enabled && validId ? getIndexedMediaPage(gameId) : undefined;
  const cachedFirst = enabled && validId ? pages.get(`media:${gameId}:`) : undefined;

  useEffect(() => {
    if (!enabled || !validId) return;
    const bridge = globalThis.__trofyCollection;
    if (!bridge) {
      setState({ gameId, memories: [], total: 0, photos: 0, videos: 0, countsComplete: false, complete: false, loading: false, error: true, hasMore: false });
      return;
    }

    // Fast path: full game list already in index with zero remaining pages.
    if (indexed && !indexed.mediaMore && indexed.mediaCountsComplete) {
      const rows = indexed.memories.filter(m => m.gameId === gameId);
      const counts = countByKind(rows);
      setState({
        gameId,
        memories: rows,
        total: counts.total,
        photos: counts.photos,
        videos: counts.videos,
        countsComplete: true,
        complete: true,
        loading: false,
        error: false,
        hasMore: false,
      });
      return;
    }

    const token = ++activeMediaToken;
    const epoch = mediaRequestEpoch;
    let alive = true;
    const isCurrent = () => alive && token === activeMediaToken && epoch === mediaRequestEpoch;

    const indexedEntry = mediaIndexReady ? mediaIndex.get(gameId) : undefined;
    const knownCounts = confirmedCounts.get(gameId);
    function rememberCounts(page: CollectionPage, complete: boolean) {
      const counts = pageCounts(page) ?? confirmedCounts.get(gameId) ??
        (complete ? countByKind(accumulated) : undefined);
      if (counts) confirmedCounts.set(gameId, counts);
      return counts;
    }

    let accumulated: Memory[] = [];
    const seenCursors = new Set<string>();
    let nextCursor = "";
    let pageCount = 0;

    // Seed synchronously from cached first page if present, WITHOUT treating
    // a partial slice as authoritative total.
    if (cachedFirst) {
      accumulated = mergeUniqueMemories([], cachedFirst.memories, gameId);
      const firstComplete = !cachedFirst.mediaMore && cachedFirst.mediaCountsComplete !== false;
      const c = rememberCounts(cachedFirst, firstComplete);
      nextCursor = cachedFirst.mediaCursor ?? "";
      const hasContinuation = Boolean(cachedFirst.mediaMore && nextCursor);
      setState({
        gameId,
        memories: accumulated,
        total: c ? c.total : accumulated.length,
        photos: c ? c.photos : 0,
        videos: c ? c.videos : 0,
        countsComplete: Boolean(c),
        complete: firstComplete,
        loading: hasContinuation,
        error: false,
        hasMore: hasContinuation,
      });
      if (firstComplete) return;
      seenCursors.add("");
      if (!nextCursor) return;
    } else if (indexedEntry && indexedEntry.memories.length) {
      accumulated = mergeUniqueMemories([], indexedEntry.memories, gameId);
      if (indexedEntry.mediaCursor) {
        nextCursor = indexedEntry.mediaCursor;
        seenCursors.add("");
      }
      setState({
        gameId,
        memories: accumulated,
        total: knownCounts ? knownCounts.total : 0,
        photos: knownCounts ? knownCounts.photos : 0,
        videos: knownCounts ? knownCounts.videos : 0,
        countsComplete: Boolean(knownCounts),
        complete: false,
        loading: true,
        error: false,
        hasMore: true,
      });
    } else {
      setState({
        gameId,
        memories: [],
        total: knownCounts ? knownCounts.total : 0,
        photos: knownCounts ? knownCounts.photos : 0,
        videos: knownCounts ? knownCounts.videos : 0,
        countsComplete: Boolean(knownCounts),
        complete: false,
        loading: true,
        error: false,
        hasMore: false,
      });
    }

    const pump = (cursor: string) => {
      if (!isCurrent() || seenCursors.has(cursor) || pageCount >= GAME_MEDIA_PAGE_LIMIT) return;
      nextCursor = cursor;
      seenCursors.add(cursor);
      pageCount++;
      setState(prev => prev.gameId !== gameId ? prev : { ...prev, loading: true, requestNext: undefined });
      const refKey = `media:${gameId}:${cursor}`;
      references.set(refKey, (references.get(refKey) ?? 0) + 1);
      load("media", gameId, cursor, () => isCurrent() && (references.get(refKey) ?? 0) > 0).then(
        (page) => {
          const cnt = (references.get(refKey) ?? 1) - 1;
          if (cnt > 0) references.set(refKey, cnt); else references.delete(refKey);
          if (!isCurrent()) return;
          accumulated = mergeUniqueMemories(accumulated, page.memories, gameId);
          const more = Boolean(page.mediaMore && page.mediaCursor && page.mediaCursor !== cursor && !seenCursors.has(page.mediaCursor) && pageCount < GAME_MEDIA_PAGE_LIMIT && accumulated.length < GAME_MEDIA_ITEM_LIMIT);
          // A stopped cursor or the UI item cap does not finish a scan.
          const complete = !page.mediaMore && page.mediaCountsComplete !== false;
          const finalCounts = rememberCounts(page, complete);
          // Keep scanning if totals still need discovery. Once known, let grid
          // demand schedule large continuations on the shared artwork worker.
          const next = page.mediaCursor ?? "";
          const defer = more && Boolean(finalCounts) && accumulated.length >= 15;
          const requestNext = () => pump(next);
          setState({
            gameId,
            memories: accumulated,
            total: finalCounts ? finalCounts.total : 0,
            photos: finalCounts ? finalCounts.photos : 0,
            videos: finalCounts ? finalCounts.videos : 0,
            countsComplete: Boolean(finalCounts),
            complete,
            loading: more && !defer,
            requestNext: defer ? requestNext : undefined,
            error: false,
            hasMore: more,
          });
          if (more && !defer) requestNext();
        },
        (error) => {
          const cnt = (references.get(refKey) ?? 1) - 1;
          if (cnt > 0) references.set(refKey, cnt); else references.delete(refKey);
          if (!isCurrent() || String(error?.message ?? "") === "PAGE:CANCELED") return;
          setState(prev => prev.gameId !== gameId ? prev : {
            ...prev,
            loading: false,
            error: accumulated.length === 0,
            complete: false,
            hasMore: false,
            requestNext: undefined,
          });
        },
      );
    };

    pump(nextCursor);
    return () => {
      alive = false;
      try { globalThis.__trofyCollection?.cancel?.("media", gameId, nextCursor); } catch {}
    };
  }, [gameId, enabled, validId, version]);

  if (!enabled || !validId) {
    return { gameId, memories: [], total: 0, photos: 0, videos: 0, countsComplete: false, complete: false, loading: false, error: false, hasMore: false };
  }
  if (state.gameId === gameId) return state;
  // Synchronous first-frame fast path when switching to an already-indexed game.
  if (indexed) {
    const rows = indexed.memories.filter(m => m.gameId === gameId);
    const complete = !indexed.mediaMore && Boolean(indexed.mediaCountsComplete);
    const c = complete ? countByKind(rows) : (indexed.mediaCountsComplete && typeof indexed.mediaTotal === "number"
      ? { total: indexed.mediaTotal, photos: indexed.mediaPhotos ?? 0, videos: indexed.mediaVideos ?? 0 }
      : undefined);
    return {
      gameId,
      memories: rows,
      total: c ? c.total : 0,
      photos: c ? c.photos : 0,
      videos: c ? c.videos : 0,
      countsComplete: Boolean(c),
      complete,
      loading: !complete,
      error: false,
      hasMore: Boolean(indexed.mediaMore),
    };
  }
  if (cachedFirst) {
    const rows = cachedFirst.memories.filter(m => m.gameId === gameId);
    const complete = !cachedFirst.mediaMore && cachedFirst.mediaCountsComplete !== false;
    const c = complete ? countByKind(rows) : (cachedFirst.mediaCountsComplete && typeof cachedFirst.mediaTotal === "number"
      ? { total: cachedFirst.mediaTotal, photos: cachedFirst.mediaPhotos ?? 0, videos: cachedFirst.mediaVideos ?? 0 }
      : undefined);
    return {
      gameId,
      memories: rows,
      total: c ? c.total : 0,
      photos: c ? c.photos : 0,
      videos: c ? c.videos : 0,
      countsComplete: Boolean(c),
      complete,
      loading: !complete,
      error: false,
      hasMore: Boolean(cachedFirst.mediaMore),
    };
  }
  return { gameId, memories: [], total: 0, photos: 0, videos: 0, countsComplete: false, complete: false, loading: true, error: false, hasMore: false };
}
