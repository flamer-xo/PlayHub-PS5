import { createContext, createElement, useContext, useEffect, useState } from "react";
import type {ReactNode} from "react";
const ArtworkActive=createContext(true);
export function ArtworkActivity({active,children}:{active:boolean;children:ReactNode}){
  const parent=useContext(ArtworkActive);
  return createElement(ArtworkActive.Provider,{value:active&&parent},children);
}

export type ArtKind = "cover" | "background" | "trophy" | "mediaThumb" | "photo" | "avatar";
interface Lease { token: number; source?: string; error?: string; pending?: boolean; bytes?:number; width?:number;height?:number }
interface ProfileAvatarInfo { source?: string; rev?: string; width?: number; height?: number }
interface ArtworkBridge {
  warmCovers?(ids:string[]):void;
  hasCover?(id:string):boolean;
  avatar?():ProfileAvatarInfo|null;
  mediaPriority?(gallery:boolean,video:boolean):void;
  memory?():{photoNeighbors?:number;heapCapacity:number;heapUsed:number;heapPeak:number;allocationFailures:number;pixelUsed:number;pixelPeak:number;pixelLimit:number};
  blurBackdrop?():string|null;
  blurAsset?(kind: ArtKind, key: string):string|null;
  clearBackdrop?():void;
  peek?(kind: ArtKind, key: string): Lease | null;
  prefetch?(kind: ArtKind, key: string): void;
  cancelPrefetch?(kind?: ArtKind): void;
  retain(kind: ArtKind, key: string): Lease | null;
  release(token: number): void;
  poll(): Lease[];
  status?(): string;
  details?(): string[];
  history?(): string[];
  limitMiB?: number;
  retry?(): void;
}
declare global { var __trofyArtwork: ArtworkBridge | undefined }
export function artworkDiagnostics() {
  try { return globalThis.__trofyArtwork?.status?.() ?? ""; } catch { return ""; }
}
export function artworkDetails() {
  try { return globalThis.__trofyArtwork?.details?.() ?? []; } catch { return []; }
}
export function artworkHistory() {
  try { return globalThis.__trofyArtwork?.history?.() ?? []; } catch { return []; }
}
export function artworkLimitMiB() { return globalThis.__trofyArtwork?.limitMiB ?? 192; }
export function artworkMemory(){try{return globalThis.__trofyArtwork?.memory?.();}catch{return undefined;}}
export function prefetchArtwork(kind: ArtKind,key:string){try{globalThis.__trofyArtwork?.prefetch?.(kind,key);}catch{}}
export function cancelPrefetchArtwork(kind?: ArtKind){try{globalThis.__trofyArtwork?.cancelPrefetch?.(kind);}catch{}}
let retryVersion = 0;
const subscribers = new Set<() => void>();
export function retryArtwork() {
  try { globalThis.__trofyArtwork?.retry?.(); } catch { return; }
  retryVersion++;
  for (const changed of subscribers) changed();
}
const listeners = new Map<number, (value: Lease) => void>();
export function visibleArtPending(){return listeners.size>0;}
let timer: ReturnType<typeof setTimeout> | undefined;
function schedule() {
  if (timer !== undefined || !listeners.size) return;
  timer = setTimeout(() => {
    timer = undefined;
    let values: Lease[] = [];
    try { values = globalThis.__trofyArtwork?.poll() ?? []; } catch { /* keep fallback */ }
    for (const value of values) {
      listeners.get(value.token)?.(value);
      if (!value.pending) listeners.delete(value.token);
    }
    schedule();
  }, 16);
}
// Each visible component holds a reference. The native LRU owns the pixels;
// unmounting releases the reference, not the cached original. No disk writes.
export interface ArtState { source?: string; error?: string; pending?: boolean;width?:number;height?:number }
export function useOriginalArtState(kind: ArtKind, key: string, enabled = true): ArtState {
  const active=useContext(ArtworkActive);
  enabled=enabled&&active;
  const [version, setVersion] = useState(retryVersion);
  const [state, setState] = useState<ArtState&{key:string}>({ key: "" });
  const identity = `${kind}:${key}`;
  useEffect(() => {
    const changed = () => setVersion(retryVersion);
    subscribers.add(changed);
    return () => { subscribers.delete(changed); };
  }, []);
  useEffect(() => {
    if (!enabled || !key) return;
    if (!globalThis.__trofyArtwork) { setState({ key: identity, error: "ART:UNAVAILABLE" }); return; }
    let lease: Lease | null = null;
    try { lease = globalThis.__trofyArtwork.retain(kind, key); } catch { /* unavailable below */ }
    if (!lease?.token) { setState({ key: identity, error: "ART:UNAVAILABLE" }); return; }
    setState({ ...lease, key: identity });
    const token = lease.token;
    if (lease.pending) {
      listeners.set(token, (value) => setState({ ...value, key: identity }));
      schedule();
    }
    return () => {
      listeners.delete(token);
      try { globalThis.__trofyArtwork?.release(token); } catch { /* shutdown */ }
      if (!listeners.size && timer !== undefined) { clearTimeout(timer); timer = undefined; }
    };
  }, [kind, key, enabled, version]);
  let cached:Lease|null|undefined;
  if(key&&(enabled||kind==="cover"))try{
    if(kind!=="cover"||globalThis.__trofyArtwork?.hasCover?.(key)!==false){
      cached=globalThis.__trofyArtwork?.peek?.(kind,key);
    }
  }catch{}
  if (kind==="cover" && cached?.source) return cached;
  if (!enabled || !key) return { pending: false };
  if (cached?.source) return cached;
  if (state.key === identity) return state;
  return cached ?? { pending: true };
}
export function useOriginalArt(kind: ArtKind, key: string, enabled = true) {
  return useOriginalArtState(kind, key, enabled).source;
}
