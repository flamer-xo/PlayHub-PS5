import {GalleryCard} from "./gallery-card";
import {Ambient,useSceneFade,useOutgoingRow} from "./media-motion";
import {SelectionRail,Slide,motionOffset} from "./selection";
import {cue,playSectionTone,playTone,useExperience,useNavigationSound} from "./experience";
import {useEffect,useLayoutEffect,useMemo,useRef,useState} from "react";
import {FocusScope,View,motion,useFocus,useNavigationEvents} from "@ps5-react/core";
import type {ScreenProps} from "./screens";
import type {Memory} from "./model";
import {getIndexedMediaCounts,getIndexedMediaMemories,hasCollectionPage,isMediaIndexed,peekCollectionPage,startMediaIndex,useCollectionPage,useMediaIndexVersion} from "./collection-pages";
import {cancelPrefetchArtwork,prefetchArtwork} from "./original-art";
import {ConsoleHeader} from "./console-header";
import {Artwork,Box,Empty,Icon,Label} from "./ui";
import {translate} from "./i18n";

type MediaFilter="all"|"photo"|"video";
const MEDIA_FILTERS:readonly MediaFilter[]=["all","photo","video"];
const FILTER_LABELS:Record<MediaFilter,string>={all:"Todos",photo:"Fotos",video:"Vídeos"};
const ALBUM_DEBOUNCE_MS=120;
const NEIGHBOR_PREFETCH_LIMIT=6;

type Position={cursors:string[];counts:number[];batch:number;item:number};
let selectedAlbum="";
let selectedFilter:MediaFilter="all";
const initial=():Position=>({cursors:[""],counts:[],batch:0,item:0});

// Approved concept 3. Shared by PC and console; the existing header is reused.
// One selected album page, four visible captures plus one buffer row.
export function AlbumGallery({p,s,go,search,show}:ScreenProps&{search:()=>void}){
 const {focus,focusedKey}=useFocus();
 const {preferences}=useExperience();
 const mediaIndexVersion=useMediaIndexVersion();
 const [album,setAlbum]=useState(()=>Math.max(0,s.games.findIndex(g=>g.id===selectedAlbum)));
 const [requested,setMediaFilter]=useState<MediaFilter>(selectedFilter);
 const index=Math.max(0,Math.min(album,s.games.length-1)),game=s.games[index],key=game?.id??"";
 const [settledKey,setSettledKey]=useState(key);
 const isCached=s.mode!=="live"||!key||hasCollectionPage("media",key,"");
 const queryKey=isCached?key:settledKey;
 const [position,setPosition]=useState<Position>(initial);
 const current=useRef(key),target=useRef<"capture"|"album"|null>(null);
 // Use a game's own position synchronously, avoiding one request for the old
 // game's cursor when its selected album changes.
 const pos=current.current===key?position:initial();
 const queryCursor=pos.cursors[pos.batch]??"";
 const queryEnabled=s.mode==="live"&&!!key&&queryKey===key;
 const response=useCollectionPage("media",key,queryCursor,queryEnabled);
 const lastRows=useRef<{key:string;rows:Memory[]}>({key:"",rows:[]});
 const liveRows=(s.mode==="live"?response.value?.memories??null:s.memories);
 const allRows=useMemo(()=>{
  if(liveRows!==null){
   const next=liveRows.filter(m=>m.gameId===key);
   lastRows.current={key,rows:next};
   return next;
  }
  if(lastRows.current.key!==key)lastRows.current={key,rows:[]};
  return lastRows.current.rows;
 },[key,liveRows,mediaIndexVersion]);
 const indexedCounts=s.mode==="live"&&pos.batch===0?getIndexedMediaCounts(key):undefined;
 const explicit=useRef("");
 useSceneFade(key,preferences.motion);
 const {totalCount,photoCount,videoCount,filteredRows,mediaFilter}=useMemo(()=>{
  let photos=0,videos=0;
  for(const m of allRows){if(m.kind==="video")videos++;else photos++;}
  // Respect a deliberate empty filter in this album, reset it on a switch.
  const matches=requested==="video"?(indexedCounts?.videos??videos):(indexedCounts?.photos??photos);
  const reset=explicit.current!==key&&requested!=="all"&&!matches&&(indexedCounts?.total??allRows.length)>0
    &&(!!indexedCounts||!response.value?.mediaMore);
  const mediaFilter:MediaFilter=reset?"all":requested;
  const rows=mediaFilter==="all"?allRows:allRows.filter(m=>mediaFilter==="video"?m.kind==="video":m.kind!=="video");
  return {
   totalCount:indexedCounts?indexedCounts.total:allRows.length,
   photoCount:indexedCounts?indexedCounts.photos:photos,
   videoCount:indexedCounts?indexedCounts.videos:videos,
   filteredRows:rows,mediaFilter,
  };
 },[key,allRows,requested,response.value?.mediaMore,indexedCounts?.total,indexedCounts?.photos,indexedCounts?.videos]);
 const countsKnown=s.mode!=="live"||liveRows!==null||indexedCounts!==undefined;
 const rows=filteredRows;
 const at=Math.max(0,Math.min(pos.item,rows.length-1));
 const start=Math.max(0,Math.floor(at/2)-1)*2;
 // Keep the outgoing row alive during the tween, within the six-card cap.
 const buffer=useOutgoingRow(start,2,preferences.motion);
 const list=rows.slice(buffer,buffer+6);
 const [windowStart,setWindowStart]=useState(()=>Math.max(0,index-3));
 const albumStart=Math.min(Math.max(0,s.games.length-4),Math.max(index-3,Math.min(windowStart,index)));
 const renderStart=Math.max(0,albumStart-1);
 const albums=s.games.slice(renderStart,albumStart+5);
 const activeAlbum=useRef(index);
 const movingTo=useRef(s.games[index]?`gallery-album-${s.games[index].id}`:"");
 const albumId=(i:number)=>s.games[i]?"gallery-album-"+s.games[i].id:"__trofy-edge";
 const albumNext=(i:number)=>i>=albumStart&&i<albumStart+4?albumId(i):"__trofy-edge";
 const albumKey=`gallery-album-${key}`;
 const filterKey=`gallery-filter-${mediaFilter}`;
 const albumFocused=!!focusedKey?.startsWith("gallery-album-");
 const inFilter=!!focusedKey?.startsWith("gallery-filter-");
 const thumbsEnabled=queryKey===key;
 const more=!!response.value?.mediaMore&&!!response.value.mediaCursor&&response.value.mediaCursor!==pos.cursors[pos.batch]&&pos.cursors.length<64;
 function store(next:Position){setPosition(next);}
 useEffect(()=>{
  if(s.mode!=="live"||!key||hasCollectionPage("media",key,"")){setSettledKey(key);return;}
  const timer=setTimeout(()=>setSettledKey(key),ALBUM_DEBOUNCE_MS);
  return ()=>clearTimeout(timer);
 },[key,s.mode,mediaIndexVersion]);
 useEffect(()=>{
  if(current.current!==key){
   current.current=key;
   setPosition(initial());
  }
  selectedAlbum=key;
  if(explicit.current!==key)explicit.current="";
 },[key]);
 useEffect(()=>{
  // Cancel stale background thumbnail decodes for skipped games during fast
  // scrolling, then pre-decode adjacent games' first 4-6 thumbnails quietly.
  if(s.mode!=="live"||!s.games.length)return;
  if(!isMediaIndexed())startMediaIndex();
  cancelPrefetchArtwork("mediaThumb");
  const timer=setTimeout(()=>{
   const neighbors=[index+1,index-1,index+2];
   for(const ni of neighbors){
    if(ni<0||ni>=s.games.length)continue;
    const gid=s.games[ni].id;
    const cached=getIndexedMediaMemories(gid)??peekCollectionPage("media",gid,"")?.memories;
    if(!cached||!cached.length)continue;
    const filtered=mediaFilter==="all"?cached:cached.filter(m=>mediaFilter==="video"?m.kind==="video":m.kind!=="video");
    const picked=filtered.length?filtered:cached;
    for(const m of picked.slice(0,NEIGHBOR_PREFETCH_LIMIT)){
     if(!m.artKey)prefetchArtwork("mediaThumb",m.id);
    }
   }
  },0);
  return ()=>clearTimeout(timer);
 },[index,key,mediaFilter,s.mode,s.games.length,mediaIndexVersion]);
 useEffect(()=>{selectedFilter=mediaFilter;if(mediaFilter!==requested)setMediaFilter(mediaFilter);},[mediaFilter,requested]);
 useEffect(()=>{if(rows.length&&pos.counts[pos.batch]!==rows.length){const counts=[...pos.counts];counts[pos.batch]=rows.length;store({...pos,counts});}},[key,pos.batch,rows.length]);
 useNavigationSound(["gallery-album-","gallery-filter-","memory-"],`${key}:${mediaFilter}:${pos.batch}:${start}`,true,true);
 function applyFilter(next:MediaFilter,fromShortcut=false){
  if(next===mediaFilter)return;
  if(fromShortcut)playTone(cue.key);
  explicit.current=key;
  setMediaFilter(next);
  const reset=initial();
  store(reset);
  if(fromShortcut&&focusedKey?.startsWith("memory-"))target.current="capture";
 }
 function cycleFilter(){
  const idx=MEDIA_FILTERS.indexOf(mediaFilter);
  applyFilter(MEDIA_FILTERS[(idx+1)%MEDIA_FILTERS.length],true);
 }
 function choose(next:number,requestFocus=true){
  if(!s.games.length)return;
  const n=Math.max(0,Math.min(s.games.length-1,next));
  if(n===activeAlbum.current)return;
  activeAlbum.current=n;
  if(requestFocus)movingTo.current=albumId(n);
  setAlbum(n);
  setWindowStart(start=>Math.max(n-3,Math.min(start,n)));
 }
 function enter(){
  if(rows[at]){playSectionTone(cue.record);focus("memory-"+rows[at].id);}
  else if(game){playSectionTone(cue.record);focus(filterKey);}
 }
 function move(delta:number){
  const next=at+delta;
  if(next>=rows.length&&more){const cursors=pos.cursors.slice(0,pos.batch+1);cursors.push(response.value!.mediaCursor!);store({...pos,cursors,batch:pos.batch+1,item:0});target.current="capture";return;}
  if(next<0&&pos.batch>0){store({...pos,batch:pos.batch-1,item:Math.max(0,(pos.counts[pos.batch-1]??2)-2+at%2)});target.current="capture";return;}
  if(rows.length){const n=Math.max(0,Math.min(rows.length-1,next));store({...pos,item:n});target.current="capture";focus(`memory-${rows[n].id}`);}
 }
 useLayoutEffect(()=>{
  activeAlbum.current=index;
  if(movingTo.current&&focus(movingTo.current))movingTo.current="";
  if(target.current==="capture"&&(s.mode!=="live"||liveRows!==null)){
   if(rows[at]&&focus("memory-"+rows[at].id))target.current=null;
   else if(!rows.length){focus(filterKey);target.current=null;}
  }
 },[key,albumStart,mediaFilter,pos.batch,start,at,rows.length,rows[at]?.id,liveRows,filterKey,focus]);
 useNavigationEvents(e=>{
  if(e.type!=="blocked")return;
  if(focusedKey?.startsWith("gallery-album-")){
   if(e.direction==="down")choose(activeAlbum.current+1);
   if(e.direction==="up"&&activeAlbum.current>0)choose(activeAlbum.current-1);
  }else if(focusedKey?.startsWith("memory-")){
   if(e.direction==="down")move(2);
   if(e.direction==="up"){if(at>=2||pos.batch>0)move(-2);}
  }
 });
 const filterChoices=MEDIA_FILTERS.map((id,i)=>{
  const count=id==="all"?totalCount:id==="photo"?photoCount:videoCount;
  const base=translate(FILTER_LABELS[id]);
  const label=countsKnown?`${base} ${count}`:base;
  return {
   id:`gallery-filter-${id}`,
   label,
   literal:true,
   width:168,
   activate:()=>applyFilter(id),
   navigation:{
    ...(i===0?{nextFocusLeft:albumKey}:{}),
    nextFocusUp:"nav-gallery",
    nextFocusDown:rows[0]?`memory-${rows[0].id}`:`gallery-filter-${id}`,
   },
  };
 });
 const emptyTitle=response.error
  ?"Não foi possível consultar as capturas."
  :s.mode==="live"&&!countsKnown
  ?"Carregando capturas deste jogo…"
  :totalCount===0
  ?"Nenhuma captura acessível para este jogo e perfil."
  :mediaFilter==="photo"
  ?"Nenhuma foto para este jogo."
  :"Nenhum vídeo para este jogo.";
 const emptySubtitle=response.error
  ?"Volte ao álbum para consultar novamente."
  :totalCount===0
  ?"Escolha outro jogo na lista ao lado."
  :"Use △ para trocar o filtro ou escolha outro jogo.";
 return <FocusScope autoFocus={false} onBack={()=>{
  if(focusedKey?.startsWith("memory-")||inFilter){playSectionTone(cue.back);focus(albumKey);return true;}
  return false;
 }} onAction={(a:string)=>{
  if(a==="triangle"){cycleFilter();return true;}
  if(a!=="l2"&&a!=="r2")return false;
  if(focusedKey?.startsWith("memory-"))move(a==="r2"?4:-4);
  else choose(activeAlbum.current+(a==="r2"?1:-1));
  return true;
 }}>
  <Box w={1600} h={872} c={p.bg}>
   <Ambient id={key} p={p} moving={preferences.motion}/>
   <Box x={66} y={128} w={308}><Label size={40} bold color={p.ink}>Sua galeria</Label><Label size={17} color={p.muted} lines={2} style={{width:300,marginTop:12,lineHeight:25}}>Escolha um jogo e explore seus registros.</Label></Box>
   <Box x={56} y={262} w={300} h={432} style={{overflow:"hidden"}}>
    <motion.View initial={false} animate={{y:motionOffset(-albumStart*110)}} transition={{type:"tween",duration:preferences.motion?.18:0,ease:"easeOut"}}
      style={{position:"absolute",top:0,left:0,width:300,height:(albumStart+5)*110}}>
     {game?<Slide rect={{x:0,y:index*110,width:300,height:100}} color={albumFocused?p.accent:p.banner} radius={15}/>:null}
     {albums.map((g,i)=>{
      const n=renderStart+i,id=albumId(n),visible=n>=albumStart&&n<albumStart+4,isSelected=g.id===key;
      return <Box key={g.id} y={n*110} w={300} h={100}>
       {isSelected&&!albumFocused?<Box x={0} y={14} w={4} h={72} c={p.accent} style={{borderRadius:2,pointerEvents:"none"}}/>:null}
       <View focusable={visible} focusKey={id} accessibilityLabel={g.title}
        onFocus={()=>{if(target.current==="capture"||inFilter)return;choose(n,false);}} onPress={()=>isSelected?enter():choose(n)}
        nextFocusUp={n===0?id:albumNext(n-1)} nextFocusDown={albumNext(n+1)}
        nextFocusLeft={id} nextFocusRight={rows[at]&&isSelected?"memory-"+rows[at].id:filterKey}
        style={{width:300,height:100,padding:10,gap:14,flexDirection:"row",alignItems:"center",backgroundColor:"transparent"}}>
        <Artwork game={g} width={76} height={76} fit="contain" radius={8}/>
        <Label translate={false} size={20} bold={isSelected} color={isSelected?(albumFocused?"#FFFFFF":p.accent):p.ink} lines={2} style={{width:182,lineHeight:25}}>{g.title}</Label>
       </View>
      </Box>;
     })}
    </motion.View>
   </Box>
   <Box x={70} y={824} w={350}><Label size={14} color={p.muted}>{s.games.length?`${index+1} de ${s.games.length} jogos · ↑ ↓ Escolher`:""}</Label></Box>
   <Box x={380} y={112} w={1160} h={746} c={p.card} style={{borderRadius:22}}>
    <Box x={28} y={24} w={1104} h={64}>
     <View style={{width:1104,height:64,flexDirection:"row",alignItems:"center",justifyContent:"space-between",gap:20}}>
      <View style={{width:540}}>
       <Label translate={false} size={28} bold color={p.ink} lines={1}>{game?.title??translate("Seus momentos")}</Label>
       <Label size={16} color={p.muted} style={{marginTop:4}}>Fotos e clipes</Label>
      </View>
      <Box x={568} y={12} w={520} h={36}><SelectionRail p={p} choices={filterChoices} selected={filterKey} height={36} gap={8} radius={10} showConfirmed distinctFocus/></Box>
     </View>
    </Box>
    <Box x={22} y={86} w={1116} h={654} style={{overflow:"hidden"}}>
     <motion.View initial={false} animate={{y:motionOffset(-start/2*322)}}
       transition={{type:"tween",duration:preferences.motion?.16:0,ease:"easeOut"}}
       style={{position:"absolute",top:0,left:0,width:1116,height:654+start/2*322}}>
      {list.map((m,i)=><Box key={m.id} x={16+i%2*556} y={18+Math.floor((buffer+i)/2)*322} w={528} h={297}>
       <GalleryCard memory={m} width={528} p={p} enabled={thumbsEnabled} onPress={()=>show(m,rows)}
         onFocus={()=>{if(pos.item!==buffer+i)store({...pos,item:buffer+i});}}
         navigation={{nextFocusLeft:i%2?`memory-${list[i-1].id}`:albumKey,
           nextFocusRight:i%2===0&&list[i+1]?`memory-${list[i+1].id}`:`memory-${m.id}`,
           nextFocusUp:start===0&&i<2?filterKey:"__trofy-edge",nextFocusDown:"__trofy-edge"}}/>
      </Box>)}
     </motion.View>
    </Box>
    {game&&!rows.length?<Box x={22} y={102} w={1116} h={410} c={p.bg} style={{alignItems:"center",justifyContent:"center",gap:12,borderRadius:16}}>
     <Icon name="image" size={46} color={p.accent}/>
     <Label size={23} bold color={p.ink}>{emptyTitle}</Label>
     {(response.error||countsKnown)?<Label size={17} color={p.muted}>{emptySubtitle}</Label>:null}
    </Box>:null}
   </Box>
   {!s.games.length?<Box x={70} y={290}><Empty p={p} title="Nenhum jogo disponível" subtitle="A galeria usa os registros da sua coleção local."/></Box>:null}
   <ConsoleHeader p={p} s={s} page="gallery" home={false} go={go} search={search}/>
  </Box>
 </FocusScope>;
}
