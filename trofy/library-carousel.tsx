import {SelectionRail,Slide} from "./selection";
// Modular data-driven Library engine supporting all 10 Gaming UI layouts.
import {useEffect,useLayoutEffect,useMemo,useRef,useState} from "react";

import {FocusScope,View,Svg,Circle,Path,useFocus,useNavigationEvents} from "@ps5-react/core";

import {ControlHint,Footer} from "./footer";
import {ConsoleHeader} from "./console-header";
import {Artwork,Box,Button,Empty,Icon,Label,Progress,tierColor} from "./ui";
import {gameHours,normalized,percent,trophyCount} from "./model";
import type {Game} from "./model";
import {ringPath} from "./visual-geometry";
import {PhotoMode} from "./photo-mode";
import {cue,playTone,playSectionTone,playPhotoBlup,pulsePad,useExperience,useNavigationSound} from "./experience";
import {
  cardRadius,
  getLibraryLayout,
  getUiLayout,
  libraryFilterOrder,
  librarySortOrder,
  type LibraryFilter,
  type LibrarySort,
} from "./ui-config";
import { computeLibraryWindow, libraryIndex, resolveLibraryMove } from "./library-layout-math";
import { LibraryShowcaseLayout } from "./library-layouts";
import type {ScreenProps} from "./screens";
import {useCollectionPage} from "./collection-pages";
import {ArtworkActivity,prefetchArtwork,useOriginalArtState} from "./original-art";

type Props=ScreenProps&{
  onPhotoVisibilityChange?:(visible:boolean)=>void;
  index:number;
  setIndex:(i:number)=>void;
  filter:boolean;
  setFilter:(value:boolean)=>void;
  query:string;
  clearQuery:()=>void;
  search:()=>void;
  openTrophies:(g:Game)=>void;
};

function sortKeyDate(value: string): string {
  const match = /^\d{4}-\d{2}-\d{2}T\d{2}:\d{2}:\d{2}/.exec(value);
  return match ? value.slice(0, 19) : /^\d{4}-\d{2}-\d{2}/.test(value) ? value.slice(0, 10) : "";
}

export function LibraryCarousel({p,s,go,open,openTrophies,homeArt: _homeArt,index,setIndex,filter,setFilter,query,clearQuery,search,onPhotoVisibilityChange}:Props){
 const {focus,focusedKey}=useFocus();
 const {preferences,update}=useExperience();
 const cfg=getUiLayout(preferences.uiLayout);
 const libLayoutId=getLibraryLayout(preferences.libraryLayout).id;
 const useShowcase=libLayoutId!=="classic_grid";
 const libCfg=getLibraryLayout(libLayoutId);
 const playFmt=preferences.playtimeFormat;
 const shape=preferences.cardShape;
 const hideUnfocusedStats=preferences.coverStatsMode==="focus"||cfg.statsOnFocusByDefault===true;

 const [actions,setActions]=useState<Game|null>(null);
 const [photo,setPhoto]=useState<Game|null>(null);
 const [libFilter,setLibFilter]=useState<LibraryFilter>(filter?"platinum":"all");
 const [sortMode,setSortMode]=useState<LibrarySort>("recent");

 // Keep external platinum boolean prop synced cleanly.
 useEffect(()=>{
  if(filter&&libFilter!=="platinum")setLibFilter("platinum");
  else if(!filter&&libFilter==="platinum")setLibFilter("all");
 },[filter]);

 useNavigationSound(["library-all","library-ps5","library-ps4","library-platinum","library-in_progress","library-sort","library-search","library-clear-search","action-"],`${libFilter}:${sortMode}:${!!actions}:${cfg.id}:${libLayoutId}`,!photo,true);
 const photoVisible=!!photo;
 useLayoutEffect(()=>{
  if(!photoVisible)return;
  onPhotoVisibilityChange?.(true);
  return ()=>onPhotoVisibilityChange?.(false);
 },[photoVisible,onPhotoVisibilityChange]);
 const [holdProgress,setHoldProgress]=useState<number|null>(null);

 const platinum=useMemo(()=>new Set([
  ...s.trophies.filter(t=>t.tier==="platinum"&&t.earned&&t.stateKnown!==false).map(t=>t.gameId),
  ...s.games.filter(g=>g.platinum===true).map(g=>g.id),
 ]),[s.trophies,s.games]);

 const list=useMemo(()=>{
  const nq=normalized(query);
  const filtered=s.games.filter(g=>{
   if(nq&&!normalized(g.title).includes(nq))return false;
   if(libFilter==="ps5")return g.platform==="PS5";
   if(libFilter==="ps4")return g.platform==="PS4";
   if(libFilter==="platinum")return platinum.has(g.id);
   if(libFilter==="in_progress")return g.total>0&&g.earned>0&&g.earned<g.total&&!platinum.has(g.id);
   return true;
  });
  if(sortMode==="recent")return filtered;
  const copy=[...filtered];
  if(sortMode==="most_played"){
   copy.sort((a,b)=>(b.timeKnown===false?-1:b.minutes)-(a.timeKnown===false?-1:a.minutes));
  }else if(sortMode==="highest_pct"){
   copy.sort((a,b)=>percent(b)-percent(a)||b.earned-a.earned);
  }else if(sortMode==="alpha"){
   copy.sort((a,b)=>(a.title??"").localeCompare(b.title??""));
  }
  return copy;
 },[s.games,query,libFilter,sortMode,platinum]);

 const pos=libraryIndex(index,list.length),current=list[pos];
 const detail=useCollectionPage("game",current?.id??"","",s.mode==="live"&&(!current?.custom||current.hasTrophies===true)&&current?.detailLoaded===false);
 const found=detail.value?.games?.find(g=>g.id===current?.id);
 const selected=current&&found?{...current,...found,minutes:current.minutes,timeKnown:current.timeKnown,lastPlayed:current.lastPlayed}:current;
 useOriginalArtState("background",selected?.id??"",holdProgress!==null&&!photo&&!actions&&(!selected?.custom||selected.hasBackground!==false));

 // Strict windowing/pagination for every layout (safe for catalog500 / 24 MiB cap).
 const isRail=!useShowcase&&cfg.libraryMode==="rail";
 const isVertical=!useShowcase&&(cfg.libraryMode==="list"||cfg.libraryMode==="split");
 const cols=useShowcase?libCfg.cols:isVertical?1:isRail?cfg.visibleCount:cfg.cols;
 const showcaseWin=useShowcase?computeLibraryWindow(libLayoutId,pos,list.length):null;
 const start=showcaseWin
  ? showcaseWin.start
  : isRail||isVertical
   ? Math.max(0,Math.min(pos-Math.floor(cfg.visibleCount/2),Math.max(0,list.length-cfg.visibleCount)))
   : cfg.id==="classic"
    ? Math.max(0,Math.floor(pos/4)-1)*4
    : Math.max(0,Math.floor(pos/cols)-1)*cols;
 const visible=showcaseWin?list.slice(showcaseWin.start,showcaseWin.end):list.slice(start,start+cfg.visibleCount);
 const gridStart=start;
 const gridStep=cfg.id==="classic"?316:cfg.rowGap;

 const focusCover=useRef(true);
 const feedbackSelection=useRef(selected?.id);
 function select(next:number){
  const n=libraryIndex(next,list.length),g=list[n];
  if(g&&feedbackSelection.current!==g.id){
   if(feedbackSelection.current){playTone(preferences.sound);pulsePad(preferences.haptic);}
   feedbackSelection.current=g.id;
  }
  setIndex(n);
 }
 useEffect(()=>{feedbackSelection.current=selected?.id;},[selected?.id]);
 useLayoutEffect(()=>{
  if(index!==pos)setIndex(pos);
  if(!focusCover.current||actions||photo)return;
  if(selected){
   if(focus(`library-cover-${pos}`))focusCover.current=false;
  }else{
   const fallback=query?"library-clear-search":`library-${libFilter}`;
   if(focus(fallback)||focus("nav-games"))focusCover.current=false;
  }
 },[pos,index,selected?.id,actions,photo,query,libFilter,cfg.id,libLayoutId,focus]);
 useEffect(()=>{
  const peek=list.slice(start+visible.length,start+visible.length+6).map(item=>item.id);
  const timer=setTimeout(()=>{
   for(const id of peek)prefetchArtwork("cover",id);
  },120);
  return()=>clearTimeout(timer);
 },[start,visible.length,list]);
 useEffect(()=>{
  if(photo||!selected||(selected.custom&&selected.hasBackground===false))return;
  const timer=setTimeout(()=>prefetchArtwork("background",selected.id),400);
  return()=>clearTimeout(timer);
 },[selected?.id,selected?.custom,selected?.hasBackground,photo]);
 useEffect(()=>{try{if(selected)globalThis.__trofyFeedback?.light(selected.id,preferences.light);}catch{}},[selected?.id,preferences.light]);
 useEffect(()=>()=>{try{globalThis.__trofyFeedback?.light("",false);}catch{}},[]);
 useLayoutEffect(()=>{
  setHoldProgress(null);
  try{globalThis.__trofyFeedback?.squareHold?.(!actions&&!photo&&!!selected&&!!focusedKey?.startsWith("library-cover-"),preferences.haptic>=0);}catch{}
  return()=>{try{globalThis.__trofyFeedback?.squareHold?.(false);}catch{}};
 },[actions,photo,selected?.id,focusedKey,preferences.haptic]);

 function move(next:number){if(!list.length)return;focusCover.current=true;select(next);}
 function applyFilter(next:LibraryFilter){
  if(libFilter!==next||query){playTone(preferences.sound);}
  setLibFilter(next);
  setFilter(next==="platinum");
  setIndex(0);
 }
 function resetFilters(){
  if(query||libFilter!=="all"||filter)playTone(preferences.sound);
  if(query)clearQuery();
  setLibFilter("all");
  if(filter)setFilter(false);
  setIndex(0);
 }
 function cycleSort(){
  playTone(preferences.sound);
  const idx=librarySortOrder.findIndex(o=>o.id===sortMode);
  setSortMode(librarySortOrder[(idx+1)%librarySortOrder.length].id);
  setIndex(0);
 }
 function closeActions(){if(preferences.sound>=0)playSectionTone(cue.back);setActions(null);focusCover.current=true;}
 function openPhoto(game:Game){if(preferences.sound>=0)playPhotoBlup();setPhoto(game);setActions(null);}

 const sortLabel=librarySortOrder.find(o=>o.id===sortMode)?.label??"Recently Played";

 // Continue D-pad movement smoothly across paged windows matching the layout's exact geometry.
 useNavigationEvents(event=>{
  if(actions||photo||(event.type!=="blocked"&&event.type!=="move")||!focusedKey?.startsWith("library-cover-"))return;
  if(useShowcase){
   const dir=event.direction;
   if(dir==="left"||dir==="right"||dir==="up"||dir==="down"){
    const next=resolveLibraryMove(libLayoutId,pos,list.length,dir);
    if(next===null){if(dir==="up")focus(`library-${libFilter}`);}
    else if(next!==pos)move(next);
   }
   return;
  }
  if(isRail){
   if(event.direction==="right"&&pos+1<list.length)move(pos+1);
   else if(event.direction==="left"&&pos>0)move(pos-1);
  }else if(isVertical){
   if(event.direction==="down"&&pos+1<list.length)move(pos+1);
   else if(event.direction==="up"&&pos>0)move(pos-1);
  }else{
   if(event.direction==="down"&&Math.floor(pos/cols)<Math.floor((list.length-1)/cols))move(Math.min(pos+cols,list.length-1));
   else if(event.direction==="up"&&pos>=cols)move(pos-cols);
  }
 });

 const rTile=cardRadius(shape,12);
 const rBadge=cardRadius(shape,8);
 const rCover=cardRadius(shape,6);

 // Classic layout keeps the exact approved container origin/size (166, 182, 1264x672).
 const stageX=!useShowcase&&cfg.id==="classic"?166:48;
 const stageY=!useShowcase&&cfg.id==="classic"?182:186;
 const stageW=!useShowcase&&cfg.id==="classic"?1264:1504;
 const stageH=!useShowcase&&cfg.id==="classic"?672:664;

 // In classic layout keep the exact 1044..1494 feel for core filters, while fitting PS5/PS4/In Progress/Sort cleanly.
 const filterChoices=libraryFilterOrder.map((opt,i)=>({
  id:`library-${opt.id}`,
  label:opt.label,
  width:opt.width,
  activate:()=>opt.id==="all"?resetFilters():applyFilter(opt.id),
  navigation:{
   nextFocusUp:"nav-games",
   nextFocusDown:list.length?`library-cover-${pos}`:`library-${opt.id}`,
   nextFocusLeft:i===0?`library-${opt.id}`:`library-${libraryFilterOrder[i-1].id}`,
   nextFocusRight:i===libraryFilterOrder.length-1?"library-sort":`library-${libraryFilterOrder[i+1].id}`,
  },
 }));

 return <FocusScope autoFocus={false} onAction={(a:string)=>{
  if(actions||photo)return false;
  if(a==="square-cancel"){setHoldProgress(null);return true;}
  if(a.startsWith("square-progress-")&&focusedKey?.startsWith("library-cover-")){
   const progress=Number(a.slice(16));
   if(Number.isFinite(progress))setHoldProgress(Math.max(0,Math.min(100,progress)));
   return true;
  }
  if(a==="square-hold"&&selected&&focusedKey?.startsWith("library-cover-")){setHoldProgress(null);if(preferences.haptic>=0)pulsePad(0);openPhoto(selected);return true;}
  if(a==="square"&&selected&&focusedKey?.startsWith("library-cover-")){if(preferences.sound>=0)playSectionTone(cue.record);setActions(selected);return true;}
  if(a==="triangle"){search();return true;}
  if(a==="l2"||a==="r2"){
   const stride=useShowcase?libCfg.pageStride:cfg.pageStride;
   move(pos+(a==="r2"?stride:-stride));
   return true;
  }
  if(focusedKey?.startsWith("library-cover-")){
   if(useShowcase&&(a==="left"||a==="right"||a==="up"||a==="down")){
    const next=resolveLibraryMove(libLayoutId,pos,list.length,a);
    if(next===null)focus(`library-${libFilter}`);
    else if(next!==pos)move(next);
    return true;
   }
   if(isRail){
    if(a==="right"){if(pos+1<list.length)move(pos+1);return true;}
    if(a==="left"){if(pos>0)move(pos-1);return true;}
    if(a==="up"){focus(`library-${libFilter}`);return true;}
    return true;
   }
   if(isVertical){
    if(a==="down"){if(pos+1<list.length)move(pos+1);return true;}
    if(a==="up"){if(pos>0)move(pos-1);else focus(`library-${libFilter}`);return true;}
    return true;
   }
   if(a==="right"){if(pos%cols<cols-1&&pos+1<list.length)move(pos+1);return true;}
   if(a==="left"){if(pos%cols>0)move(pos-1);return true;}
   if(a==="down"){if(Math.floor(pos/cols)<Math.floor((list.length-1)/cols))move(Math.min(pos+cols,list.length-1));return true;}
   if(a==="up"){if(pos>=cols)move(pos-cols);else focus(`library-${libFilter}`);return true;}
  }else if(list.length&&a==="down"&&focusedKey?.startsWith("library-")){
   focusCover.current=true;
   focus(`library-cover-${pos}`);
   return true;
  }
  return false;
 }}>
  <Box w={1600} h={900} c={p.bg}>
   <ArtworkActivity active={!photo}>
   <ConsoleHeader p={p} s={s} page="games" home={false} go={go} search={search} library libraryTarget={list.length?`library-cover-${pos}`:"library-all"}/>
   <Box x={!useShowcase&&cfg.id==="classic"?180:48} y={96} w={460}>
    <Label size={36} bold color={p.ink}>Sua biblioteca</Label>
    <Label size={16} color={p.muted} style={{marginTop:4}}>
     {list.length} jogos{query?` · “${query}”`:""}{useShowcase?` · ${libCfg.name}`:""}
    </Label>
   </Box>
   <Box x={!useShowcase&&cfg.id==="classic"?668:564} y={120} w={!useShowcase&&cfg.id==="classic"?830:988}>
    <View style={{flexDirection:"row",gap:10,alignItems:"center",justifyContent:"flex-end"}}>
     <SelectionRail p={p} distinctFocus radius={cardRadius(shape,24)} height={44} gap={8} selected={`library-${libFilter}`} choices={filterChoices}/>
     <Button p={p} focusKey="library-sort" label={`Sort: ${sortLabel}`}
      nextFocusLeft="library-in_progress" nextFocusRight="library-search" nextFocusUp="nav-games"
      nextFocusDown={list.length?`library-cover-${pos}`:"library-sort"}
      onPress={cycleSort}
      style={{height:44,paddingTop:0,paddingBottom:0,paddingLeft:14,paddingRight:14,borderRadius:cardRadius(shape,22),backgroundColor:p.soft,borderWidth:1,borderColor:p.line,gap:6}}>
      <Icon name="chart" size={16} color={p.accent}/>
      <Label translate={false} size={13} bold color={p.ink} lines={1}>{sortLabel}</Label>
     </Button>
     <Button p={p} focusKey="library-search" nextFocusLeft="library-sort" nextFocusRight={query?"library-clear-search":"library-search"} nextFocusUp="nav-search" nextFocusDown={list.length?`library-cover-${pos}`:"library-search"}
      label="Buscar jogo" onPress={search} style={{height:44,borderRadius:cardRadius(shape,22)}}><Icon name="search" size={18} color={p.ink}/></Button>
     {query?<Button p={p} focusKey="library-clear-search" label="Limpar busca"
      nextFocusLeft="library-search" nextFocusRight="library-clear-search" nextFocusUp="nav-search"
      nextFocusDown={list.length?`library-cover-${pos}`:"library-clear-search"}
      onPress={()=>{focus("library-all");resetFilters();}} style={{height:44,borderRadius:cardRadius(shape,22),backgroundColor:p.soft}}>
      <Icon name="close" size={16} color={p.muted}/><Label color={p.ink} size={14}>Limpar busca</Label>
     </Button>:null}
    </View>
   </Box>

   <Box x={stageX} y={stageY} w={stageW} h={stageH} style={{overflow:"hidden"}}>
    {libLayoutId!=="classic_grid"?(
     <LibraryShowcaseLayout
      layoutId={libLayoutId}
      p={p}
      list={list}
      visible={visible}
      start={start}
      pos={pos}
      selected={selected}
      platinum={platinum}
      trophies={s.trophies}
      shape={shape}
      playFmt={playFmt}
      libFilter={libFilter}
      focusedKey={focusedKey}
      holdProgress={holdProgress}
      stageW={stageW}
      stageH={stageH}
      select={select}
      open={open}
     />
    ):<>
    {/* === XMB SPLIT-VIEW (Left List + Live Right Showcase Panel) === */}
    {cfg.libraryMode==="split"?<>
     <View style={{width:576,height:stageH,position:"relative"}}>
      {visible.map((entry,i)=>{
       const game=selected&&entry.id===selected.id?selected:entry;
       const n=start+i,isSel=n===pos;
       const hasPlat=platinum.has(game.id);
       return <View key={game.id} focusable focusKey={`library-cover-${n}`}
        nextFocusUp={n===0?`library-${libFilter}`:`library-cover-${n-1}`}
        nextFocusDown={n+1<list.length?`library-cover-${n+1}`:`library-cover-${n}`}
        nextFocusLeft={`library-cover-${n}`} nextFocusRight={`library-cover-${n}`}
        onFocus={()=>{if(n!==pos)select(n);}} onPress={()=>{setIndex(n);open(game);}}
        accessibilityLabel={`Abrir registro de ${game.title}`}
        style={{position:"absolute",left:4,top:8+i*92,width:568,height:82,borderRadius:rTile,padding:8,flexDirection:"row",alignItems:"center",gap:12,backgroundColor:isSel?p.soft:p.card,borderWidth:isSel?2:1,borderColor:isSel?p.accent:p.line}}>
        <Artwork game={game} width={62} height={62} fit="cover" radius={rCover}/>
        <View style={{flex:1,minWidth:0,gap:3}}>
         <Label translate={false} size={16} bold color={p.ink} lines={1}>{game.title}</Label>
         <Label translate={false} size={13} color={p.muted} lines={1}>{gameHours(game,playFmt)}</Label>
        </View>
        {hasPlat?<Icon name="trophy" size={16} color={tierColor.platinum}/>:null}
        <Label translate={false} size={17} bold color={p.accent}>{game.total>0?`${percent(game)}%`:"—"}</Label>
       </View>;
      })}
     </View>
     {selected?<Box x={604} y={8} w={900} h={644} c={p.card} style={{borderWidth:1,borderColor:p.line,borderRadius:cardRadius(shape,16),padding:24}}>
      <View style={{gap:14}}>
       <View style={{flexDirection:"row",gap:22,alignItems:"center"}}>
        <Artwork game={selected} width={220} height={220} fit="cover" radius={rTile}/>
        <View style={{flex:1,minWidth:0,gap:8}}>
         <View style={{flexDirection:"row",alignItems:"center",gap:8}}>
          <View style={{paddingLeft:10,paddingRight:10,paddingTop:2,paddingBottom:2,backgroundColor:p.soft,borderRadius:rBadge}}>
           <Label translate={false} size={12} bold color={p.accent}>{selected.platform}</Label>
          </View>
          {platinum.has(selected.id)?<View style={{paddingLeft:10,paddingRight:10,paddingTop:2,paddingBottom:2,backgroundColor:"#071426D8",borderRadius:rBadge}}><Label translate={false} size={12} bold color={tierColor.platinum}>PLATINUM</Label></View>:null}
         </View>
         <Label translate={false} size={32} bold color={p.ink} lines={2}>{selected.title}</Label>
         <Label translate={false} size={18} color={p.muted} lines={1}>{gameHours(selected,playFmt)}</Label>
         {selected.lastPlayed&&sortKeyDate(selected.lastPlayed)?<Label translate={false} size={14} color={p.muted}>Last played: {sortKeyDate(selected.lastPlayed)}</Label>:null}
        </View>
       </View>
       <View style={{height:1,backgroundColor:p.line}}/>
       <View style={{flexDirection:"row",justifyContent:"space-between",alignItems:"center"}}>
        <Label translate={false} size={18} bold color={p.ink}>Trophy Progress · {trophyCount(selected)}</Label>
        <Label translate={false} size={28} bold color={p.accent}>{selected.total>0?`${percent(selected)}%`:"—"}</Label>
       </View>
       <Progress p={p} value={percent(selected)} width={850} height={10}/>
       <View style={{flexDirection:"row",gap:16,marginTop:4}}>
        {(["platinum","gold","silver","bronze"] as const).map(tier=>{
         const cnt=selected.trophyCounts?.[tier]??s.trophies.filter(t=>t.gameId===selected.id&&t.earned&&t.stateKnown!==false&&t.tier===tier).length;
         return <View key={tier} style={{flex:1,backgroundColor:p.bg,borderWidth:1,borderColor:p.line,borderRadius:rTile,padding:14,alignItems:"center",gap:4}}>
          <Icon name="trophy" size={24} color={tierColor[tier]}/>
          <Label translate={false} size={24} bold color={p.ink}>{cnt}</Label>
          <Label translate={false} size={11} color={p.muted}>{tier.toUpperCase()}</Label>
         </View>;
        })}
       </View>
       <Label translate={false} size={14} color={p.muted} style={{marginTop:4}}>Press X to open full game summary · □ for Trophy / Photo / Hide actions</Label>
      </View>
     </Box>:null}
    </>:null}

    {/* === COMPACT LIST PRO (Full-width aligned rows for 100+ games) === */}
    {cfg.libraryMode==="list"?<View style={{width:stageW,height:stageH,position:"relative"}}>
     {visible.map((entry,i)=>{
      const game=selected&&entry.id===selected.id?selected:entry;
      const n=start+i,isSel=n===pos;
      const hasPlat=platinum.has(game.id);
      return <View key={game.id} focusable focusKey={`library-cover-${n}`}
       nextFocusUp={n===0?`library-${libFilter}`:`library-cover-${n-1}`}
       nextFocusDown={n+1<list.length?`library-cover-${n+1}`:`library-cover-${n}`}
       nextFocusLeft={`library-cover-${n}`} nextFocusRight={`library-cover-${n}`}
       onFocus={()=>{if(n!==pos)select(n);}} onPress={()=>{setIndex(n);open(game);}}
       accessibilityLabel={`Abrir registro de ${game.title}`}
       style={{position:"absolute",left:10,top:8+i*80,width:1484,height:72,borderRadius:rTile,padding:9,flexDirection:"row",alignItems:"center",gap:14,backgroundColor:isSel?p.soft:p.card,borderWidth:isSel?2:1,borderColor:isSel?p.accent:p.line}}>
       <Artwork game={game} width={54} height={54} fit="cover" radius={rCover}/>
       <View style={{width:440}}>
        <Label translate={false} size={17} bold color={p.ink} lines={1}>{game.title}</Label>
       </View>
       <View style={{width:62,paddingTop:3,paddingBottom:3,backgroundColor:p.bg,borderRadius:rBadge,borderWidth:1,borderColor:p.line,alignItems:"center"}}>
        <Label translate={false} size={12} bold color={p.accent}>{game.platform}</Label>
       </View>
       <View style={{width:290}}>
        <Label translate={false} size={14} color={p.muted} lines={1}>{gameHours(game,playFmt)}</Label>
       </View>
       <View style={{width:128,flexDirection:"row",alignItems:"center",gap:5}}>
        {hasPlat?<Icon name="trophy" size={15} color={tierColor.platinum}/>:null}
        <Label translate={false} size={14} color={p.ink} lines={1}>{trophyCount(game)}</Label>
       </View>
       <Progress p={p} value={percent(game)} width={268} height={8}/>
       <Label translate={false} size={17} bold color={hasPlat?tierColor.platinum:p.accent} style={{width:68,textAlign:"right"}}>{game.total>0?`${percent(game)}%`:"—"}</Label>
      </View>;
     })}
    </View>:null}

    {/* === HORIZONTAL RAIL (PS5 Horizon & Switch Minimal) === */}
    {isRail?<>
     {visible.map((entry,i)=>{
      const game=selected&&entry.id===selected.id?selected:entry;
      const n=start+i,isSel=n===pos;
      const hasPlat=platinum.has(game.id);
      const cellW=Math.floor((stageW-28-(cfg.visibleCount-1)*24)/cfg.visibleCount);
      const focusBoost=isSel&&cfg.id==="horizon"?24:0;
      const sz=Math.min(cfg.artW,cellW)+focusBoost;
      const x=14+i*(cellW+24)+Math.floor((cellW-sz)/2);
      const y=(cfg.id==="switch"?110:86)-Math.floor(focusBoost/2);
      return <View key={game.id} focusable focusKey={`library-cover-${n}`}
       nextFocusUp={`library-${libFilter}`} nextFocusDown={`library-cover-${n}`}
       nextFocusLeft={n>0?`library-cover-${n-1}`:`library-cover-${n}`}
       nextFocusRight={n+1<list.length?`library-cover-${n+1}`:`library-cover-${n}`}
       onFocus={()=>{if(n!==pos)select(n);}} onPress={()=>{setIndex(n);open(game);}}
       accessibilityLabel={`Abrir registro de ${game.title}`}
       style={{position:"absolute",left:x,top:y,width:sz+12,height:sz+12,padding:4,borderRadius:cardRadius(shape,16),borderWidth:isSel?4:1,borderColor:isSel?p.accent:p.line,backgroundColor:isSel?p.soft:p.card,alignItems:"center",justifyContent:"center"}}>
       <Artwork game={game} width={sz} height={sz} fit={cfg.fit??"cover"} radius={cardRadius(shape,11)}/>
       {hasPlat?<Box x={sz-26} y={10} w={28} h={28} c="#071426D8" style={{borderRadius:cardRadius(shape,14),alignItems:"center",justifyContent:"center"}}><Icon name="trophy" size={15} color="#9CC7FF"/></Box>:null}
       {isSel&&holdProgress!==null?<Box x={Math.floor(sz/2)-32} y={Math.floor(sz/2)-32} w={76} h={76} c="#071426E8" style={{borderRadius:38,alignItems:"center",justifyContent:"center",pointerEvents:"none"}}>
        <Svg width={60} height={60} viewBox="0 0 60 60"><Circle cx={30} cy={30} r={27} fill="none" stroke="#FFFFFF44" strokeWidth={3}/>
         {holdProgress>0?<Path d={ringPath(60,holdProgress/100)} fill="none" stroke="#FFFFFF" strokeWidth={3}/>:null}
        </Svg>
        <Box x={24} y={25}><Icon name="square" size={28} color="#FFFFFF"/></Box>
       </Box>:null}
      </View>;
     })}
     {selected?<Box x={14} y={448} w={stageW-28} h={168} c={p.card} style={{borderWidth:1,borderColor:p.line,borderRadius:cardRadius(shape,16),padding:22}}>
      <View style={{flexDirection:"row",alignItems:"center",justifyContent:"space-between",gap:20}}>
       <View style={{flex:1,minWidth:0,gap:8}}>
        <View style={{flexDirection:"row",alignItems:"center",gap:10}}>
         <View style={{paddingLeft:10,paddingRight:10,paddingTop:2,paddingBottom:2,backgroundColor:p.soft,borderRadius:rBadge}}><Label translate={false} size={12} bold color={p.accent}>{selected.platform}</Label></View>
         <View style={{paddingLeft:10,paddingRight:10,paddingTop:2,paddingBottom:2,backgroundColor:p.bg,borderRadius:rBadge,borderWidth:1,borderColor:p.line}}><Label translate={false} size={13} color={p.ink} lines={1}>{gameHours(selected,playFmt)}</Label></View>
        </View>
        <Label translate={false} size={34} bold color={p.ink} lines={1}>{selected.title}</Label>
        <View style={{flexDirection:"row",alignItems:"center",gap:14}}>
         <Progress p={p} value={percent(selected)} width={560} height={9}/>
         <Label translate={false} size={17} bold color={p.accent}>{trophyCount(selected)} · {percent(selected)}%</Label>
        </View>
       </View>
       <Label translate={false} size={14} color={p.muted}>X Open · □ Actions · L2/R2 Page</Label>
      </View>
     </Box>:null}
    </>:null}

    {/* === GRIDS (Classic 4-col, Steam Deck 5-col, Bento 5-col, Cinema 3-col, Trophy Hunter 4-col, Collector's Wall 6-col) === */}
    {cfg.libraryMode==="grid"?<View style={{position:"absolute",left:0,top:-Math.floor(start/cols)*gridStep,width:stageW,height:stageH+Math.floor(start/cols)*gridStep}}>
     {list.slice(gridStart,start+cfg.visibleCount).map((entry,i)=>{
      const game=selected&&entry.id===selected.id?selected:entry;
      const n=gridStart+i,col=i%cols,row=Math.floor(n/cols);
      const isSel=n===pos;
      const hasPlat=platinum.has(game.id);
      const showText=!hideUnfocusedStats||isSel;
      const cardX=cfg.id==="classic"?14+col*330:cfg.startX+col*Math.floor((stageW-cfg.startX*2)/cols);
      const cardW=cfg.id==="classic"?228:Math.floor((stageW-cfg.startX*2)/cols)-12;
      const artW=cfg.id==="classic"?216:cardW-12;
      const artH=cfg.id==="classic"?216:cfg.artH;
      const cardY=cfg.id==="classic"?10+row*316:cfg.startY+row*cfg.rowGap;
      const cardH=cfg.id==="classic"?329:cfg.cardH;
      return <View key={game.id} focusable focusKey={`library-cover-${n}`}
       nextFocusUp={n<cols?`library-${libFilter}`:`library-cover-${n}`}
       nextFocusDown={`library-cover-${n}`}
       nextFocusLeft={col?`library-cover-${n-1}`:`library-cover-${n}`}
       nextFocusRight={col<cols-1&&n+1<start+visible.length?`library-cover-${n+1}`:`library-cover-${n}`}
       onFocus={()=>{if(n!==pos)select(n);}} onPress={()=>{setIndex(n);open(game);}}
       accessibilityLabel={`Abrir registro de ${game.title}`}
       style={{position:"absolute",left:cardX,top:cardY,width:cardW,height:cardH,padding:0,backgroundColor:"transparent"}}>
       <Box w={cardW} h={artH+12} style={{borderRadius:rTile,overflow:"hidden"}}>
        <Box x={6} y={6}><Artwork game={game} width={artW} height={artH} fit={cfg.fit??"contain"} radius={rCover}/></Box>
        {hasPlat?<Box x={artW-26} y={14} w={30} h={30} c="#071426D8" style={{borderRadius:cardRadius(shape,15),alignItems:"center",justifyContent:"center"}}><Icon name="trophy" size={16} color="#9CC7FF"/></Box>:null}
        {cfg.showBarFused&&game.total>0?<Box x={6} y={artH} w={artW} h={6}><Progress p={p} value={percent(game)} width={artW} height={6}/></Box>:null}
       </Box>
       {isSel&&holdProgress!==null?<Box x={Math.floor((cardW-76)/2)} y={Math.floor((artH-64)/2)} w={76} h={76} c="#071426E8"
        style={{borderRadius:38,alignItems:"center",justifyContent:"center",pointerEvents:"none"}}>
        <Svg width={60} height={60} viewBox="0 0 60 60"><Circle cx={30} cy={30} r={27} fill="none" stroke="#FFFFFF44" strokeWidth={3}/>
         {holdProgress>0?<Path d={ringPath(60,holdProgress/100)} fill="none" stroke="#FFFFFF" strokeWidth={3}/>:null}
        </Svg>
        <Box x={24} y={25}><Icon name="square" size={28} color="#FFFFFF"/></Box>
       </Box>:null}
       {showText&&cfg.id!=="collectors_wall"?<Box x={6} y={artH+18} w={artW} h={84} style={{overflow:"hidden"}}>
        <Label translate={false} size={cfg.id==="cinema"?20:17} bold color={p.ink} lines={1} style={{width:artW}}>{game.title}</Label>
        <Box y={cfg.id==="classic"?31:28} w={artW}><View style={{flexDirection:"row",gap:6,alignItems:"center"}}><Icon name="clock" size={15} color={p.muted}/><Label translate={false} size={cfg.id==="classic"?14:13} color={p.muted} lines={1} style={{maxWidth:artW-22}}>{gameHours(game,playFmt)}</Label></View></Box>
        <Box y={cfg.id==="classic"?55:50} w={Math.max(80,artW-76)}><View style={{flexDirection:"row",gap:5,alignItems:"center"}}><Icon name="trophy" size={15} color={cfg.trophySpotlight&&hasPlat?tierColor.platinum:p.muted}/><Label size={14} color={p.muted} lines={1}>{game.total?`${game.earned} / ${game.total}`:"—"}</Label>{game.trophiesKnown===false&&game.total>0?<Label size={11} color={p.muted}>parcial</Label>:null}</View></Box>
        {game.total>0?<Box x={artW-74} y={cfg.id==="classic"?52:47} w={74} h={26}><Label size={cfg.id==="classic"?20:18} bold color={cfg.trophySpotlight&&hasPlat?tierColor.platinum:p.accent} lines={1} style={{width:74,lineHeight:24,textAlign:"right"}}>{percent(game)}%</Label></Box>:null}
       </Box>:null}
       {showText&&cfg.id==="collectors_wall"?<Box x={6} y={artH-48} w={artW} h={54} c={p.backdropScrim} style={{paddingLeft:8,paddingRight:8,paddingTop:5,borderBottomLeftRadius:rCover,borderBottomRightRadius:rCover}}>
        <Label translate={false} size={12} bold color={p.ink} lines={1}>{game.title}</Label>
        <Label translate={false} size={11} color={p.accent} lines={1}>{game.total>0?`${percent(game)}%`:game.platform} · {gameHours(game,playFmt)}</Label>
       </Box>:null}
      </View>;
     })}
     {(()=>{
      const rel=pos-start;
      const col=rel%cols,row=Math.floor(pos/cols);
      const slideX=cfg.id==="classic"?17+col*330:cfg.startX+col*Math.floor((stageW-cfg.startX*2)/cols)+3;
      const slideW=cfg.id==="classic"?222:Math.floor((stageW-cfg.startX*2)/cols)-18;
      const slideH=cfg.id==="classic"?222:cfg.artH+6;
      const slideY=cfg.id==="classic"?13+row*316:cfg.startY+row*cfg.rowGap+3;
      return <Slide rect={{x:slideX,y:slideY,width:slideW,height:slideH}} border borderWidth={4} radius={cardRadius(shape,9)} color={p.accent} visible={!!selected&&!!focusedKey?.startsWith("library-cover-")} layer={2}/>;
     })()}
    </View>:null}
    </>}
   </Box>

   {!list.length?<Box x={244} y={300}><Empty p={p} title="Nenhum jogo neste filtro" subtitle="Volte a Todos ou faça outra busca."/></Box>:null}
   <Footer background={p.card} right={list.length?<Label size={14} color={p.muted}>{pos+1} de {list.length} jogos</Label>:undefined}>
    <ControlHint control="X" label={focusedKey?.startsWith("library-cover-")?"Abrir registro":"Selecionar"} color={p.muted}/>
    {focusedKey?.startsWith("library-cover-")?<ControlHint control="square" label="Ações" color={p.muted}/>:null}
    <ControlHint control="L2 / R2" label="Rolar lista" color={p.muted}/><ControlHint control="○" label="Voltar" color={p.muted}/>
    <ControlHint control="options" label="Sair" color={p.muted}/>
   </Footer>
   {actions?<Box w={1600} h={900} c="#07142699" style={{zIndex:40}}><FocusScope autoFocus trap onBack={()=>{closeActions();return true;}} onAction={(a:string)=>["l1","r1","l2","r2","square","triangle","touchpad"].includes(a)}>
    <Box x={540} y={220} w={520} h={430} c={p.card} style={{padding:36,borderRadius:cardRadius(shape,22),borderWidth:1,borderColor:p.line}}><Label translate={false} size={27} bold color={p.ink} lines={2}>{actions.title}</Label><Label size={16} color={p.muted} style={{marginTop:10,marginBottom:24}}>Ações do jogo</Label>
     {(!actions.custom||actions.total>0)?<Button p={p} focusKey="action-trophies" onPress={()=>{const g=actions;setActions(null);openTrophies(g);}}><Icon name="trophy" color={p.accent}/><Label color={p.ink}>Ver troféus</Label></Button>:null}
     <Button p={p} focusKey="action-photo" onPress={()=>openPhoto(actions)}><Icon name="image" color={p.accent}/><Label color={p.ink}>Modo foto</Label></Button>
     <Button p={p} focusKey="action-hide" onPress={()=>{
      const hiddenAt=list.findIndex(g=>g.id===actions.id);
      const at=hiddenAt>=0?hiddenAt:pos;
      const remaining=list.length-1;
      update({hiddenGames:[...preferences.hiddenGames,actions.id]});
      setIndex(remaining>0?Math.min(at,remaining-1):0);
      closeActions();
     }}><Icon name="close" color={p.muted}/><Label color={p.ink}>Ocultar este jogo no Play Hub</Label></Button>
     <Button p={p} onPress={closeActions}><Label color={p.muted}>Cancelar</Label></Button>
    </Box>
   </FocusScope></Box>:null}
   </ArtworkActivity>
   {photo?<PhotoMode game={photo} s={s} close={()=>{if(preferences.sound>=0)playSectionTone(cue.back);setPhoto(null);focusCover.current=true;}}/>:null}
  </Box>
 </FocusScope>;
}
