import type { Game, Trophy, Memory } from "./model";
import { games, allTrophies, memories } from "./model.ts";
export interface Snapshot {
  profile: string;
  games: Game[];
  trophies: Trophy[];
  memories: Memory[];
  mode: "demo" | "unavailable" | "live";
  partial?: boolean;
  detailsDeferred?: boolean;
  diagnostics?: string[];
  fromCache?: boolean;
  indexComplete?: boolean;
}
export const STARTUP_BUDGET_MS = 3800;
export const demoSnapshot: Snapshot = {
  profile: "Jogador",
  games,
  trophies: allTrophies,
  memories,
  mode: "demo",
};
export const emptySnapshot: Snapshot = {
  profile: "Jogador",
  games: [],
  trophies: [],
  memories: [],
  mode: "unavailable",
};
interface ReadOnlyBridge {
  readStartup?: () => { name?: string; pending?: boolean; diagnostic?: string; cached?: Snapshot };
  pollStartup?: () => (Snapshot & { refreshPending?: boolean }) | null;
  cancelStartup?: () => void;
  notifyHomeReady?: () => void;
}
const refreshListeners=new Set<(snapshot:Snapshot)=>void>();
export function subscribeStartupRefresh(listener:(snapshot:Snapshot)=>void){refreshListeners.add(listener);return()=>{refreshListeners.delete(listener);};}
declare global {
  var __trofyPreview: boolean | undefined;
  var __trofyReadOnly: ReadOnlyBridge | undefined;
}
// Read once on launch; retain non-sensitive diagnostic codes in memory only.
export async function readStartup(): Promise<Snapshot> {
  if (globalThis.__trofyPreview) return demoSnapshot;
  let profile: ReturnType<NonNullable<ReadOnlyBridge["readStartup"]>> | undefined;
  try { profile = globalThis.__trofyReadOnly?.readStartup?.(); }
  catch { return { ...emptySnapshot, diagnostics: ["BRIDGE:STARTUP_ERROR"] }; }
  const fallback: Snapshot = {
    ...emptySnapshot,
    profile:
      typeof profile?.name === "string" ? profile.name.slice(0, 32) : "Jogador",
    diagnostics: [profile?.diagnostic ?? (profile?.pending ? "READER:WAITING" : "BRIDGE:UNAVAILABLE")],
  };
  if (!profile?.pending || !globalThis.__trofyReadOnly?.pollStartup) return fallback;
  return new Promise((resolve) => {
    let cached=profile?.cached;
    let haveCache=cached?.mode==="live"&&Array.isArray(cached.games)&&Array.isArray(cached.trophies)&&Array.isArray(cached.memories);
    if(haveCache&&cached)resolve({...cached,profile:fallback.profile,fromCache:true});
    const finish=(value:Snapshot)=>{if(haveCache){for(const listener of refreshListeners)listener(value);}else resolve(value);};
    const fail=(code:string, diagnostics:readonly string[] = [])=>finish(haveCache?{
      ...cached!,profile:fallback.profile,fromCache:true,partial:true,
      diagnostics:[...(cached!.diagnostics??[]).filter(c=>c!=="CACHE:AWAITING_REFRESH"),...diagnostics,code],
    }:{...fallback,diagnostics:[code]});
    const started = Date.now();
    const poll = () => {
      let value: (Snapshot & { refreshPending?: boolean }) | null | undefined;
      try { value = globalThis.__trofyReadOnly?.pollStartup?.(); }
      catch {
        globalThis.__trofyReadOnly?.cancelStartup?.();
        fail("READER:POLL_ERROR"); return;
      }
      if (value && Array.isArray(value.games) && Array.isArray(value.trophies) && Array.isArray(value.memories)) {
        if(value.refreshPending && value.mode==="live"){
          cached=value;
          if(!haveCache)resolve({...value,profile:fallback.profile,fromCache:true});
          haveCache=true;
          setTimeout(poll,30);
          return;
        }
        if (haveCache && value.mode === "unavailable") {
          fail("READER:REFRESH_UNAVAILABLE", value.diagnostics);
          return;
        }
        finish({ ...value, profile: fallback.profile,fromCache:value.fromCache === true }); return;
      }
      if (value != null) {
        globalThis.__trofyReadOnly?.cancelStartup?.();
        fail("READER:INVALID_RESULT"); return;
      }
      if (Date.now() - started >= 3650) {
        globalThis.__trofyReadOnly?.cancelStartup?.(); fail("READER:TIMEOUT"); return;
      }
      setTimeout(poll, 30);
    };
    // Let the caller commit the cached view before a ready native result emits
    // a refresh; otherwise its promise continuation could replace fresh data.
    if(haveCache)setTimeout(poll,0);else poll();
  });
}
export interface StartupResult {
  snapshot: Snapshot;
  timedOut: boolean;
}
export function boundedStartup(
  read: () => Promise<Snapshot>,
  deadlineMs = 1800,
): Promise<StartupResult> {
  return new Promise((resolve) => {
    let finished = false;
    const finish = (snapshot: Snapshot, timedOut = false) => {
      if (finished) return;
      finished = true;
      clearTimeout(timer);
      resolve({ snapshot, timedOut });
    };
    const timer = setTimeout(() => finish(emptySnapshot, true), deadlineMs);
    Promise.resolve()
      .then(read)
      .then(
        (s) => finish(s),
        () => finish(emptySnapshot),
      );
  });
}
