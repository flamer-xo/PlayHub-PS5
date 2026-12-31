import {getRecentIndexedMemories,useCollectionPage,useMediaIndexVersion} from "./collection-pages";
import {recentMemories} from "./home-data";
import {useOriginalArtState} from "./original-art";
import type {Snapshot} from "./startup";
function usePinnedPreview(key:string,enabled:boolean){
 let bytes=0;try{bytes=globalThis.__trofyArtwork?.peek?.("mediaThumb",key)?.bytes??0;}catch{}
 // A fallback full-size photo can exceed an HD thumbnail. Let those large
 // assets use ordinary LRU retention instead of pinning three 4K originals.
 return useOriginalArtState("mediaThumb",key,enabled&&bytes<=8*1024*1024);
}

// Three root-owned preview leases survive page changes and opening a photo.
// No disk writes, full library preload, or background service.
export function useHomePreviews(s:Snapshot){
 useMediaIndexVersion();
 const first=useCollectionPage("media",s.games[0]?.id??"","",s.mode==="live");
 const second=useCollectionPage("media",s.games[1]?.id??"","",s.mode==="live");
 const visibleIds=new Set(s.games.map(g=>g.id));
 const indexed=getRecentIndexedMemories(visibleIds,3);
 const recent=recentMemories(3,s.memories,first.value?.memories??[],second.value?.memories??[],indexed).filter(m=>visibleIds.has(m.gameId));
 const a=usePinnedPreview(recent[0]?.id??"",!!recent[0]&&!recent[0].artKey);
 const b=usePinnedPreview(recent[1]?.id??"",!!recent[1]&&!recent[1].artKey);
 const c=usePinnedPreview(recent[2]?.id??"",!!recent[2]&&!recent[2].artKey);
 const waiting=(game:string|undefined,page:typeof first)=>s.mode==="live"&&!!game&&!!globalThis.__trofyCollection&&!page.value&&!page.error;
 return {
  ids:new Set(recent.map(m=>m.id)),
  recent,
  firstMemories:first.value?.memories??[],
  pending:(recent.length===0&&(waiting(s.games[0]?.id,first)||waiting(s.games[1]?.id,second)))||!!(a.pending||b.pending||c.pending),
 };
}
