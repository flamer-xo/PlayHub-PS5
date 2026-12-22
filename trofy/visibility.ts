import type {Snapshot} from "./startup";
export function hiddenGameIds(value:unknown):string[]{
 return Array.isArray(value)?[...new Set(value.filter((id):id is string=>typeof id==="string"&&/^(PPSA|CUSA|CUST)\d{5}$/.test(id)))].slice(0,200):[];
}
export function visibleCollection(s:Snapshot,hidden:readonly string[]):Snapshot{
 if(!hidden.length)return s;
 const ids=new Set(hidden);
 return {...s,games:s.games.filter(g=>!ids.has(g.id)),trophies:s.trophies.filter(t=>!ids.has(t.gameId)),memories:s.memories.filter(m=>!ids.has(m.gameId))};
}
