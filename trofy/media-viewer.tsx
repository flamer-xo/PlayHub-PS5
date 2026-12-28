import { useEffect, useLayoutEffect, useRef, useState } from "react";
import { FocusScope, Image, View, useNavigationEvents } from "@ps5-react/core";
import type { Memory } from "./model";
import { playedDate } from "./model";
import { useCollectionPage } from "./collection-pages";
import { useOriginalArtState, prefetchArtwork } from "./original-art";
import { captureTitle } from "./i18n";
import { playTone, useExperience } from "./experience";
import { ControlHint } from "./footer";
import { art } from "./art";
import { Box, Label } from "./ui";

function mergeMemories(current: Memory[], incoming: Memory[]): Memory[] {
  if (!incoming.length) return current;
  const seen = new Set(current.map(item => item.id));
  const added = incoming.filter(item => !seen.has(item.id));
  return added.length ? [...current, ...added] : current;
}

export function MediaViewer({
  initial,
  initialList,
  live,
  close,
}: {
  initial: Memory;
  initialList: Memory[];
  live: boolean;
  close: () => void;
}) {
  const { preferences } = useExperience();
  const gameId = initial.gameId;
  const canPageGame = live && /^(PPSA|CUSA|CUST)\d{5}$/.test(gameId) && initialList.every(item => item.gameId === gameId);
  const [items, setItems] = useState<Memory[]>(() => (initialList.length ? initialList : [initial]));
  const [currentId, setCurrentId] = useState(initial.id);
  const [fullscreen, setFullscreen] = useState(false);
  const [cursor, setCursor] = useState("");
  const [hasMore, setHasMore] = useState(canPageGame);
  const seenCursors = useRef(new Set<string>([""]));

  const currentIdx = Math.max(0, items.findIndex(item => item.id === currentId));
  const active = items[currentIdx] ?? initial;

  // Fetch all pages of this game's captures progressively so the user can browse every capture seamlessly.
  const shouldFetchPage = canPageGame && hasMore && items.length < 300;
  const page = useCollectionPage("media", gameId, cursor, shouldFetchPage);

  useEffect(() => {
    if (!shouldFetchPage || !page.value || (page.value.mediaMore && !page.value.mediaCursor)) return;
    const memories = page.value.memories.filter(m => m.gameId === gameId);
    if (memories.length) {
      setItems(prev => mergeMemories(prev, memories));
    }
    const nextCursor = page.value.mediaMore && page.value.mediaCursor ? page.value.mediaCursor : "";
    if (nextCursor && !seenCursors.current.has(nextCursor)) {
      seenCursors.current.add(nextCursor);
      setCursor(nextCursor);
    } else {
      setHasMore(false);
    }
  }, [shouldFetchPage, page.value, gameId]);

  useEffect(() => {
    if (page.error) setHasMore(false);
  }, [page.error]);

  // Preload adjacent captures so moving Left/Right feels instant without a loading screen.
  useEffect(() => {
    for (const offset of [1, 2, -1]) {
      const neighbor = items[currentIdx + offset];
      if (!neighbor || neighbor.artKey) continue;
      prefetchArtwork("mediaThumb", neighbor.id);
    }
  }, [currentIdx, items]);

  const [slideshow,setSlideshow]=useState(false);
  const [playing,setPlaying]=useState(false);
  const [paused,setPaused]=useState(false);
  const video=active.kind==="video";
  const mp4=video&&/\.mp4$/i.test(active.id);
  const display=globalThis.__trofyDisplay;
  // For clips the photo endpoint returns only a validated still sidecar.
  const original=useOriginalArtState("photo",active.id,!active.artKey&&(!mp4||!playing));
  const thumb=!original.source&&(original.pending||video)?globalThis.__trofyArtwork?.peek?.("mediaThumb",active.id)?.source:undefined;
  const source=original.source??thumb??art[active.artKey as keyof typeof art];
  const resolution=!video&&original.width&&original.height?` · ${original.width} × ${original.height}`:"";
  const photos=items.filter(item=>item.kind!=="video");

  useLayoutEffect(()=>{
    if(!display)return;
    display.photo(original.source?active.id:"",!fullscreen);
  },[active.id,original.source,fullscreen]);
  useLayoutEffect(()=>()=>display?.control("dismiss"),[]);
  useEffect(()=>{
    setPaused(false);
    if(!mp4||!display?.video(active.id)){setPlaying(false);return;}
    setPlaying(true);
    let timer:ReturnType<typeof setTimeout>;
    function poll(){
      if(!display?.playing()){setPlaying(false);display?.control("stop");return;}
      timer=setTimeout(poll,150);
    }
    timer=setTimeout(poll,150);
    return ()=>{clearTimeout(timer);display.control("stop");};
  },[active.id]);
  useEffect(()=>{
    if(!slideshow||video||photos.length<2)return;
    const timer=setTimeout(()=>{
      const next=(photos.findIndex(m=>m.id===active.id)+1)%photos.length;
      if(preferences.motion)display?.transition(320);
      setCurrentId(photos[next].id);
    },5000);
    return ()=>clearTimeout(timer);
  },[active.id,slideshow,photos.length,preferences.motion]);

  function step(delta:number){
    const next=items[currentIdx+delta];
    if(!next)return;
    display?.control("dismiss");
    setSlideshow(false);
    playTone(preferences.sound);
    setCurrentId(next.id);
  }
  useNavigationEvents(event=>{
    if(event.type!=="move"||!(event.direction==="left"||event.direction==="right"))return;
    const left=event.direction==="left";
    if(playing)display?.control(left?"rewind":"forward");
    else step(left?-1:1);
  });
  function toggle(){
    if(!playing)return;
    display?.control(paused?"resume":"pause");
    setPaused(!paused);
  }
  const note=/\.webm$/i.test(active.id)
    ?"WebM clip • Watch with audio in Play Hub Web, or record 1080p MP4 clips for direct TV playback"
    :"Clip preview • Watch with audio in Play Hub Web";
  return <Box w={1600} h={900} c="#000000" style={{zIndex:12}}>
    <FocusScope autoFocus trap onBack={()=>{close();return true;}}
      onAction={(action:string)=>{
        if(action==="l1"||action==="r1"){step(action==="l1"?-1:1);return true;}
        if(action==="square"){setFullscreen(v=>!v);return true;}
        if(action==="triangle"){
          if(!video&&photos.length>1)setSlideshow(v=>!v);
          return true;
        }
        return ["l2","r2","touchpad"].includes(action);
      }}>
      <View focusable focusKey="media-viewer-focus" onPress={toggle}
        nextFocusLeft="media-viewer-focus" nextFocusRight="media-viewer-focus"
        nextFocusUp="media-viewer-focus" nextFocusDown="media-viewer-focus"
        style={{position:"absolute",left:0,top:0,width:1,height:1,opacity:0}}/>
      {source?<Image source={source} resizeMode="contain" style={{width:1600,height:900}}/>:
        <Box w={1600} h={900} style={{alignItems:"center",justifyContent:"center"}}>
          <Label size={22} color="#B7C9DD">{original.pending?"Carregando imagem":"Imagem indisponível nesta leitura"}</Label>
        </Box>}
      {!fullscreen?<><Box w={1600} h={90} c="#071120DD" style={{paddingLeft:80,paddingRight:80,flexDirection:"row",alignItems:"center",justifyContent:"space-between"}}>
        <Label translate={false} size={24} bold color="#FFFFFF">{captureTitle(active.title)}</Label>
        <Label translate={false} size={18} color="#FFFFFF">{currentIdx+1} / {items.length}{hasMore?"+":""}</Label>
      </Box>
      <Box y={790} w={1600} h={110} c="#071120DD" style={{paddingLeft:80,paddingRight:80,justifyContent:"center",gap:10}}>
        {video&&!playing?<Label size={17} color="#D4E7FA">{note}</Label>:null}
        <View style={{flexDirection:"row",alignItems:"center",justifyContent:"space-between"}}>
          <Label size={20} color="#FFFFFF">{playedDate(active.date)}{resolution}</Label>
          <View style={{flexDirection:"row",alignItems:"center",gap:24}}>
            {playing?<ControlHint control="X" label={paused?"Play":"Pause"} color="#FFFFFF"/>:null}
            {playing||items.length>1?<ControlHint control="← →" label={playing?"-10s / +10s":"Navegar"} color="#FFFFFF"/>:null}
            {!video&&photos.length>1?<ControlHint control="△" label={slideshow?"Stop slideshow":"Slideshow"} color="#FFFFFF"/>:null}
            <ControlHint control="square" label="HUD" color="#FFFFFF"/>
            <ControlHint control="○" label="Voltar" color="#FFFFFF"/>
          </View>
        </View>
      </Box></>:null}
    </FocusScope>
  </Box>;
}
