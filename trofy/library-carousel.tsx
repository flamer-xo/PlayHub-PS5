import {SelectionRail,Slide} from "./selection";
// Approved square library, shared by console and PC preview.
import {useEffect,useLayoutEffect,useRef,useState} from "react";

import {FocusScope,View,Svg,Circle,Path,useFocus,useNavigationEvents} from "@ps5-react/core";

import {ControlHint,Footer} from "./footer";
import {ConsoleHeader} from "./console-header";
import {Artwork,Box,Button,Empty,GameBackdrop,Icon,Label} from "./ui";
import {gameHours,normalized,percent} from "./model";
import type {Game} from "./model";
import {ringPath} from "./visual-geometry";
import {PhotoMode} from "./photo-mode";
import {cue,playTone,playSectionTone,playPhotoBlup,pulsePad,useExperience,useNavigationSound} from "./experience";

import type {ScreenProps} from "./screens";
import {useCollectionPage} from "./collection-pages";
import {ArtworkActivity,prefetchArtwork,useOriginalArtState} from "./original-art";
type Props=ScreenProps&{onPhotoVisibilityChange?:(visible:boolean)=>void;index:number;setIndex:(i:number)=>void;filter:boolean;setFilter:(value:boolean)=>void;query:string;clearQuery:()=>void;search:()=>void;openTrophies:(g:Game)=>void};
export function LibraryCarousel({p,s,go,open,openTrophies,homeArt,index,setIndex,filter,setFilter,query,clearQuery,search,onPhotoVisibilityChange,updateAvailable}:Props){
 const {focus,focusedKey}=useFocus();const {preferences,update}=useExperience();
 const [actions,setActions]=useState<Game|null>(null),[photo,setPhoto]=useState<Game|null>(null);
 const [spotlightGame,setSpotlightGame]=useState<Game|null>(null);
 useNavigationSound(["library-all","library-platinum","library-search","library-clear-search","action-"],`${filter}:${!!actions}`,!photo,true);
 const photoVisible=!!photo;
 useLayoutEffect(()=>{
  if(!photoVisible)return;
  onPhotoVisibilityChange?.(true);
  return ()=>onPhotoVisibilityChange?.(false);
 },[photoVisible,onPhotoVisibilityChange]);
 const [holdProgress,setHoldProgress]=useState<number|null>(null);
 const platinum=new Set([...s.trophies.filter(t=>t.tier==="platinum"&&t.earned&&t.stateKnown!==false).map(t=>t.gameId),...s.games.filter(g=>g.platinum===true).map(g=>g.id)]);
 const list=s.games.filter(g=>(!filter||platinum.has(g.id))&&normalized(g.title).includes(normalized(query)));
 const pos=Math.max(0,Math.min(index,list.length-1)),current=list[pos];
 const detail=useCollectionPage("game",current?.id??"","",s.mode==="live"&&(!current?.custom||current.hasTrophies===true)&&current?.detailLoaded===false);
 const found=detail.value?.games.find(g=>g.id===current?.id);
 const selected=current&&found?{...current,...found,minutes:current.minutes,timeKnown:current.timeKnown,lastPlayed:current.lastPlayed}:current;
 useOriginalArtState("background",selected?.id??"",holdProgress!==null&&!photo&&!actions&&(!selected?.custom||selected.hasBackground!==false));
 const start=Math.max(0,Math.floor(pos/4)-1)*4,visible=list.slice(start,start+12);
 const focusCover=useRef(true);
 const feedbackSelection=useRef(selected?.id);
 function select(next:number){const n=Math.max(0,Math.min(next,list.length-1)),g=list[n];if(g&&feedbackSelection.current!==g.id){if(feedbackSelection.current){playTone(preferences.sound);pulsePad(preferences.haptic);}feedbackSelection.current=g.id;}setIndex(n);}
 useEffect(()=>{feedbackSelection.current=selected?.id;},[selected?.id]);
 useEffect(()=>{
  if(!selected||photo||actions){setSpotlightGame(null);return;}
  if(selected.custom&&selected.hasBackground===false){setSpotlightGame(null);return;}
  const timer=setTimeout(()=>setSpotlightGame(selected),220);
  return ()=>clearTimeout(timer);
 },[selected?.id,selected?.custom,selected?.hasBackground,photo,actions]);
 useLayoutEffect(()=>{
  if(!focusCover.current||actions||photo)return;
  if(selected){
   if(focus(`library-cover-${pos}`))focusCover.current=false;
  }else{
   const fallback=query?"library-clear-search":filter?"library-platinum":"library-all";
   if(focus(fallback)||focus("nav-games"))focusCover.current=false;
  }
 },[pos,selected?.id,actions,photo,query,filter,focus]);
 useEffect(()=>{const timer=setTimeout(()=>{for(const item of list.slice(start+8,start+16))prefetchArtwork("cover",item.id);},120);return()=>clearTimeout(timer);},[start,list.length,query,filter]);
 useEffect(()=>{if(photo||!selected||(selected.custom&&selected.hasBackground===false))return;const timer=setTimeout(()=>prefetchArtwork("background",selected.id),400);return()=>clearTimeout(timer);},[selected?.id,selected?.custom,selected?.hasBackground,photo]);
 useEffect(()=>{try{if(selected)globalThis.__trofyFeedback?.light(selected.id,preferences.light);}catch{}},[selected?.id,preferences.light]);
 useEffect(()=>()=>{try{globalThis.__trofyFeedback?.light("",false);}catch{}},[]);
 useLayoutEffect(()=>{setHoldProgress(null);try{globalThis.__trofyFeedback?.squareHold?.(!actions&&!photo&&!!selected&&!!focusedKey?.startsWith("library-cover-"),preferences.haptic>=0);}catch{}return()=>{try{globalThis.__trofyFeedback?.squareHold?.(false);}catch{}};},[actions,photo,selected?.id,focusedKey,preferences.haptic]);
 function move(next:number){if(!list.length)return;focusCover.current=true;select(next);}
 function resetFilters(){
  if(query||filter)playTone(preferences.sound);
  if(query)clearQuery();
  if(filter)setFilter(false);
 }
 function closeActions(){if(preferences.sound>=0)playSectionTone(cue.back);setActions(null);focusCover.current=true;}
 function openPhoto(game:Game){if(preferences.sound>=0)playPhotoBlup();setPhoto(game);setActions(null);}
 // The native focus manager routes D-pad movement before scope button actions.
 // Continue a blocked vertical step across the page boundary through its public event hook.
 useNavigationEvents(event=>{if(actions||photo||(event.type!=="blocked"&&event.type!=="move")||!focusedKey?.startsWith("library-cover-"))return;if(event.direction==="down"&&Math.floor(pos/4)<Math.floor((list.length-1)/4))move(Math.min(pos+4,list.length-1));else if(event.direction==="up"&&pos>=4)move(pos-4);});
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
  if(a==="l2"||a==="r2"){move(pos+(a==="r2"?8:-8));return true;}
  if(focusedKey?.startsWith("library-cover-")){
   if(a==="right"){if(pos%4<3&&pos+1<list.length)move(pos+1);return true;}
   if(a==="left"){if(pos%4>0)move(pos-1);return true;}
   if(a==="down"){if(Math.floor(pos/4)<Math.floor((list.length-1)/4))move(Math.min(pos+4,list.length-1));return true;}
   if(a==="up"){if(pos>=4)move(pos-4);return true;}
  }else if(a==="down"&&focusedKey?.startsWith("library-")){focusCover.current=true;focus(`library-cover-${pos}`);return true;}
  return false;
 }}>
  <Box w={1600} h={900} c={p.bg}>
   <ArtworkActivity active={!photo}>
   {spotlightGame && !photo && !actions && !(spotlightGame.id === s.games[0]?.id && !homeArt?.wallpaper) ? <GameBackdrop key={`spotlight-${spotlightGame.id}`} game={spotlightGame} p={p} cachedSource={spotlightGame.id === s.games[0]?.id && homeArt?.wallpaper ? homeArt.source : undefined} /> : null}
   <ConsoleHeader p={p} s={s} page="games" home={false} go={go} search={search} library libraryTarget={list.length?`library-cover-${pos}`:"library-all"} updateAvailable={updateAvailable}/>
   <Box x={180} y={100} w={600}><Label size={39} bold color={p.ink}>Sua biblioteca</Label><Label size={18} color={p.muted} style={{marginTop:5}}>{list.length} jogos{query?` · “${query}”`:""}</Label></Box>
   <Box x={1044} y={129} w={450}><View style={{flexDirection:"row",gap:14}}>
    <SelectionRail p={p} distinctFocus radius={24} height={49} gap={14} selected={filter?"library-platinum":"library-all"} choices={[
     {id:"library-all",label:"Todos",width:84,activate:resetFilters,navigation:{nextFocusUp:"nav-games",nextFocusDown:list.length?"library-cover-"+pos:"library-all"}},
     {id:"library-platinum",label:"Platinados",width:126,activate:()=>{if(!filter){playTone(preferences.sound);setFilter(true);}},navigation:{nextFocusRight:"library-search",nextFocusUp:"nav-games",nextFocusDown:list.length?"library-cover-"+pos:"library-platinum"}}
    ]}/>
    <Button p={p} focusKey="library-search" nextFocusLeft="library-platinum" nextFocusRight={query?"library-clear-search":"library-search"} nextFocusUp="nav-search" nextFocusDown={list.length?`library-cover-${pos}`:"library-search"}
     label="Buscar jogo" onPress={search}><Icon name="search" color={p.ink}/></Button>
    {query?<Button p={p} focusKey="library-clear-search" label="Limpar busca"
     nextFocusLeft="library-search" nextFocusRight="library-clear-search" nextFocusUp="nav-search"
     nextFocusDown={list.length?`library-cover-${pos}`:"library-clear-search"}
     onPress={()=>{focus("library-all");resetFilters();}} style={{backgroundColor:p.soft}}>
     <Icon name="close" size={18} color={p.muted}/><Label color={p.ink} size={16}>Limpar busca</Label>
    </Button>:null}
   </View></Box>
   <Box x={166} y={182} w={1264} h={672} style={{overflow:"hidden"}}>
   {visible.map((entry,i)=>{
    const game=selected&&entry.id===selected.id?selected:entry;
    const n=start+i,col=i%4,row=Math.floor(i/4);
    const hasPlat=platinum.has(game.id);
    return <View key={game.id} focusable focusKey={`library-cover-${n}`} nextFocusUp={n<4?(filter?"library-platinum":"library-all"):`library-cover-${n}`} nextFocusDown={`library-cover-${n}`} nextFocusLeft={col?`library-cover-${n-1}`:`library-cover-${n}`} nextFocusRight={col<3&&i+1<visible.length?`library-cover-${n+1}`:`library-cover-${n}`} onFocus={()=>{if(n!==pos)select(n);}} onPress={()=>{setIndex(n);open(game);}} accessibilityLabel={`Abrir registro de ${game.title}`} style={{position:"absolute",left:14+col*330,top:10+row*316,width:228,height:329,padding:0,backgroundColor:"transparent"}}>
     <Box w={228} h={228}>
      <Box x={6} y={6}><Artwork game={game} width={216} height={216} fit="contain" radius={6}/></Box>
      {hasPlat?<Box x={182} y={14} w={30} h={30} c="#071426D8" style={{borderRadius:15,alignItems:"center",justifyContent:"center"}}><Icon name="trophy" size={16} color="#9CC7FF"/></Box>:null}
     </Box>
     {n===pos&&holdProgress!==null?<Box x={76} y={76} w={76} h={76} c="#071426E8"
      style={{borderRadius:38,alignItems:"center",justifyContent:"center",pointerEvents:"none"}}>
      <Svg width={60} height={60} viewBox="0 0 60 60"><Circle cx={30} cy={30} r={27} fill="none" stroke="#FFFFFF44" strokeWidth={3}/>
       {holdProgress>0?<Path d={ringPath(60,holdProgress/100)} fill="none" stroke="#FFFFFF" strokeWidth={3}/>:null}
      </Svg>
      <Box x={24} y={25}><Icon name="square" size={28} color="#FFFFFF"/></Box>
     </Box>:null}
     <Box x={6} y={238} w={216} h={80} style={{overflow:"hidden"}}>
      <Label translate={false} size={18} bold color={p.ink} lines={1} style={{width:216}}>{game.title}</Label>
      <Box y={31} w={160}><View style={{flexDirection:"row",gap:8,alignItems:"center"}}><Icon name="clock" size={18} color={p.muted}/><Label size={16} color={p.muted} lines={1}>{gameHours(game)}</Label></View></Box>
      <Box y={55} w={130}><View style={{flexDirection:"row",gap:6,alignItems:"center"}}><Icon name="trophy" size={18} color={p.muted}/><Label size={16} color={p.muted}>{game.total?`${game.earned} / ${game.total}`:"—"}</Label>{game.trophiesKnown===false&&game.total>0?<Label size={12} color={p.muted}>parcial</Label>:null}</View></Box>
      {game.total>0?<Box x={142} y={52} w={74} h={26}><Label size={20} bold color={p.accent} lines={1} style={{width:74,lineHeight:25,textAlign:"right"}}>{percent(game)}%</Label></Box>:null}
     </Box>
    </View>;
   })}
   <Slide rect={{x:17+pos%4*330,y:13+Math.floor((pos-start)/4)*316,width:222,height:222}} border borderWidth={4} radius={9} color={p.accent} visible={!!selected&&!!focusedKey?.startsWith("library-cover-")} layer={2}/>
   </Box>
   {!list.length?<Box x={244} y={300}><Empty p={p} title="Nenhum jogo neste filtro" subtitle="Volte a Todos ou faça outra busca."/></Box>:null}
   <Footer background={p.card} right={list.length?<Label size={14} color={p.muted}>{pos+1} de {list.length} jogos</Label>:undefined}>
    <ControlHint control="X" label={focusedKey?.startsWith("library-cover-")?"Abrir registro":"Selecionar"} color={p.muted}/>
    {focusedKey?.startsWith("library-cover-")?<ControlHint control="square" label="Ações" color={p.muted}/>:null}
    <ControlHint control="L2 / R2" label="Rolar lista" color={p.muted}/><ControlHint control="○" label="Voltar" color={p.muted}/>
    <ControlHint control="options" label="Sair" color={p.muted}/>
   </Footer>
   {actions?<Box w={1600} h={900} c="#07142699" style={{zIndex:40}}><FocusScope autoFocus trap onBack={()=>{closeActions();return true;}} onAction={(a:string)=>["l1","r1","l2","r2","square","triangle","touchpad"].includes(a)}>
    <Box x={540} y={220} w={520} h={430} c={p.card} style={{padding:36,borderRadius:22,borderWidth:1,borderColor:p.line}}><Label translate={false} size={27} bold color={p.ink} lines={2}>{actions.title}</Label><Label size={16} color={p.muted} style={{marginTop:10,marginBottom:24}}>Ações do jogo</Label>
     {(!actions.custom||actions.total>0)?<Button p={p} focusKey="action-trophies" onPress={()=>{const g=actions;setActions(null);openTrophies(g);}}><Icon name="trophy" color={p.accent}/><Label color={p.ink}>Ver troféus</Label></Button>:null}
     <Button p={p} focusKey="action-photo" onPress={()=>openPhoto(actions)}><Icon name="image" color={p.accent}/><Label color={p.ink}>Modo foto</Label></Button>
     <Button p={p} focusKey="action-hide" onPress={()=>{
      const hiddenAt=list.findIndex(g=>g.id===actions.id);
      const at=hiddenAt>=0?hiddenAt:pos;
      const remaining=list.length-1;
      update({hiddenGames:[...preferences.hiddenGames,actions.id]});
      setIndex(remaining>0?Math.min(at,remaining-1):0);
      closeActions();
     }}><Icon name="close" color={p.muted}/><Label color={p.ink}>Ocultar este jogo no Trofy</Label></Button>
     <Button p={p} onPress={closeActions}><Label color={p.muted}>Cancelar</Label></Button>
    </Box>
   </FocusScope></Box>:null}
   </ArtworkActivity>
   {photo?<PhotoMode game={photo} s={s} close={()=>{if(preferences.sound>=0)playSectionTone(cue.back);setPhoto(null);focusCover.current=true;}}/>:null}

  </Box>
 </FocusScope>;
}







