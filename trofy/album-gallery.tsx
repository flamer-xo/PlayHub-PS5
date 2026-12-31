import {GalleryCard} from "./gallery-card";
import {SelectionRail} from "./selection";
import {cue,playSectionTone,playTone,useExperience,useNavigationSound} from "./experience";
import {useEffect,useLayoutEffect,useMemo,useRef,useState} from "react";
import {FocusScope,View,useFocus,useNavigationEvents} from "@ps5-react/core";
import type {ScreenProps} from "./screens";
import {isVideoMemory,type Memory} from "./model";
import {galleryCounts,hasCollectionPage,isMediaIndexed,startMediaIndex,useGameMediaLibrary,useMediaIndexVersion} from "./collection-pages";
import {cancelPrefetchArtwork,prefetchArtwork} from "./original-art";
import {ConsoleHeader} from "./console-header";
import {Artwork,Box,Empty,Icon,Label} from "./ui";
import {translate} from "./i18n";
import {getGalleryGridLayout} from "./ui-config";

type MediaFilter="all"|"photo"|"video";
type Pane="sidebar"|"grid"|"filter";
const MEDIA_FILTERS:readonly MediaFilter[]=["all","photo","video"];
const FILTER_LABELS:Record<MediaFilter,string>={all:"Todos",photo:"Fotos",video:"Vídeos"};
const ALBUM_DEBOUNCE_MS=80;
const THUMB_DEBOUNCE_MS=80;
const PHOTO_PREDECODE_MS=100;

let selectedAlbum="";
let selectedFilter:MediaFilter="all";

export function AlbumGallery({p,s,go,search,show}:ScreenProps&{search:()=>void}){
 const {focus,focusedKey}=useFocus();
 const {preferences}=useExperience();
 const grid=getGalleryGridLayout(preferences.galleryGridLayout);
 const mediaIndexVersion=useMediaIndexVersion();
 const [album,setAlbum]=useState(()=>Math.max(0,s.games.findIndex(g=>g.id===selectedAlbum)));
 const [requested,setMediaFilter]=useState<MediaFilter>(selectedFilter);
 const index=Math.max(0,Math.min(album,s.games.length-1)),game=s.games[index],key=game?.id??"";
 const [settledKey,setSettledKey]=useState(key);
 const isCached=s.mode!=="live"||!key||hasCollectionPage("media",key,"");
 const queryKey=isCached?key:settledKey;
 const [itemIndex,setItemIndex]=useState(0);
 const [scrollRow,setScrollRow]=useState(0);
 const [pane,setPaneState]=useState<Pane>("sidebar");
 const paneRef=useRef<Pane>("sidebar");
 const current=useRef(key);
 const activeAlbum=useRef(index);
 const sidebarFocused=useRef(false);
 const pendingFocus=useRef<string>("");
 const explicit=useRef("");
 const pendingDown=useRef<{id:string;filter:MediaFilter;cols:number}|null>(null);

 function setPane(next:Pane){
  if(next!=="grid")pendingDown.current=null;
  paneRef.current=next;
  setPaneState(next);
 }

 const queryEnabled=s.mode==="live"&&!!key&&queryKey===key;
 const media=useGameMediaLibrary(key,queryEnabled);
 const allRows:Memory[]=useMemo(()=>{
  if(s.mode!=="live")return s.memories.filter(m=>m.gameId===key);
  if(queryKey!==key)return [];
  return media.memories;
 },[s.mode,s.memories,key,queryKey,media.memories]);

 const counts=galleryCounts(key);
 const countsKnown=s.mode!=="live"||counts.complete;
 const {totalCount,photoCount,videoCount,filteredRows,mediaFilter}=useMemo(()=>{
  let total=0,photos=0,videos=0;
  if(s.mode!=="live"){
   total=allRows.length;
   for(const m of allRows){if(isVideoMemory(m))videos++;else photos++;}
  }else{
   total=counts.total;
   photos=counts.photos;
   videos=counts.videos;
  }
  const hasFilterItems=requested==="all"?true:requested==="video"?videos>0:photos>0;
  // Reset empty filter automatically when switching to a game that has other media.
  const reset=explicit.current!==key&&requested!=="all"&&countsKnown&&!hasFilterItems&&total>0;
  const mediaFilter:MediaFilter=reset?"all":requested;
  const rows=mediaFilter==="all"?allRows:allRows.filter(m=>mediaFilter==="video"?isVideoMemory(m):!isVideoMemory(m));
  return {totalCount:total,photoCount:photos,videoCount:videos,filteredRows:rows,mediaFilter};
 },[s.mode,key,allRows,requested,countsKnown,counts.total,counts.photos,counts.videos]);

 const rows=filteredRows;
 const totalRows=Math.ceil(rows.length/grid.cols);
 const at=rows.length?Math.max(0,Math.min(itemIndex,rows.length-1)):0;
 const focusedRow=Math.floor(at/grid.cols);
 const maxStartRow=Math.max(0,totalRows-grid.rows);
 const startRow=Math.max(0,Math.min(maxStartRow,Math.max(focusedRow-(grid.rows-1),Math.min(scrollRow,focusedRow))));
 const visibleStart=startRow*grid.cols;
 const list=rows.slice(visibleStart,visibleStart+grid.perView);

 // Sidebar shows 4 games snapped deterministically (zero scrolling tween).
 const [windowStart,setWindowStart]=useState(()=>Math.max(0,index-3));
 const albumStart=Math.min(Math.max(0,s.games.length-4),Math.max(index-3,Math.min(windowStart,index)));
 const albums=s.games.slice(albumStart,albumStart+4);
 const albumId=(i:number)=>s.games[i]?"gallery-album-"+s.games[i].id:"__trofy-edge";
 const albumKey=`gallery-album-${key}`;
 const filterKey=`gallery-filter-${mediaFilter}`;
 const sidebarActive=pane==="sidebar"||!!focusedKey?.startsWith("gallery-album-");
 const inFilter=pane==="filter"||!!focusedKey?.startsWith("gallery-filter-");
 const thumbsEnabled=queryKey===key;

 // Keep active game/grid positions strictly reset on game switch.
 useEffect(()=>{
  if(current.current!==key){
   current.current=key;
   setItemIndex(0);
   setScrollRow(0);
   if(explicit.current!==key)explicit.current="";
  }
  selectedAlbum=key;
 },[key]);

 useEffect(()=>{
  if(s.mode!=="live"||!key||hasCollectionPage("media",key,"")){setSettledKey(key);return;}
  const timer=setTimeout(()=>setSettledKey(key),ALBUM_DEBOUNCE_MS);
  return ()=>clearTimeout(timer);
 },[key,s.mode,mediaIndexVersion]);

 // Debounce heavy background thumbnail prefetching (~80ms) while scrolling fast
 // so D-pad input stays 100% instant and never blocks on decode kickoffs.
 useEffect(()=>{
  if(s.mode!=="live"||!s.games.length)return;
  if(!isMediaIndexed())startMediaIndex();
  cancelPrefetchArtwork("mediaThumb");
  const timer=setTimeout(()=>{
   // Prioritize visible cards for the active game first.
   if(thumbsEnabled){
    const first=visibleStart+grid.perView;
    const activeSlice=rows.slice(first,first+grid.cols*2);
    for(const m of activeSlice){
     if(!m.artKey)prefetchArtwork("mediaThumb",m.id);
    }
   }
  },THUMB_DEBOUNCE_MS);
  return ()=>clearTimeout(timer);
 },[index,key,mediaFilter,s.mode,s.games.length,mediaIndexVersion,thumbsEnabled,visibleStart,grid.perView,grid.cols,rows.length]);

 // Speculative native 4K photo pre-decode on grid focus (~100ms rest).
 useEffect(()=>{
  if(s.mode!=="live"||pane!=="grid")return;
  const focused=rows[at];
  if(!focused||isVideoMemory(focused)||focused.artKey)return;
  const timer=setTimeout(()=>prefetchArtwork("photo",focused.id),PHOTO_PREDECODE_MS);
  return ()=>{clearTimeout(timer);cancelPrefetchArtwork("photo");};
 },[s.mode,pane,at,rows[at]?.id,rows[at]?.kind,rows[at]?.format,rows[at]?.artKey]);

 useEffect(()=>{selectedFilter=mediaFilter;if(mediaFilter!==requested)setMediaFilter(mediaFilter);},[mediaFilter,requested]);
 useNavigationSound(["gallery-album-","gallery-filter-","memory-"],`${key}:${mediaFilter}:${startRow}:${grid.id}`,true,true);

 // Keep scrollRow snapped in sync with grid layout changes or item changes.
 useEffect(()=>{
  if(scrollRow!==startRow)setScrollRow(startRow);
 },[startRow,scrollRow]);

 function focusTarget(targetKey:string){
  pendingFocus.current=targetKey;
  if(focus(targetKey))pendingFocus.current="";
 }

 function applyFilter(next:MediaFilter,fromShortcut=false){
  if(next===mediaFilter)return;
  cancelPrefetchArtwork("mediaThumb");
  if(fromShortcut)playTone(cue.key);
  pendingDown.current=null;
  explicit.current=key;
  setMediaFilter(next);
  setItemIndex(0);
  setScrollRow(0);
  if(fromShortcut&&paneRef.current==="grid")pendingFocus.current="__first-capture";
 }
 function cycleFilter(){
  const idx=MEDIA_FILTERS.indexOf(mediaFilter);
  applyFilter(MEDIA_FILTERS[(idx+1)%MEDIA_FILTERS.length],true);
 }
 function choose(next:number,requestFocus=true){
  if(!s.games.length)return;
  const n=Math.max(0,Math.min(s.games.length-1,next));
  if(n===activeAlbum.current){
   if(requestFocus){setPane("sidebar");focusTarget(albumId(n));}
   return;
  }
  cancelPrefetchArtwork("mediaThumb");
  activeAlbum.current=n;
  setItemIndex(0);
  setScrollRow(0);
  if(requestFocus){setPane("sidebar");pendingFocus.current=albumId(n);}
  setAlbum(n);
  setWindowStart(start=>Math.max(n-3,Math.min(start,n)));
 }
 function enterGrid(targetIdx=0){
  if(rows.length){
   const n=Math.max(0,Math.min(rows.length-1,targetIdx));
   const targetRow=Math.floor(n/grid.cols);
   setPane("grid");
   setItemIndex(n);
   setScrollRow(Math.max(0,Math.min(maxStartRow,Math.max(targetRow-(grid.rows-1),Math.min(scrollRow,targetRow)))));
   playSectionTone(cue.record);
   focusTarget(`memory-${rows[n].id}`);
  }else if(game){
   setPane("filter");
   playSectionTone(cue.record);
   focusTarget(filterKey);
  }
 }
 function backToSidebar(){
  setPane("sidebar");
  playSectionTone(cue.back);
  focusTarget(albumKey);
 }
 function moveGrid(delta:number){
  if(!rows.length)return;
  pendingDown.current=null;
  if(delta===grid.cols && focusedRow===totalRows-1 && (media.hasMore||media.loading)){
   pendingDown.current={id:rows[at].id,filter:mediaFilter,cols:grid.cols};
   media.requestNext?.();
   return;
  }
  if(delta===grid.cols && focusedRow===totalRows-1)return;
  const n=Math.max(0,Math.min(rows.length-1,at+delta));
  if(n===at){
   // Stay clamped strictly within the current game's grid — never switch games!
   focusTarget(`memory-${rows[at].id}`);
   return;
  }
  const targetRow=Math.floor(n/grid.cols);
  const nextStartRow=Math.max(0,Math.min(maxStartRow,Math.max(targetRow-(grid.rows-1),Math.min(startRow,targetRow))));
  setPane("grid");
  setItemIndex(n);
  setScrollRow(nextStartRow);
  focusTarget(`memory-${rows[n].id}`);
 }

 useEffect(()=>{
  // The cursor counts all captures. Demand is measured in matching tiles,
  // including while the filter pill owns focus or a page has zero matches.
  const short=rows.length<visibleStart+grid.perView+2*grid.cols;
  if(media.hasMore && (short || (pane==="grid" && focusedRow>=totalRows-2)))
   media.requestNext?.();
 },[pane,focusedRow,totalRows,visibleStart,rows.length,grid.cols,grid.perView,media.hasMore,media.requestNext]);

 useLayoutEffect(()=>{
  const pending=pendingDown.current;
  if(!pending)return;
  if(pane!=="grid"||rows[at]?.id!==pending.id||mediaFilter!==pending.filter||grid.cols!==pending.cols){
   pendingDown.current=null;
  }else if(focusedRow+1<totalRows){
   moveGrid(grid.cols);
  }else if(!media.hasMore&&!media.loading)pendingDown.current=null;
 },[pane,at,rows,mediaFilter,grid.cols,totalRows,media.hasMore,media.loading]);

 useLayoutEffect(()=>{
  activeAlbum.current=index;
  if(pendingFocus.current==="__first-capture"){
   if(rows[0]){if(focus(`memory-${rows[0].id}`))pendingFocus.current="";}
   else if(countsKnown){setPane("filter");if(focus(filterKey))pendingFocus.current="";}
   return;
  }
  if(pendingFocus.current&&focus(pendingFocus.current))pendingFocus.current="";
 },[key,albumStart,mediaFilter,startRow,at,rows.length,rows[at]?.id,filterKey,countsKnown,focus]);

 // D-pad input goes through the framework's move(), bypassing onAction.
 // An unresolved directional target emits "blocked" even at a window edge.
 function restoreSidebar(){
  if(paneRef.current!=="sidebar"||!game)return false;
  focusTarget(albumId(activeAlbum.current));
  return true;
 }
 useNavigationEvents(e=>{
  if(e.type!=="blocked")return;
  if(paneRef.current==="sidebar"&&sidebarFocused.current){
   if(e.direction==="down")choose(activeAlbum.current+1);
   else if(e.direction==="up")choose(activeAlbum.current-1);
   else if(e.direction==="right")enterGrid(0);
  }else if(paneRef.current==="filter"&&e.direction==="left"&&focusedKey==="gallery-filter-all"){
   backToSidebar();
  }else if(paneRef.current==="grid"&&focusedKey?.startsWith("memory-")){
   if(e.direction==="down")moveGrid(grid.cols);
   else if(e.direction==="up"){if(at>=grid.cols)moveGrid(-grid.cols);}
   else if(e.direction==="left"){if(at%grid.cols===0)backToSidebar();else moveGrid(-1);}
   else if(e.direction==="right"){if(at%grid.cols<grid.cols-1&&at+1<rows.length)moveGrid(1);}
  }
 });

 // Strictly right-anchored filter pills inside the 1104px header (ends at x=1512 <= 1520 TV safe area).
 const filterChoices=MEDIA_FILTERS.map((id,i)=>{
  const count=id==="all"?totalCount:id==="photo"?photoCount:videoCount;
  const base=translate(FILTER_LABELS[id]);
  const label=`${base} ${count}`;
  return {
   id:`gallery-filter-${id}`,
   label,
   literal:true,
   width:168,
   activate:()=>applyFilter(id),
   onFocus:()=>{if(!restoreSidebar())setPane("filter");},
   navigation:{
    nextFocusLeft:i===0?"__trofy-edge":`gallery-filter-${MEDIA_FILTERS[i-1]}`,
    nextFocusRight:i===MEDIA_FILTERS.length-1?`gallery-filter-${id}`:`gallery-filter-${MEDIA_FILTERS[i+1]}`,
    nextFocusUp:"nav-gallery",
    nextFocusDown:rows[0]?`memory-${rows[0].id}`:`gallery-filter-${id}`,
   },
  };
 });

 const activeFilterCount=mediaFilter==="video"?videoCount:mediaFilter==="photo"?photoCount:totalCount;
 const filterLoading=s.mode==="live"&&!rows.length&&!media.error&&(media.loading||media.hasMore||(countsKnown&&activeFilterCount>0));
 const emptyTitle=media.error&&!rows.length
  ?"Não foi possível consultar as capturas."
  :s.mode==="live"&&(!countsKnown||filterLoading)&&!rows.length
  ?"Carregando capturas deste jogo…"
  :countsKnown&&totalCount===0
  ?"Nenhuma captura acessível para este jogo e perfil."
  :mediaFilter==="photo"
  ?"Nenhuma foto para este jogo."
  :"Nenhum vídeo para este jogo.";
 const emptySubtitle=media.error&&!rows.length
  ?"Volte ao álbum para consultar novamente."
  :countsKnown&&totalCount===0
  ?"Escolha outro jogo na lista ao lado."
  :"Use △ para trocar o filtro ou escolha outro jogo.";

 return <FocusScope autoFocus={false} onBack={()=>{
  if(paneRef.current==="grid"||paneRef.current==="filter"||focusedKey?.startsWith("memory-")||inFilter){
   backToSidebar();
   return true;
  }
  return false;
 }} onAction={(a:string)=>{
  if(a==="triangle"){cycleFilter();return true;}
  // Strict pane-isolated D-pad handling for grid so Down/Up/Left/Right can NEVER jump to another game.
  if(paneRef.current==="grid"||focusedKey?.startsWith("memory-")){
   if(a==="down"){moveGrid(grid.cols);return true;}
   if(a==="up"){if(at>=grid.cols)moveGrid(-grid.cols);return true;}
   if(a==="left"){if(at%grid.cols===0)backToSidebar();else moveGrid(-1);return true;}
   if(a==="right"){if(at%grid.cols<grid.cols-1&&at+1<rows.length)moveGrid(1);return true;}
   if(a==="l2"||a==="r2"){moveGrid(a==="r2"?grid.pageStride:-grid.pageStride);return true;}
   return false;
  }
  if(a==="l2"||a==="r2"){
   choose(activeAlbum.current+(a==="r2"?1:-1));
   return true;
  }
  if(paneRef.current==="sidebar"&&sidebarFocused.current){
   if(a==="down"){choose(activeAlbum.current+1);return true;}
   if(a==="up"){choose(activeAlbum.current-1);return true;}
   if(a==="right"){enterGrid(0);return true;}
  }
  return false;
 }}>
  <Box w={1600} h={872} c={p.bg}>
   <Box x={66} y={128} w={308}><Label size={40} bold color={p.ink}>Sua galeria</Label><Label size={17} color={p.muted} lines={2} style={{width:300,marginTop:12,lineHeight:25}}>Escolha um jogo e explore seus registros.</Label></Box>
   <Box x={56} y={262} w={300} h={432} style={{overflow:"hidden"}}>
    {albums.map((g,i)=>{
     const n=albumStart+i,id=albumId(n),isSelected=g.id===key;
     const highlight=isSelected&&sidebarActive;
     return <Box key={g.id} y={i*110} w={300} h={100}>
      {/* Active highlight strictly locked to this row's exact bounds (zero animated offset). */}
      {isSelected?<Box x={0} y={0} w={300} h={100} c={highlight?p.accent:p.banner} style={{borderRadius:15,pointerEvents:"none"}}/>:null}
      {isSelected&&!highlight?<Box x={0} y={14} w={4} h={72} c={p.accent} style={{borderRadius:2,pointerEvents:"none"}}/>:null}
      <View focusable focusKey={id} accessibilityLabel={g.title}
       onBlur={()=>{sidebarFocused.current=false;}}
       onFocus={()=>{
        sidebarFocused.current=true;
        // Strict pane isolation: never let an accidental focus bounce from the grid switch games.
        if(paneRef.current==="grid"||paneRef.current==="filter"){
         if(paneRef.current==="grid"&&rows[at])focus(`memory-${rows[at].id}`);
         return;
        }
        choose(n,false);
       }}
       onPress={()=>{choose(n);}}
       nextFocusUp="__trofy-edge"
       nextFocusDown="__trofy-edge"
       nextFocusLeft={id}
       nextFocusRight="__trofy-edge"
       style={{width:300,height:100,padding:10,gap:14,flexDirection:"row",alignItems:"center",backgroundColor:"transparent"}}>
       <Artwork game={g} width={76} height={76} fit="contain" radius={8}/>
       <Label translate={false} size={20} bold={isSelected} color={isSelected?(highlight?"#FFFFFF":p.accent):p.ink} lines={2} style={{width:182,lineHeight:25}}>{g.title}</Label>
      </View>
     </Box>;
    })}
   </Box>
   <Box x={70} y={824} w={350}><Label size={14} color={p.muted}>{s.games.length?`${index+1} de ${s.games.length} jogos · ↑ ↓ Escolher`:""}</Label></Box>
   <Box x={380} y={112} w={1160} h={746} c={p.card} style={{borderRadius:22}}>
    {/* Header: left-truncated game title + strictly right-anchored filter pills inside safe margin. */}
    <Box x={28} y={24} w={1104} h={64}>
     <Box x={0} y={0} w={560} h={64} style={{justifyContent:"center",overflow:"hidden"}}>
      <Label translate={false} size={28} bold color={p.ink} lines={1} style={{width:560}}>{game?.title??translate("Seus momentos")}</Label>
      <Label size={16} color={p.muted} lines={1} style={{width:560,marginTop:2}}>Fotos e clipes</Label>
     </Box>
     <Box x={584} y={14} w={520} h={36}>
      <SelectionRail p={p} choices={filterChoices} selected={filterKey} height={36} gap={8} radius={10} showConfirmed distinctFocus/>
     </Box>
    </Box>
    <Box x={22} y={86} w={1116} h={654} style={{overflow:"hidden"}}>
     {list.map((m,i)=>{
      const col=i%grid.cols,row=Math.floor(i/grid.cols);
      const absIdx=visibleStart+i;
      const x=grid.startX+col*(grid.cardW+grid.gapX);
      const y=grid.startY+row*(grid.cardH+grid.gapY);
      const upIdx=absIdx-grid.cols;
      const downIdx=absIdx+grid.cols;
      const leftKey=col>0?`memory-${list[i-1].id}`:"__trofy-edge";
      const rightKey=col<grid.cols-1&&list[i+1]?`memory-${list[i+1].id}`:`memory-${m.id}`;
      const upKey=upIdx>=0?`memory-${rows[upIdx].id}`:filterKey;
      const downKey=row+1<grid.rows&&Math.floor(absIdx/grid.cols)+1<totalRows
       ?`memory-${rows[Math.min(downIdx,rows.length-1)].id}`:"__trofy-edge";
      return <Box key={m.id} x={x} y={y} w={grid.cardW} h={grid.cardH}>
       <GalleryCard
        memory={m}
        width={grid.cardW}
        p={p}
        enabled={thumbsEnabled}
        radius={grid.radius}
        focusRingPad={grid.focusRingPad}
        pillScale={grid.pillScale}
        onPress={()=>show(m,rows)}
        onFocus={()=>{
         if(restoreSidebar())return;
         setPane("grid");
         if(itemIndex!==absIdx){pendingDown.current=null;setItemIndex(absIdx);}
        }}
        navigation={{nextFocusLeft:leftKey,nextFocusRight:rightKey,nextFocusUp:upKey,nextFocusDown:downKey}}
       />
      </Box>;
     })}
    </Box>
    {game&&!rows.length?<Box x={22} y={102} w={1116} h={410} c={p.bg} style={{alignItems:"center",justifyContent:"center",gap:12,borderRadius:16}}>
     <Icon name="image" size={46} color={p.accent}/>
     <Label size={23} bold color={p.ink}>{emptyTitle}</Label>
     {(media.error||(countsKnown&&!filterLoading))?<Label size={17} color={p.muted}>{emptySubtitle}</Label>:null}
    </Box>:null}
   </Box>
   {!s.games.length?<Box x={70} y={290}><Empty p={p} title="Nenhum jogo disponível" subtitle="A galeria usa os registros da sua coleção local."/></Box>:null}
   <ConsoleHeader p={p} s={s} page="gallery" home={false} go={go} search={search}/>
  </Box>
 </FocusScope>;
}
