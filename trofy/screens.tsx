import {useSceneFade} from "./media-motion";
import {GalleryCard} from "./gallery-card";
import {SelectionRail,Slide,motionOffset} from "./selection";
import {useExperience} from "./experience";
import {generatedGameDescription} from "./i18n";
import { useCollectionPage } from "./collection-pages";
import { View,FocusScope,motion,useFocus,useNavigationEvents } from "@ps5-react/core";
import { useEffect, useState,useRef,useLayoutEffect } from "react";
import {cue,playSectionTone,useNavigationSound} from "./experience";
import {prefetchArtwork} from "./original-art";
import {
  Artwork,
  Box,
  Button,
  Empty,
  GameMini,
  Icon,
  Label,
  MemoryTile,
  Panel,
  Pill,
  Progress,
  PhotoProgress,
  Title,
  TrophyStrip,
  TrophyArtwork,
  tierColor,
  tierLabels,
} from "./ui";
import type { Colors } from "./ui";
import type { Snapshot } from "./startup";
import type { Game, Memory, Trophy } from "./model";
import type { HomeArt } from "./home-art";
import { hours, percent, normalized, sessions, complete, gameHours, trophyCount, playedDate } from "./model";
export type Page =
  "home" | "games" | "trophies" | "gallery" | "activity" | "stats" | "settings" | "diagnostics";
export interface ScreenProps {
  p: Colors;
  s: Snapshot;
  go: (page: Page) => void;
  open: (game: Game) => void;
  show: (memory: Memory, list?: Memory[]) => void;
  inspect: (trophy: Trophy) => void;
  demo: () => void;
  momentLimit?: number;
  homeArt?: HomeArt;
  homeMomentPage?: number;
  setHomeMomentPage?: (page: number) => void;
  onPlaytimeChange?: (id: string, minutes: number, reset: boolean) => void;
  onEditPlaytime?: (game: Game) => void;
}
export function Games({
  p,
  s,
  open,
  filter,
  setFilter,
  libraryPage,
  setLibraryPage,
  query,
  search,
  clear,
}: ScreenProps & {
  libraryPage: number;
  setLibraryPage: (page: number) => void;
  filter: boolean;
  setFilter: (v: boolean) => void;
  query: string;
  search: () => void;
  clear: () => void;
}) {
  const list = s.games.filter(
    (g) =>
      (!filter || complete(g)) &&
      normalized(g.title).includes(normalized(query)),
  );
  return (
    <>
      <Title p={p}>Sua biblioteca</Title>
      <View style={{ flexDirection: "row", gap: 12, marginTop: 10 }}>
        <Pill
          p={p}
          label={`Todos · ${s.games.length}`}
          selected={!filter}
          onPress={() => setFilter(false)}
        />
        <Pill
          p={p}
          label="Platinados"
          selected={filter}
          onPress={() => setFilter(true)}
        />
        <Button p={p} onPress={search}>
          <Icon name="search" color={p.accent} />
          <Label color={p.accent}>
            {query ? `Busca: ${query}` : "Buscar jogo"}
          </Label>
        </Button>
        {query ? (
          <Button p={p} onPress={clear}>
            <Label color={p.muted}>Limpar busca</Label>
          </Button>
        ) : null}
      </View>
      <View
        style={{
          marginTop: 24,
          flexDirection: "row",
          flexWrap: "wrap",
          gap: 20,
        }}
      >
        {list.slice(libraryPage * 6, libraryPage * 6 + 6).map((g) => (
          <LibraryCard key={g.id} game={g} p={p} open={open} />
        ))}
      </View>
      {list.length > 6 ? <View style={{ flexDirection: "row", gap: 20, alignItems: "center", marginTop: 12 }}>
        <Button p={p} onPress={() => setLibraryPage(Math.max(0, libraryPage - 1))}><Label color={p.accent}>Anterior</Label></Button>
        <Label color={p.muted}>Página {libraryPage + 1} de {Math.ceil(list.length / 6)}</Label>
        <Button p={p} onPress={() => setLibraryPage(Math.min(Math.ceil(list.length / 6) - 1, libraryPage + 1))}><Label color={p.accent}>Próxima</Label></Button>
      </View> : null}
      {!list.length ? (
        <View style={{ marginTop: 90, alignItems: "center", gap: 10 }}>
          <Label color={p.ink} size={28} bold>
            Nenhum jogo encontrado
          </Label>
          <Label color={p.muted}>Tente outro nome ou mude o filtro.</Label>
        </View>
      ) : null}
    </>
  );
}
function LibraryCard({ game, p, open }: { game: Game; p: Colors; open: (g: Game) => void }) {
  const { preferences } = useExperience();
  const g = game; // Summary index already supplies every field used by this card.
  return <Button p={p} onPress={() => open(g)} label={`Abrir ${g.title}`}
    style={{ width: 416, height: 220, padding: 2, gap: 0, flexDirection: "column", alignItems: "stretch", borderRadius: 6 }}>
    <View style={{ width: 408, height: 154, position: "relative", overflow: "hidden" }}>
      <Artwork game={g} width={408} height={154} radius={0} fit="cover" />
      <PhotoProgress p={p} width={408} height={154} value={g.total > 0 ? g.earned / g.total : 0} />
    </View>
    <View style={{ width: 408, height: 58, paddingLeft: 12, paddingRight: 12, paddingTop: 5, backgroundColor: p.card, gap: 1 }}>
      <Label translate={false} size={18} bold color={p.ink} lines={1}>{g.title}</Label>
      <View style={{ flexDirection: "row", justifyContent: "space-between", alignItems: "center" }}>
        <Label size={14} color={p.muted} lines={1}>{gameHours(g, preferences.playtimeFormat)}</Label>
        <Label size={14} color={p.muted}>{trophyCount(g)}</Label>
        <Label size={14} bold color={p.accent}>{g.total ? `${percent(g)}%${g.trophiesKnown === false ? " · parcial" : ""}` : "—"}</Label>
      </View>
    </View>
  </Button>;
}
export function useTrophyWindow(s: Snapshot, game: Game | undefined, gameId: string, filter: string, index: number) {
  const allowed=s.games.filter(g=>game?g.id===game.id:gameId==="all"||g.id===gameId);
  const count=(g: Game)=>filter==="Todas"?g.total:filter==="Conquistadas"?g.earned:Math.max(0,g.total-g.earned-(g.unknownTrophies??0));
  const wanted: { game: Game; from: number; to: number }[]=[];let offset=0;
  for(const g of allowed){const length=count(g);if(offset<index*6+6&&offset+length>index*6)wanted.push({game:g,from:Math.max(0,index*6-offset),to:Math.min(length,index*6+6-offset)});offset+=length;}
  // Six rows can cross at most six games. Hooks stay in a fixed order.
  const id=(i:number)=>wanted[i]&&s.trophies.filter(t=>t.gameId===wanted[i].game.id).length<wanted[i].game.total?wanted[i].game.id:"";
  const a=useCollectionPage("game",id(0)),b=useCollectionPage("game",id(1)),c=useCollectionPage("game",id(2)),
    d=useCollectionPage("game",id(3)),e=useCollectionPage("game",id(4)),f=useCollectionPage("game",id(5));
  const sources=[a,b,c,d,e,f];
  const list=wanted.flatMap((range,i)=> (sources[i].value?.trophies??s.trophies).filter(t=>t.gameId===range.game.id&&
    (filter==="Todas"||(filter==="Conquistadas"?t.earned:!t.earned&&t.stateKnown!==false))).slice(range.from,range.to));
  return {list,total:offset,pending:!!globalThis.__trofyCollection&&sources.some((source,i)=>!!id(i)&&!source.value&&!source.error)};
}
export function Trophies({
  p,
  s,
  inspect,
  game,
  filter,
  setFilter,
  gameId,
  setGameId,
  index,
  setIndex,
}: ScreenProps & {
  game?: Game;
  filter: string;
  setFilter: (v: string) => void;
  gameId: string;
  setGameId: (v: string) => void;
  index: number;
  setIndex: (v: number) => void;
}) {
  useNavigationSound(["trophy-"],`${gameId}:${filter}:${index}`,true,true);
  const window = useTrophyWindow(s, game, gameId, filter, index);
  const list = window.list;
  const pages = Math.max(1, Math.ceil(window.total / 6));
  const {focus,focusedKey}=useFocus();
  const cardFocus=list.findIndex(t=>focusedKey==="trophy-card-"+t.id);
  const requestedFocus=useRef<string|null>(null);
  const {preferences}=useExperience();
  useSceneFade(gameId+":"+filter+":"+index,preferences.motion);
  const gamePosition=s.games.findIndex(g=>g.id===gameId);
  const [chipWindow,setChipWindow]=useState(()=>Math.max(0,gamePosition-4));
  const chipStart=Math.min(chipWindow,Math.max(0,s.games.length-5));
  const chipRenderStart=Math.max(0,chipStart-1);
  const gameCursor=useRef(gamePosition);
  const gameKey=(id:string)=>"trophy-game-"+id;
  const allKey=gameKey("all");
  const filterKey="trophy-filter-"+filter;
  const filterRowFocus=useRef(filterKey);
  if(focusedKey?.startsWith("trophy-filter-"))filterRowFocus.current=focusedKey;
  const filterEntry=filterRowFocus.current;
  const firstCard=list[0]?"trophy-card-"+list[0].id:undefined;
  const inGameRow=!!focusedKey?.startsWith("trophy-game-");
  const focusedGame=s.games.findIndex(g=>gameKey(g.id)===focusedKey);
  const gameRowFocus=useRef(allKey);
  if(inGameRow&&focusedKey)gameRowFocus.current=focusedKey;
  const chipKey=(i:number)=>i<0?allKey:i>=chipStart&&i<chipStart+5&&s.games[i]?gameKey(s.games[i].id):"__trofy-edge";
  const rememberedGame=s.games.findIndex(g=>gameKey(g.id)===gameRowFocus.current);
  const rowEntry=rememberedGame>=chipStart&&rememberedGame<chipStart+5?gameRowFocus.current:allKey;
  const highlightGame=inGameRow?focusedGame:-1;
  const revealChip=(next:number)=>setChipWindow(start=>next<0?0:Math.max(next-4,Math.min(start,next)));
  const choose=(id:string)=>{
    const next=s.games.findIndex(g=>g.id===id);
    if(gameCursor.current===next)return;
    gameCursor.current=next;
    revealChip(next);
    setGameId(id);setIndex(0);
  };
  const cycleGame=(delta:number)=>{
    const from=gameCursor.current;
    const next=Math.max(-1,Math.min(s.games.length-1,from+delta));
    if(next===from)return;
    const id=s.games[next]?.id??"all";
    if(inGameRow)requestedFocus.current=gameKey(id);
    choose(id);
  };
  const browseGame=(delta:number)=>{
    const next=focusedGame+delta;
    const item=s.games[next];
    if(!item)return;
    requestedFocus.current=gameKey(item.id);
    revealChip(next);
  };
  const changePage=(delta:number)=>{const next=Math.max(0,Math.min(pages-1,index+delta));if(next!==index){if(focusedKey?.startsWith("trophy-card-"))requestedFocus.current="first-trophy";setIndex(next);}};
  useNavigationEvents(e=>{
    if(e.type==="action"&&!e.handled&&!game&&focusedKey==="nav-trophies"&&(e.action==="l2"||e.action==="r2"))cycleGame(e.action==="r2"?1:-1);
    if(e.type==="blocked"&&cardFocus>=0){
      if(e.direction==="down"&&cardFocus>=list.length-2)changePage(1);
    }
    if(e.type==="blocked"&&!game&&focusedKey?.startsWith("trophy-game-")&&(e.direction==="left"||e.direction==="right"))browseGame(e.direction==="right"?1:-1);
  });
  useLayoutEffect(()=>{
    gameCursor.current=gamePosition;
    const target=requestedFocus.current;
    if(!target)return;
    const key=target==="first-trophy"?(list[0]?"trophy-card-"+list[0].id:""):target;
    if(key&&focus(key))requestedFocus.current=null;
  },[gamePosition,index,list[0]?.id,chipStart,focus]);
  return (
    <FocusScope autoFocus={false} onAction={(a:string)=>{
      if(a==="l2"||a==="r2"){
        const delta=a==="r2"?1:-1;
        if(game||focusedKey?.startsWith("trophy-card-"))changePage(delta);
        else cycleGame(delta);
        return true;
      }
      if(focusedKey?.startsWith("trophy-card-")){const at=list.findIndex(t=>`trophy-card-${t.id}`===focusedKey);if(a==="down"&&at>=list.length-2){changePage(1);return true;}}
      return false;
    }}>
      <Title p={p}>
        {game ? "Troféus do jogo" : "Sua coleção de conquistas"}
      </Title>
      <View style={{ flexDirection: "row", gap: 10, marginTop: 8 }}>
        <SelectionRail p={p} showConfirmed focusOnly selected={filterKey} choices={["Todas","Conquistadas","A conquistar"].map(f=>({
          id:"trophy-filter-"+f,label:f,width:134,activate:()=>{setFilter(f);setIndex(0);},
          navigation:{nextFocusUp:game?"detail-Troféus":"nav-trophies",nextFocusDown:game?(firstCard??"trophy-filter-"+f):rowEntry}
        }))}/>
        <Label
          color={p.muted}
          size={16}
          style={{ alignSelf: "center", marginLeft: 16 }}
        >
          {window.total} troféus
        </Label>
      </View>
      {!game?<View style={{flexDirection:"row",gap:8,marginTop:12}}>
        <SelectionRail p={p} height={40} showConfirmed focusOnly selected={gameId==="all"?allKey:undefined} choices={[{
          id:"trophy-game-all",label:"Todos os jogos",width:150,activate:()=>choose("all"),
          navigation:{nextFocusRight:s.games.length?chipKey(0):allKey,nextFocusUp:filterEntry,nextFocusDown:firstCard??allKey}
        }]}/>
        <View style={{width:1100,height:40,overflow:"hidden"}}>
          <motion.View initial={false} animate={{x:motionOffset(-chipStart*220)}}
            transition={{type:"tween",duration:preferences.motion?.18:0,ease:"easeOut"}} style={{position:"absolute",left:0,top:0,width:1100,height:40}}>
            {s.games.slice(chipRenderStart,chipStart+6).map((g,i)=><Box key={g.id} x={(chipRenderStart+i)*220} w={212} h={40} c={p.card} style={{borderRadius:9}}/>)}
            {highlightGame>=chipRenderStart&&highlightGame<chipStart+6?<Slide rect={{x:highlightGame*220,y:0,width:212,height:40}} color={p.accent} radius={9}/>:null}
            {s.games.slice(chipRenderStart,chipStart+6).map((g,i)=>{
              const n=chipRenderStart+i,id=gameKey(g.id),selected=gameId===g.id;
              return <View key={g.id} focusable={n>=chipStart&&n<chipStart+5} focusKey={id} accessibilityLabel={"Troféus de "+g.title}
                onPress={()=>choose(g.id)}
                nextFocusLeft={chipKey(n-1)} nextFocusRight={chipKey(n+1)} nextFocusUp={filterEntry} nextFocusDown={firstCard??id}
                style={{position:"absolute",left:n*220,top:0,width:212,height:40,paddingLeft:10,paddingRight:10,
                 borderRadius:9,alignItems:"center",justifyContent:"center",backgroundColor:"transparent"}}>
                {selected?<Box x={94} y={34} w={24} h={3} c={n===highlightGame?"#FFFFFF":p.accent} style={{borderRadius:2,pointerEvents:"none"}}/>:null}
                <Label translate={false} size={16} bold={selected||n===highlightGame} color={n===highlightGame?"#FFFFFF":p.ink} lines={1} style={{width:192,textAlign:"center"}}>{g.title}</Label>
              </View>;
            })}
          </motion.View>
        </View>
      </View>:null}
      <motion.View key={index} initial={{y:preferences.motion?motionOffset(22):0}} animate={{y:0}}
        transition={{type:"tween",duration:preferences.motion?.16:0,ease:"easeOut"}}
        style={{
          marginTop: 22,
          gap: 12,
          flexDirection: "row",
          flexWrap: "wrap",
          height: Math.ceil(list.length/2)*142-(list.length?12:0),
        }}
      >
        {list.map((t,i)=><Box key={t.id} x={i%2*650} y={Math.floor(i/2)*142} w={638} h={130} c={p.card} style={{borderColor:p.line,borderWidth:1,borderRadius:14}}/>)}
        <Slide rect={{x:Math.max(0,cardFocus)%2*650,y:Math.floor(Math.max(0,cardFocus)/2)*142,width:638,height:130}} radius={14} color={p.accent} visible={cardFocus>=0}/>
        {list.map((t,i) => (
          <Button
            key={t.id}
            focusKey={`trophy-card-${t.id}`}
            nextFocusUp={i<2?(game?filterEntry:rowEntry):undefined}
            nextFocusDown={i>=list.length-2&&index+1<pages?"__trofy-edge":undefined}
            p={p}
            onPress={() => inspect(t)}
            style={{
              width: 638,
              height: 130,
              flexDirection: "row",
              alignItems: "center",
              gap: 20,
              padding: 22,
              borderRadius: 14,
              backgroundColor: "transparent",
              borderWidth: 0,
            }}
          >
            <TrophyArtwork trophy={t} p={p} />
            <View style={{ flex: 1, gap: 4 }}>
              <Label translate={false} size={22} bold color={i===cardFocus?"#FFFFFF":p.ink} lines={2}>
                {t.title}
              </Label>
              <Label translate={false} size={15} color={i===cardFocus?"#E9F2FF":p.muted} lines={1}>
                {s.games.find((g) => g.id === t.gameId)?.title}
              </Label>
              <View style={{flexDirection:"row",gap:8,alignItems:"center"}}>
                <Label size={14} color={i===cardFocus?"#E9F2FF":p.muted}>{tierLabels[t.tier]}</Label>
                <Label translate={false} size={14} color={i===cardFocus?"#E9F2FF":p.muted}>·</Label>
                <Label size={14} color={i===cardFocus?"#FFFFFF":t.earned?p.accent:p.muted}>{t.stateKnown===false?"Estado indisponível":t.earned?"Conquistado":"A conquistar"}</Label>
              </View>
            </View>
            {t.earned ? <Icon name="check" color={i===cardFocus?"#FFFFFF":p.accent} /> : null}
          </Button>
        ))}
      </motion.View>
      <View
        style={{
          flexDirection: "row",
          gap: 22,
          alignItems: "center",
          marginTop: 18,
        }}
      >
        <Button p={p} onPress={() => setIndex(Math.max(0, index - 1))}>
          <Icon name="left" color={p.accent} />
          <Label color={p.accent}>Anterior</Label>
        </Button>
        <Label size={16} color={p.muted}>
          Página {index + 1} de {pages}
        </Label>
        <Button p={p} onPress={() => setIndex(Math.min(pages - 1, index + 1))}>
          <Label color={p.accent}>Próxima</Label>
          <Icon name="right" color={p.accent} />
        </Button>
      </View>
    </FocusScope>
  );
}
const galleryPositions = new Map<string, { cursors: string[]; batch: number; page: number }>();
function LocalGallery({p,s,game,show,onAlbums,onDetailEntry}: ScreenProps & {game:Game;onAlbums?:()=>void;onDetailEntry?:(key:string|null)=>void}) {
  const chosen=game;
  useNavigationSound(["memory-","gallery-"],game.id,true,true);
  const key=chosen?.id??"";const saved=galleryPositions.get(key);
  const [position,setPosition]=useState(saved??{cursors:[""],batch:0,page:0});
  useEffect(()=>setPosition(galleryPositions.get(key)??{cursors:[""],batch:0,page:0}),[key]);
  useEffect(()=>{if(key){galleryPositions.delete(key);galleryPositions.set(key,position);while(galleryPositions.size>48)galleryPositions.delete(galleryPositions.keys().next().value!);}},[key,position]);
  const response=useCollectionPage("media",key,position.cursors[position.batch]??"",!!key&&s.mode==="live");
  const rows=s.mode==="live"?response.value?.memories??[]:s.memories.filter(m=>m.gameId===key);
  const list=rows.slice(position.page*2,position.page*2+2);
  const firstKey=list[0]?`memory-${list[0].id}`:null;
  const {focus,focusedKey}=useFocus();
  const restoreMemoryFocus=useRef(false);
  useLayoutEffect(()=>{
    onDetailEntry?.(firstKey);
    if(firstKey&&restoreMemoryFocus.current){focus(firstKey);restoreMemoryFocus.current=false;}
    return ()=>onDetailEntry?.(null);
  },[firstKey,focus,onDetailEntry]);
  const canNext=position.page*2+2<rows.length||!!(response.value?.mediaMore&&response.value.mediaCursor&&response.value.mediaCursor!==position.cursors[position.batch]);
  const canPrevious=position.page>0||position.batch>0;
  const next=()=>{
    if(position.page*2+2<rows.length)setPosition({...position,page:position.page+1});
    else if(response.value?.mediaMore&&response.value.mediaCursor&&response.value.mediaCursor!==position.cursors[position.batch]){
      const cursors=position.cursors.slice(0,position.batch+1);cursors.push(response.value.mediaCursor);setPosition({cursors,batch:position.batch+1,page:0});
    }
  };
  const previous=()=>{if(position.page>0)setPosition({...position,page:position.page-1});else if(position.batch>0)setPosition({...position,batch:position.batch-1,page:0});};
  return <FocusScope autoFocus={false} onAction={(a:string)=>{if(a==="l2"||a==="r2"){if(onDetailEntry&&focusedKey?.startsWith("memory-")&&(a==="l2"?canPrevious:canNext))restoreMemoryFocus.current=true;(a==="l2"?previous:next)();return true;}return false;}}>
    <View style={{flexDirection:"row",alignItems:"center",justifyContent:"space-between"}}><Title translate={false} p={p}>{chosen.title}</Title>{onAlbums?<Button p={p} focusKey="gallery-all-albums" label="Voltar aos álbuns" onPress={onAlbums}><Icon name="back" color={p.accent}/><Label color={p.accent}>Álbuns</Label></Button>:null}</View>
    <View style={{flexDirection:"row",gap:16,alignItems:"center",marginTop:8}}>
      <Label color={p.muted}>Capturas e clipes locais</Label>
      <Label size={14} color={p.muted}>L2 / R2 · Páginas</Label>
    </View>
    <View style={{flexDirection:"row",flexWrap:"wrap",gap:18,marginTop:12}}>
      {list.map(m=><GalleryCard key={m.id} memory={m} p={p} width={624} onPress={()=>show(m,list)} navigation={onDetailEntry?{nextFocusUp:"detail-Memórias",nextFocusDown:canPrevious?"detail-memory-prev":canNext?"detail-memory-next":`memory-${m.id}`}:undefined}/>)}
    </View>
    <View style={{flexDirection:"row",gap:20,alignItems:"center",marginTop:12}}>
      <Button p={p} focusKey={onDetailEntry?"detail-memory-prev":undefined} focusable={!onDetailEntry||canPrevious} nextFocusUp={onDetailEntry?firstKey??"detail-Memórias":undefined} onPress={previous}><Icon name="left" color={p.accent}/><Label color={p.accent}>Anterior</Label></Button>
      <Label color={p.muted}>Página {position.batch*6+position.page+1}</Label>
      <Button p={p} focusKey={onDetailEntry?"detail-memory-next":undefined} focusable={!onDetailEntry||canNext} nextFocusUp={onDetailEntry?firstKey??"detail-Memórias":undefined} onPress={next}><Label color={p.accent}>Próxima</Label><Icon name="right" color={p.accent}/></Button>
    </View>
    {(response.value||s.mode!=="live")&&!rows.length?<Label color={p.muted} style={{marginTop:24}}>Nenhuma captura acessível para este jogo e perfil.</Label>:null}
    {response.error?<Label color={p.muted} style={{marginTop:24}}>Não foi possível consultar esta página de capturas.</Label>:null}
  </FocusScope>;
}
function RecentMediaSource({id,receive}:{id:string;receive:(id:string,rows:Memory[])=>void}){
 const response=useCollectionPage("media",id);
 useEffect(()=>{if(response.value)receive(id,response.value.memories);},[id,response.value,receive]);
 return null;
}
function RecentGallery({p,s,show}:ScreenProps){
 const [batch,setBatch]=useState(0),[groups,setGroups]=useState<Memory[]>([]),[offset,setOffset]=useState(0);
 const {focus,focusedKey}=useFocus();const target=useRef<number|null>(null);
 const receive=useRef((_id:string,rows:Memory[])=>setGroups(old=>{const items=new Map<string,Memory>();for(const m of [...old,...rows])items.set(m.id,m);return [...items.values()].sort((a,b)=>a.date===b.date?0:a.date>b.date?-1:1).slice(0,240);})).current;
 const visibleIds=new Set(s.games.map(g=>g.id));
 const unique=new Map<string,Memory>();for(const m of [...s.memories,...groups])if(visibleIds.has(m.gameId))unique.set(m.id,m);
 const rows=[...unique.values()].sort((a,b)=>a.date===b.date?0:a.date>b.date?-1:1).slice(0,240);
 const start=Math.floor(offset/6)*6,list=rows.slice(start,start+6);
 useNavigationSound(["memory-"],String(start),true,true);
 useEffect(()=>{const timer=setTimeout(()=>{for(const m of rows.slice(start+6,start+9))if(!m.artKey)prefetchArtwork("mediaThumb",m.id);},180);return()=>clearTimeout(timer);},[start,rows.map(m=>m.id).join(":")]);
 function move(delta:number){const next=Math.max(0,offset+delta);if(next>=rows.length&&s.mode==="live"&&(batch+1)*4<s.games.length){setBatch(batch+1);return;}if(rows.length){const n=Math.min(next,rows.length-1);target.current=n;setOffset(n);focus(`memory-${rows[n].id}`);}}
 useLayoutEffect(()=>{if(target.current!==null&&rows[target.current]){focus(`memory-${rows[target.current].id}`);target.current=null;}},[start,rows.length,focus]);
 useNavigationEvents(e=>{if(e.type==="action"&&!e.handled&&(e.action==="r2"||e.action==="l2"))move(e.action==="r2"?6:-6);if((e.type==="move"||e.type==="blocked")&&focusedKey?.startsWith("memory-")){if(e.direction==="down")move(3);if(e.direction==="up")move(-3);}});
 return <FocusScope autoFocus={false} onAction={(a:string)=>{if(a==="r2"||a==="l2"){move(a==="r2"?6:-6);return true;}if(focusedKey?.startsWith("memory-")){if(a==="down"||a==="up"){move(a==="down"?3:-3);return true;}}return false;}}>
  {s.mode==="live"?s.games.slice(batch*4,batch*4+4).map(g=><RecentMediaSource key={g.id} id={g.id} receive={receive}/>):null}
  <Title p={p}>Sua galeria</Title><Label color={p.muted}>Capturas e clipes recentes · ↓ Navegar · L2 / R2 Rolar</Label>
  <View style={{flexDirection:"row",flexWrap:"wrap",gap:14,marginTop:18}}>
   {list.map((m,i)=><View key={m.id} onFocus={()=>setOffset(start+i)}><GalleryCard memory={m} onFocus={()=>setOffset(start+i)} p={p} width={400} onPress={()=>show(m,list)} navigation={{nextFocusUp:`memory-${m.id}`,nextFocusDown:`memory-${m.id}`,nextFocusLeft:`memory-${list[i%3?i-1:i].id}`,nextFocusRight:`memory-${list[i%3<2&&i+1<list.length?i+1:i].id}`}}/></View>)}
  </View>
  {!rows.length?<Label color={p.muted} style={{marginTop:32}}>Nenhuma prévia disponível nesta leitura.</Label>:null}
  <View style={{flexDirection:"row",gap:20,marginTop:12}}><Button p={p} label="Capturas anteriores" onPress={()=>move(-6)}><Label color={p.accent}>Anterior</Label></Button><Button p={p} label="Mais capturas" onPress={()=>move(6)}><Label color={p.accent}>Mais capturas ↓</Label></Button></View>
 </FocusScope>;
}
export function Gallery(props: ScreenProps & { game?: Game; onDetailEntry?:(key:string|null)=>void }) {
 return props.game?<LocalGallery {...props} game={props.game}/>:<RecentGallery {...props}/>;
}
function DemoGallery({ p, s, game, show }: ScreenProps & { game?: Game }) {
  const list = s.memories.filter((m) => !game || m.gameId === game.id);
  return (
    <>
      <Title p={p}>{game ? "Memórias do jogo" : "Sua galeria"}</Title>
      <Label size={18} color={p.muted}>
        Um lugar para os momentos que ficaram. {list.length} imagens de
        demonstração.
      </Label>
      <View
        style={{
          flexDirection: "row",
          flexWrap: "wrap",
          gap: 22,
          marginTop: 20,
        }}
      >
        {list.map((m) => (
          <MemoryTile
            key={m.id}
            memory={m}
            p={p}
            width={634}
            height={200}
            onPress={() => show(m, list)}
          />
        ))}
      </View>
      {!list.length ? (
        <Label color={p.muted} style={{ marginTop: 40 }}>
          {s.mode === "live" ? "A leitura da galeria ainda não está disponível nesta versão." : "Ainda sem memórias deste jogo."}
        </Label>
      ) : null}
    </>
  );
}
export function GameSummary({
  p,
  s,
  game,
  setTab,
  inspect,
}: ScreenProps & { game: Game; setTab: (tab: string) => void }) {
  const { preferences } = useExperience();
  const showTrophies = (!game.custom || (game.total > 0 && !game.trophyDuplicate));
  const details=useCollectionPage("game",game.id,"",(!game.custom||game.hasTrophies===true)&&s.trophies.filter(t=>t.gameId===game.id).length<game.total);
  const trophies=details.value?.trophies??s.trophies;
  const playLabel = gameHours(game, preferences.playtimeFormat);
  useNavigationSound(["detail-","milestone-"],game.id,true,true);
  return (
    <>
      <Panel w={416} h={370} p={p}><Box x={22} y={15}><Artwork game={game} width={372} height={340} fit="contain" radius={12} /></Box></Panel>
      <Panel x={438} w={852} h={370} p={p}>
        <Box x={32} y={24} w={788}>
          <Label size={14} color={p.accent}>
            {`${game.platform} · SUA JORNADA`}
          </Label>
          <Label size={playLabel.length > 22 ? 27 : playLabel.length > 15 ? 31 : 36} bold color={p.ink} lines={1} style={{ marginTop: 12 }}>
            {playLabel} jogadas{game.playtimeOverridden ? " *" : ""}
          </Label>
          <Label size={24} color={p.ink} style={{ marginTop: 8 }}>
            {trophyCount(game)} troféus
          </Label>
          <View style={{ marginTop: 16 }}>
            <Progress p={p} value={percent(game)} width={780} />
          </View>
          <Label color={p.muted} size={18} style={{ marginTop: 10 }}>
            {game.total ? `${percent(game)}%${game.trophiesKnown === false ? " confirmado" : " da coleção"}` : "Progresso indisponível"}{game.lastPlayed && game.lastPlayed !== "Indisponível" && game.lastPlayed !== "Unavailable" ? ` · Última sessão: ${playedDate(game.lastPlayed)}` : ""}
          </Label>
          {(() => {
            const desc = game.custom
              ? (game.description === "Custom game slot." ? "" : game.description)
              : generatedGameDescription(game.description);
            return desc ? <Label translate={false} size={18} color={p.muted} style={{ marginTop: 18 }}>{desc}</Label> : null;
          })()}
          <View style={{ flexDirection: "row", gap: 14, marginTop: 18, alignItems: "center" }}>
            {showTrophies ? <Button
              p={p}
              focusKey="detail-summary-content" nextFocusUp="detail-Resumo"
              onPress={() => { playSectionTone(cue.record); setTab("Troféus"); }}
            >
              <Label color={p.accent}>Ver conquistas</Label>
              <Icon name="arrow" color={p.accent} />
            </Button> : null}
          </View>
        </Box>
      </Panel>
      {showTrophies ? <Box y={388} w={1290}>
        <Title p={p}>Seus marcos</Title>
        <View style={{ flexDirection: "row", gap: 20 }}>
          {trophies
            .filter((t) => t.gameId === game.id && t.earned)
            .slice(0, 3)
            .map((t) => (
              <Button
                p={p}
                focusKey={`milestone-${t.id}`}
                nextFocusUp="detail-summary-content"
                onPress={() => inspect(t)}
                key={t.id}
                style={{
                  width: 415,
                  padding: 22,
                  flexDirection: "row",
                  gap: 18,
                  alignItems: "center",
                  backgroundColor: p.card,
                  borderRadius: 14,
                }}
              >
                <TrophyArtwork trophy={t} p={p} size={48} />
                <View>
                  <Label translate={false} size={18} bold color={p.ink}>
                    {t.title}
                  </Label>
                  <Label size={14} color={p.muted}>
                    {tierLabels[t.tier]} · Conquistado
                  </Label>
                </View>
              </Button>
            ))}
        </View>
      </Box> : null}
    </>
  );
}
export function Activity({ p, s, open }: ScreenProps) {
  const {focusedKey}=useFocus();
  useNavigationSound(["activity-"],"",true,true);
  const active=s.games.slice(0,4).findIndex(g=>focusedKey==="activity-"+g.id);
  return (
    <>
      <Title p={p}>Os últimos capítulos</Title>
      <Label color={p.muted}>
        Sessões, conquistas e memórias da sua jornada.
      </Label>
      <View style={{ marginTop: 22, gap: 16 }}>
        {s.games.slice(0, 4).map((g, i) => (
          <Button
            key={g.id}
            focusKey={"activity-"+g.id}
            p={p}
            onPress={() => open(g)}
            style={{
              width: 1290,
              height: 127,
              padding: 22,
              backgroundColor: p.card,
              borderWidth:0,
              gap: 28,
            }}
          >
            <Artwork game={g} width={146} height={82} />
            <View style={{ flex: 1, gap: 8 }}>
              <Label translate={false} size={27} bold color={p.ink} lines={1}>
                {g.title}
              </Label>
              <Label size={18} color={p.muted}>
                {complete(g)
                  ? "Coleção de troféus completa"
                  : s.mode === "demo" ? `Sessão de ${sessions[i]?.minutes ?? 60} minutos · Dados ilustrativos` : "Histórico registrado no console"}
              </Label>
            </View>
            <View style={{width:170,gap:5,alignItems:"flex-end"}}>
              <Label size={17} color={p.muted}>{playedDate(g.lastPlayed,true)}</Label>
              <Label size={14} color={p.muted}>{s.mode==="demo"?sessions[i]?.date??"5 out. 2026":"Registro local"}</Label>
            </View>
            <Icon name="arrow" color={p.muted} />
          </Button>
        ))}
        <Slide rect={{x:0,y:Math.max(0,active)*143,width:1290,height:127}} color={p.accent} border radius={10} layer={1} visible={active>=0}/>
      </View>
    </>
  );
}
export function Stats({ p, s, open }: ScreenProps) {
  const sorted = [...s.games].sort((a, b) => b.minutes - a.minutes),
    max = Math.max(1, sorted[0]?.minutes ?? 1),
    trophiesKnown = s.mode === "demo" || s.games.some((g) => g.total > 0 || g.trophiesKnown === true),
    earnedTotal = s.games.reduce((sum, g) => sum + g.earned, 0),
    time = s.games.reduce((sum, g) => sum + g.minutes, 0);
  const {focusedKey}=useFocus();
  const { preferences } = useExperience();
  useNavigationSound(["stats-"],"",true,true);
  const active=sorted.slice(0,5).findIndex(g=>focusedKey==="stats-"+g.id);
  const totalTimeLabel = hours(time, preferences.playtimeFormat);
  return (
    <>
      <Title p={p}>Sua jornada em números</Title>
      <Label color={p.muted}>
        O tempo e as conquistas que fazem parte da sua história.
      </Label>
      <Panel y={90} w={758} h={556} p={p}>
        <Box x={26} y={20} w={704}>
          <Title p={p}>Mais jogados</Title>
          <View>
          {sorted.slice(0, 5).map((g) => {
            const gTime = gameHours(g, preferences.playtimeFormat);
            return (
            <Button
              key={g.id}
              focusKey={"stats-"+g.id}
              p={p}
              onPress={() => open(g)}
              style={{ width: 704, height: 93, gap: 16, borderWidth:0 }}
            >
              <Artwork game={g} width={82} height={62} />
              <View style={{ flex: 1, gap: 10 }}>
                <Label translate={false} color={p.ink} size={20} bold lines={1}>
                  {g.title}
                </Label>
                <Progress p={p} value={(g.minutes / max) * 100} width={gTime.length > 16 ? 330 : 420} />
              </View>
              <Label translate={false} size={gTime.length > 16 ? 15 : 19} color={p.accent} lines={1} style={{ maxWidth: 230, textAlign: "right" }}>
                {gTime}
              </Label>
            </Button>
            );
          })}
          <Slide rect={{x:0,y:Math.max(0,active)*93,width:704,height:93}} color={p.accent} border radius={10} layer={1} visible={active>=0}/>
          </View>
        </Box>
      </Panel>
      <Panel x={780} y={90} w={510} h={267} p={p}>
        <Box x={24} y={24} w={462}>
          <Label size={24} bold color={p.ink}>
            Sua coleção
          </Label>
          <Label size={48} color={p.ink} bold style={{ marginTop: 18 }}>
            {s.mode !== "unavailable" && trophiesKnown ? earnedTotal : "—"}
          </Label>
          <Label size={18} color={p.muted}>
            troféus conquistados
          </Label>
          <View style={{ marginTop: 20 }}>
            <TrophyStrip trophies={s.trophies} p={p} incomplete={s.detailsDeferred} />
          </View>
        </Box>
      </Panel>
      <Panel x={780} y={375} w={510} h={271} p={p}>
        <Box x={28} y={25} w={454}>
          <Label size={24} bold color={p.ink}>
            Marcos pessoais
          </Label>
          <View style={{flexDirection:"row",marginTop:22,gap:20,alignItems:"flex-end"}}>
            <View style={{width:136}}>
              <Label size={39} bold color={p.accent}>{s.games.filter(g=>complete(g)).length}</Label>
              <Label size={16} color={p.muted}>jogos concluídos</Label>
            </View>
            <View style={{flex:1,minWidth:0}}>
              <Label translate={false} size={totalTimeLabel.length > 22 ? 20 : totalTimeLabel.length > 14 ? 25 : 36} bold color={p.ink} lines={2}>{totalTimeLabel}</Label>
              <Label size={16} color={p.muted}>de histórias</Label>
            </View>
          </View>
          <Label size={18} color={p.muted} style={{ marginTop: 18 }}>
            {s.mode === "demo" ? "Estatísticas desta demonstração. Nenhum dado foi coletado do seu console." : "Horas das sessões registradas. Informações desconhecidas permanecem indisponíveis."}
          </Label>
        </Box>
      </Panel>
    </>
  );
}

