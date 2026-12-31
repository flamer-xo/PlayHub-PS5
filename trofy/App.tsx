import {SelectionRail} from "./selection";
import { useEffect, useLayoutEffect, useMemo, useRef, useState } from "react";
import { View, FocusScope,useFocus,useNavigationEvents } from "@ps5-react/core";
import {SearchKeyboard} from "./search-keyboard";
import {ControlHint,Footer} from "./footer";
import { Home } from "./home";
import { useHomeArt } from "./home-art";
import {useHomePreviews} from "./home-previews";
import {useCollectionPage,startMediaIndex,syncMediaIndexContext} from "./collection-pages";
import {highlightedTrophy,spotlightGames} from "./home-data";
import { InterfaceBoundary } from "./interface-boundary";
import { ConsoleHeader, CollectionMetrics, HeaderUnderline } from "./console-header";
import { TrophyDetail } from "./trophy-detail";
import { Diagnostics } from "./diagnostics";
import type { Game, Memory, Trophy } from "./model";
import { playedDate } from "./model";
import {
  boundedStartup,
  readStartup,
  emptySnapshot,
  demoSnapshot,
  STARTUP_BUDGET_MS,
  subscribeStartupRefresh,
} from "./startup";
import type { Snapshot } from "./startup";
import {
  GameBackdrop,
  Box,
  Button,
  Empty,
  Icon,
  Label,
  Panel,
  getThemePalette,
  tierColor,
} from "./ui";
import {
  Games,
  Trophies,
  Gallery,
  GameSummary,
  Activity,
  Stats,
  useTrophyWindow,
} from "./screens";
import type { Page, ScreenProps } from "./screens";
import {LibraryCarousel} from "./library-carousel";
import {AlbumGallery} from "./album-gallery";
import {cue,ExperienceProvider,useExperience,playIfQuiet,playSectionTone,playTone} from "./experience";
import {SeasonalSnow} from "./seasonal-snow";
import {Settings,type SettingsSection} from "./settings";
import {PinEditorModal} from "./web-settings";
import {MediaViewer} from "./media-viewer";
import {visibleCollection} from "./visibility";
import {ArtworkActivity,visibleArtPending,artworkLimitMiB,cancelPrefetchArtwork,prefetchArtwork,useOriginalArtState} from "./original-art";
import type {ArtKind} from "./original-art";
import {TrofyMark} from "./brand";
type OpeningAsset = {kind: ArtKind; id: string};
function OpeningImage({kind,id}:OpeningAsset){
  let bytes=0;
  try{bytes=globalThis.__trofyArtwork?.peek?.(kind,id)?.bytes??0;}catch{}
  useOriginalArtState(kind,id,bytes<=(kind==="mediaThumb"?8:4)*1024*1024);
  return null;
}
const nav: { id: Page; label: string; icon: string }[] = [
  { id: "home", label: "Início", icon: "home" },
  { id: "games", label: "Jogos", icon: "game" },
  { id: "trophies", label: "Conquistas", icon: "trophy" },
  { id: "gallery", label: "Galeria", icon: "image" },
  { id: "activity", label: "Atividade", icon: "activity" },
  { id: "stats", label: "Estatísticas", icon: "chart" },
];
export default function App() {
  return <ExperienceProvider><InterfaceBoundary><PlayHub /></InterfaceBoundary></ExperienceProvider>;
}
function PlayHub() {
  const {focus,focusedKey}=useFocus();
  const detailTabs=["Resumo","Troféus","Memórias"] as const;
  const [memoryEntry,setMemoryEntry]=useState<string|null>(null);
  const [settingsSection,setSettingsSection]=useState<SettingsSection>("language");
  const pendingHeaderFocus=useRef<string|null>(null);
  const {preferences,update,hydrated}=useExperience();
  const theme=preferences.theme;
  const momentLimit=preferences.momentLimit;
  const localSnapshot = useRef<Snapshot>(emptySnapshot);
  const [photoVisible,setPhotoVisible]=useState(false);
  const [pinEditorOpen,setPinEditorOpen]=useState(false);
  const [libraryPage, setLibraryPage] = useState(0);
  const [homeMomentPage, setHomeMomentPage] = useState(0);
  const [page, setPage] = useState<Page>("home"),
    [selected, setSelected] = useState<Game | null>(null),
    [trophy, setTrophy] = useState<Trophy | null>(null),
    [image, setImage] = useState<Memory | null>(null),
    [imageList, setImageList] = useState<Memory[]>([]),
    [rawSnapshot, setSnapshot] = useState<Snapshot>(emptySnapshot),
    [startupDone, setStartupDone] = useState(false),
    [deferredReady, setDeferredReady] = useState(false),
    [gameFilter, setGameFilter] = useState(false),
    [trophyFilter, setTrophyFilter] = useState("Todas"),
    [trophyGame, setTrophyGame] = useState("all"),
    [trophyPage, setTrophyPage] = useState(0),
    [query, setQuery] = useState(""),
    [keyboard, setKeyboard] = useState(false),
    [detailTab, setDetailTab] = useState("Resumo");
  const bootStart=useRef(Date.now());
  const showHolidayNotice=startupDone&&hydrated&&rawSnapshot.mode==="live"&&!keyboard&&!image&&!trophy&&!pinEditorOpen&&page!=="settings"&&page!=="diagnostics"&&preferences.holidayTheme&&!preferences.holidayNoticeSeen;
  const snapshot=useMemo(()=>visibleCollection(rawSnapshot,preferences.hiddenGames),[rawSnapshot,preferences.hiddenGames]);
  const [recovering,setRecovering]=useState(false);
  const [retrying,setRetrying]=useState(false);
  const readerNotice=rawSnapshot.mode==="unavailable"||rawSnapshot.diagnostics?.some(code=>code.startsWith("LOADER:")||code.startsWith("CACHE:REFRESH_")||code==="READER:REFRESH_UNAVAILABLE");
  function acceptSnapshot(value:Snapshot){
    const previous=localSnapshot.current;
    if(previous.games.length&&value.mode==="unavailable"&&value.diagnostics?.some(code=>code.startsWith("LOADER:"))){
      value={...previous,partial:true,fromCache:true,diagnostics:value.diagnostics};
    }
    localSnapshot.current=value;
    setSnapshot(value);
  }
  function retryReader(){
    if(retrying)return;
    setRetrying(true);
    void boundedStartup(readStartup,STARTUP_BUDGET_MS).then(({snapshot:value})=>{
      if(value.mode==="live"||!localSnapshot.current.games.length)acceptSnapshot(value);
      setRetrying(false);
    });
  }
  function recoverScreen(){
    const current=localSnapshot.current;
    acceptSnapshot({...current,diagnostics:["UI:RENDER",...(current.diagnostics??[]).filter(code=>code!=="UI:RENDER")]});
    setRecovering(true);
    update({libraryLayout:"classic_grid",uiLayout:"classic"});
    setQuery("");setLibraryPage(0);setGameFilter(false);setPhotoVisible(false);
    go("games",{silent:true});
  }
  const p = getThemePalette(theme, preferences.themeMode);
  useEffect(()=>{
    if(showHolidayNotice){
      pendingHeaderFocus.current=null;
      if(focusedKey!=="holiday-popup-keep"&&focusedKey!=="holiday-popup-off"){focus("holiday-popup-keep");}
      return;
    }
    if(pendingHeaderFocus.current){focus(pendingHeaderFocus.current);pendingHeaderFocus.current=null;}
  },[page,keyboard,selected?.id,detailTab,showHolidayNotice,focusedKey,focus]);
  useLayoutEffect(()=>{
    if(startupDone)focus("nav-home");
  },[startupDone,focus]);
  useNavigationEvents(event=>{
    if(!keyboard&&startupDone&&event.type==="move"&&focusedKey?.startsWith("nav-"))playTone(preferences.sound);
  });
  const homePreviews=useHomePreviews(snapshot);
  const latest=snapshot.games[0];
  const live=snapshot.mode==="live";
  const trackOpening=deferredReady&&artworkLimitMiB()>=192;
  const homeDetailsNeeded=live&&!!latest&&!latest.custom&&latest.detailLoaded===false;
  const latestDetails=useCollectionPage("game",latest?.id??"","",homeDetailsNeeded&&(startupDone||trackOpening));
  const initialTrophies=useTrophyWindow(trackOpening?snapshot:emptySnapshot,undefined,"all","Todas",0);
  const homeSnapshotForReady=latestDetails.value?{...snapshot,trophies:[...latestDetails.value.trophies.filter(t=>t.gameId===latest?.id),...snapshot.trophies]}:snapshot;
  const visibleHomeCoverIds=[...new Set([
    ...snapshot.games.slice(0,3).map(g=>g.id),
    ...spotlightGames(homeSnapshotForReady,3).games.map(g=>g.id),
  ])].filter(id=>/^(PPSA|CUSA|CUST)\d{5}$/.test(id));
  const featuredHomeTrophy=highlightedTrophy(homeSnapshotForReady);
  const featuredHomeTrophyId=featuredHomeTrophy&&featuredHomeTrophy.earned&&featuredHomeTrophy.stateKnown!==false&&/^(PPSA|CUSA|CUST)\d{5}-\d{4}$/.test(featuredHomeTrophy.id)?featuredHomeTrophy.id:"";
  const openingAssets:OpeningAsset[]=trackOpening?(()=>{
    const covers=[...snapshot.games.slice(0,8),...[...snapshot.games].sort((a,b)=>b.minutes-a.minutes).slice(0,5)];
    const trophies=[...initialTrophies.list,...(featuredHomeTrophy?[featuredHomeTrophy]:[])].filter(t=>t.earned&&t.stateKnown!==false);
    const previews=(homePreviews.firstMemories.length?homePreviews.firstMemories:snapshot.memories).filter(item=>item.gameId===latest?.id).slice(0,4);
    return [
      ...[...new Set(covers.map(g=>g.id))].filter(id=>/^(PPSA|CUSA|CUST)\d{5}$/.test(id)).map(id=>({kind:"cover" as const,id})),
      ...[...new Set(trophies.map(t=>t.id))].filter(id=>/^(PPSA|CUSA|CUST)\d{5}-\d{4}$/.test(id)).map(id=>({kind:"trophy" as const,id})),
      ...previews.filter(m=>!m.artKey&&!homePreviews.ids.has(m.id)).map(m=>({kind:"mediaThumb" as const,id:m.id})),
    ];
  })():[];
  useEffect(()=>subscribeStartupRefresh(acceptSnapshot),[]);
  const homeArt = useHomeArt(snapshot.games[0]);
  const homeRevealedRef=useRef(false);
  const [homeReadyTick,setHomeReadyTick]=useState(0);
  useEffect(() => setHomeMomentPage(0), [snapshot.games[0]?.id]);
  useEffect(() => setLibraryPage(0), [query, gameFilter]);
  useEffect(() => {
    let active = true;
    boundedStartup(readStartup, STARTUP_BUDGET_MS).then(({ snapshot: s, timedOut }) => {
      if (!active) return;
      const loaded = s.diagnostics ? s : {
        ...s,
        diagnostics: [timedOut ? "STARTUP:TIMEOUT" : s.mode === "demo" ? "PREVIEW:DEMO" : s.mode === "live" ? "READER:NO_CODES" : "STARTUP:FAILED"],
      };
      acceptSnapshot(loaded);
      setStartupDone(true);
    });
    return () => { active = false; };
  }, []);
  useEffect(()=>{
    if(!startupDone||!live)return;
    // Kick off visible Home covers and featured trophy icon immediately behind
    // the native animation so the reader can batch them together.
    for(const id of visibleHomeCoverIds){
      try{
        const cur=globalThis.__trofyArtwork?.peek?.("cover",id);
        if(!cur)prefetchArtwork("cover",id);
      }catch{}
    }
    if(featuredHomeTrophyId){
      try{
        const cur=globalThis.__trofyArtwork?.peek?.("trophy",featuredHomeTrophyId);
        if(!cur)prefetchArtwork("trophy",featuredHomeTrophyId);
      }catch{}
    }
  },[startupDone,live,visibleHomeCoverIds.join(","),featuredHomeTrophyId]);
  useEffect(() => {
    if (!startupDone) return;
    const reveal=()=>{
      if(homeRevealedRef.current)return;
      homeRevealedRef.current=true;
      // The compositor owns the launch artwork until Home is painted.
      try { globalThis.__trofyReadOnly?.notifyHomeReady?.(); } catch {}
      setDeferredReady(true);

    };
    if(homeRevealedRef.current)return;
    const art=globalThis.__trofyArtwork;
    const assetSettled=(kind:ArtKind,id:string)=>{
      if(!art?.peek)return true;
      try{
        const info=art.peek(kind,id);
        if(!info)return !art.prefetch;
        return !!(info.source||info.error||info.pending===false);
      }catch{return true;}
    };
    const allReady=!live||!snapshot.games.length||!art||(
      !visibleArtPending()&&!homeArt.pending
      &&!homePreviews.pending
      &&(!homeDetailsNeeded||!!latestDetails.value||!!latestDetails.error)
      &&visibleHomeCoverIds.every(id=>assetSettled("cover",id))
      &&(!featuredHomeTrophyId||assetSettled("trophy",featuredHomeTrophyId))
    );
    if(allReady||Date.now()-bootStart.current>=5000){reveal();return;}
    const pollTimer=setTimeout(()=>setHomeReadyTick(n=>n+1),16);
    return ()=>clearTimeout(pollTimer);
  }, [startupDone,live,snapshot.games.length,homeArt.pending,homePreviews.pending,homeDetailsNeeded,latestDetails.value,latestDetails.error,visibleHomeCoverIds.join(","),featuredHomeTrophyId,homeReadyTick]);
  const customMediaSig=snapshot.games
    .filter(g=>g.custom)
    .map(g=>`${g.id}:${g.linkedCaptureTitleId??""}:${g.title}`)
    .join("|");
  useEffect(()=>{
    if(!live)return;
    const changed=syncMediaIndexContext(preferences.includeAllProfiles,customMediaSig);
    if(changed&&homeRevealedRef.current){
      // Allow async savePreferences() to flush preferences.json before re-indexing.
      const timer=setTimeout(()=>startMediaIndex(),400);
      return ()=>clearTimeout(timer);
    }
  },[live,preferences.includeAllProfiles,customMediaSig]);
  const warmedGamesSig=useRef("");
  useEffect(()=>{
    if(!deferredReady||!live)return;
    const ids=snapshot.games.map(g=>g.id);
    const sig=ids.join(",");
    const shouldWarm=sig!==warmedGamesSig.current;
    const covers=shouldWarm?setTimeout(()=>{warmedGamesSig.current=sig;globalThis.__trofyArtwork?.warmCovers?.(ids);},16):undefined;
    const index=setTimeout(startMediaIndex,48);
    return ()=>{if(covers!==undefined)clearTimeout(covers);clearTimeout(index);};
  },[deferredReady,live,rawSnapshot]);
  const homeFocus=/^(?:horizon-tile|switch-tile|xmb-home|wall-home|compact-home)-(\d+)$/.exec(focusedKey??"");
  void homeFocus;
  function go(next: Page, options?: { settingsSection?: SettingsSection; silent?: boolean }) {
    if(next!==page){
      cancelPrefetchArtwork();
      if(!options?.silent)playIfQuiet(preferences.sound);
    }
    if(next!=="games")setRecovering(false);
    if(next==="settings"){
      if(options?.settingsSection)setSettingsSection(options.settingsSection);
      else if(page!=="diagnostics")setSettingsSection("language");
    }
    if(next==="trophies"&&next!==page){
      setTrophyFilter("Todas");
      setTrophyGame("all");
      pendingHeaderFocus.current="trophy-filter-Todas";
    }
    setPage(next);
    setSelected(null);
    setImage(null);
    setTrophy(null);
    setTrophyPage(0);
    setKeyboard(false);
  }
  function changeDetail(tab:string, fromPress = false) {
    const key="detail-"+tab;
    if(tab===detailTab){focus(key);return;}
    if(fromPress)playSectionTone(cue.record);
    pendingHeaderFocus.current=key;
    setDetailTab(tab);
    setTrophyPage(0);
  }
  function open(g: Game, tab:string="Resumo") {
    playSectionTone(cue.record);
    pendingHeaderFocus.current="detail-"+tab;
    setSelected(g);
    setDetailTab(tab);
    setTrophyPage(0);
  }
  function search() {
    if(!keyboard)playTone(cue.keyboardOpen);
    setKeyboard(true);
  }
  function closeSearch() {
    playTone(cue.keyboardClose);
    setKeyboard(false);
  }
  function goToTab(next: Page) {
    if (next===page&&!keyboard) {
      if (focus(`nav-${next}`))playTone(preferences.sound);
    } else {
      pendingHeaderFocus.current=`nav-${next}`;
      go(next);
    }
  }
  function back() {
    if (keyboard) {
      closeSearch();
      return true;
    }
    if (image) {
      playSectionTone(cue.back);
      setImage(null);
      setImageList([]);
      return true;
    }
    if (trophy) { playSectionTone(cue.back); setTrophy(null); return true; }
    if (selected) {
      playSectionTone(cue.back);
      setSelected(null);
      return true;
    }
    if (page === "games" && query) {
      playSectionTone(cue.back);
      setQuery("");
      setGameFilter(false);
      setLibraryPage(0);
      focus("library-all");
      return true;
    }
    if (page !== "home") {
      playSectionTone(cue.back);
      go(page === "diagnostics" ? "settings" : "home", { silent: true });
      return true;
    }
    return false;
  }
  function tabs(action: string) {
    if (showHolidayNotice) return true;
    if (keyboard || image || trophy || !startupDone) return false;
    if(action==="touchpad"){playSectionTone(cue.record);go("settings",{silent:true});return true;}
    if (action !== "l1" && action !== "r1") return false;
    if (selected) {
      playSectionTone(preferences.sound);
      const current=detailTabs.findIndex(tab=>tab===detailTab);
      changeDetail(detailTabs[(current+(action==="r1"?1:2))%detailTabs.length]);
    } else {
      const focusedTab=nav.findIndex(n=>focusedKey===`nav-${n.id}`);
      const currentTab=nav.findIndex(n=>n.id===page);
      if(currentTab<0)return true;
      const i=focusedKey==="nav-search"?nav.length:focusedTab>=0?focusedTab:currentTab;
      const next=i+(action==="r1"?1:-1);
      if(next<0||next>nav.length)return true;
      if(next===nav.length){if(focus("nav-search"))playTone(preferences.sound);}
      else goToTab(nav[next].id);
    }
    return true;
  }
  function openImage(memory: Memory, list?: Memory[]) {
    playSectionTone(cue.record);
    setImage(memory);
    setImageList(list && list.length ? list : [memory]);
  }
  function openTrophy(item: Trophy) {
    playSectionTone(cue.record);
    setTrophy(item);
  }
  const props: ScreenProps = {
    p,
    s: snapshot,
    go,
    open,
    show: openImage,
    inspect: openTrophy,
    demo: () => setSnapshot(demoSnapshot),
    momentLimit,
    homeArt,
    homeMomentPage,
    setHomeMomentPage,
  };
  const trophyProps = {
    ...props,
    filter: trophyFilter,
    setFilter: setTrophyFilter,
    gameId: trophyGame,
    setGameId: setTrophyGame,
    index: trophyPage,
    setIndex: setTrophyPage,
  };
  function dismissHolidayNotice(disable: boolean) {
    playSectionTone(disable ? cue.back : cue.record);
    update(disable ? { holidayNoticeSeen: true, holidayTheme: false } : { holidayNoticeSeen: true });
    pendingHeaderFocus.current = selected ? `detail-${detailTab}` : page === "games" ? "library-all" : `nav-${page}`;
    focus(pendingHeaderFocus.current);
  }
  function settings() {
    return <Settings p={p} games={rawSnapshot.games} initialSection={settingsSection} diagnostics={()=>go("diagnostics",{silent:true})} onOpenPinEditor={()=>setPinEditorOpen(true)}/>;
  }
  function content() {
    if (selected)
      return (
        <>
          <View
            style={{
              height: 48,
              flexDirection: "row",
              alignItems: "center",
              gap: 16,
            }}
          >
            <Button p={p} focusKey="detail-back" nextFocusDown={"detail-"+detailTab} onPress={() => { playSectionTone(cue.back); setSelected(null); }}>
              <Icon name="back" color={p.accent} />
              <Label color={p.accent}>Voltar</Label>
            </Button>
            <Label translate={false} size={30} bold color={p.ink} lines={1} style={{flex:1}}>
              {selected.title}
            </Label>
          </View>
          <Box y={56} w={500}>
            <SelectionRail p={p} selected={"detail-"+detailTab} showConfirmed choices={detailTabs.map(tab=>({
              id:"detail-"+tab,label:tab,width:138,activate:()=>changeDetail(tab,true),
              navigation:{nextFocusUp:"detail-back",nextFocusDown:tab!==detailTab?"detail-"+tab:
                tab==="Resumo"?"detail-summary-content":tab==="Troféus"?(selected.total||snapshot.trophies.some(t=>t.gameId===selected.id)?"trophy-filter-"+trophyFilter:"detail-Troféus"):memoryEntry??"detail-Memórias"}
            }))}/>
          </Box>
          <Box y={110} w={1290}>
            {detailTab === "Resumo" ? (
              <GameSummary {...props} game={selected} setTab={changeDetail} />
            ) : detailTab === "Troféus" ? (
              <Trophies {...trophyProps} game={selected} />
            ) : (
              <Gallery {...props} game={selected} onDetailEntry={setMemoryEntry} />
            )}
          </Box>
        </>
      );
    if (
      snapshot.mode === "unavailable" &&
      page !== "home" &&
      page !== "diagnostics" &&
      page !== "settings"
    )
      return (
        <Empty
          p={p}
          title="Não foi possível ler sua coleção"
          subtitle="Abra Configurações para consultar o diagnóstico de leitura. Seus dados não foram alterados."
          action="Configurações"
          onAction={() => go("settings")}
        />
      );
    switch (page) {
      case "home":
        return <Home {...props} />;
      case "games":
        return (
          <Games
            {...props}
            libraryPage={libraryPage}
            setLibraryPage={setLibraryPage}
            filter={gameFilter}
            setFilter={setGameFilter}
            query={query}
            search={search}
            clear={() => setQuery("")}
          />
        );
      case "trophies":
        return <Trophies {...trophyProps} />;
      case "gallery":
        return <Gallery {...props} />;
      case "activity":
        return <Activity {...props} />;
      case "stats":
        return <Stats {...props} />;
      case "settings":
        return settings();
      case "diagnostics":
        return <Diagnostics p={p} snapshot={visibleCollection(localSnapshot.current,preferences.hiddenGames)} close={() => go("settings")} />;
    }
  }
  const carousel=page==="games"&&!selected;
  const albumGallery=page==="gallery"&&!selected;
  const mediaActive=albumGallery||!!image||!!selected&&detailTab==="Memórias";
  useLayoutEffect(()=>{if(!image)globalThis.__trofyArtwork?.mediaPriority?.(mediaActive,false);},[mediaActive,image]);
  return (
    <FocusScope autoFocus={!carousel} onBack={back} onAction={tabs}>
      <View
        style={{
          width: 1600,
          height: 900,
          backgroundColor: p.bg,
          overflow: "hidden",
        }}
      >
        {openingAssets.map(asset=><OpeningImage key={asset.kind+":"+asset.id} {...asset}/>)}
        <InterfaceBoundary key={recovering?"classic":"screen"} onRecover={recovering?undefined:recoverScreen}>
        <ArtworkActivity active={!image&&!trophy}>
        {selected ? <GameBackdrop key={`backdrop-${selected.id}`} game={selected} p={p} cachedSource={selected.id === snapshot.games[0]?.id && homeArt.wallpaper ? homeArt.source : undefined} /> : null}
        <FocusScope key={`${page}:${selected?.id ?? "overview"}`} autoFocus={!carousel}>
          {!startupDone ? <Box w={1600} h={900} c={p.bg} /> : page === "diagnostics" ? content() : carousel ? <InterfaceBoundary key={preferences.libraryLayout} onRecover={recovering?undefined:recoverScreen}><LibraryCarousel {...props} onPhotoVisibilityChange={setPhotoVisible} index={libraryPage} setIndex={setLibraryPage} filter={gameFilter} setFilter={setGameFilter} query={query} clearQuery={()=>setQuery("")} search={search} openTrophies={g=>open(g,"Troféus")}/></InterfaceBoundary> : albumGallery?<AlbumGallery {...props} search={search}/>: page === "home" && !selected ? <Home {...props} /> : <>
            {!selected&&page!=="settings"&&page!=="stats"&&<Box x={155} y={108} w={1290}><CollectionMetrics s={snapshot} p={p} width={1290} /></Box>}
            <Box x={155} y={page==="settings"?110:selected||page==="stats"?128:190} w={1290} h={658}>{content()}</Box>
          </>}
          {startupDone&&page!=="diagnostics"&&!carousel&&!albumGallery ? <ConsoleHeader p={p} s={snapshot} page={page} home={page === "home" && !selected} go={go} search={search} trophyFilter={trophyFilter} /> : null}
        </FocusScope>
        </ArtworkActivity>
        </InterfaceBoundary>
        {startupDone&&readerNotice&&page==="home"&&!image&&!keyboard?<Box x={400} y={760} w={800} h={64} c={p.card} style={{alignItems:"center",justifyContent:"center"}}>
          <Button p={p} focusKey="reader-retry" onPress={retryReader}>
            <Label translate={false} size={20} color={p.ink}>{retrying?"Checking elfldr…":"Check elfldr on port 9021 · Retry"}</Label>
          </Button>
        </Box>:null}
        {startupDone&&page!=="diagnostics"&&!photoVisible?<HeaderUnderline p={p} page={page} home={page==="home"&&!selected} focusedKey={focusedKey}/>:null}
        {startupDone&&page!=="diagnostics"&&!carousel?<Footer background={p.bg} right={snapshot.mode==="demo"?<Label size={12} color={p.muted}>Demonstração · Dados ilustrativos</Label>:undefined}>
          <ControlHint control="X" label={focusedKey?.startsWith("nav-")?"Selecionar":focusedKey?.startsWith("memory-")?"Abrir prévia":focusedKey?.startsWith("trophy-card-")?"Ver conquista":page==="home"||page==="activity"||page==="stats"?"Abrir registro":"Selecionar"} color={p.muted}/>
          {page!=="home"||selected?<ControlHint control="○" label="Voltar" color={p.muted}/>:null}
          {albumGallery?<ControlHint control="△" label="Filtrar" color={p.muted}/>:null}
          {page!=="settings"?<ControlHint control={page==="gallery"?"L2 / R2":"L1 / R1"} label={page==="gallery"?"Rolar":"Navegar"} color={p.muted}/>:null}
          <ControlHint control="options" label="Sair" color={p.muted}/>
        </Footer>:null}
        {keyboard?<SearchKeyboard p={p} initial={query} submit={text=>{closeSearch();setQuery(text);go("games");}} close={closeSearch}
          shoulder={action=>{if(action==="l1"){closeSearch();goToTab("stats");}}}/>:null}
        {trophy ? <TrophyDetail trophy={trophy} snapshot={snapshot} p={p} show={openImage} close={() => { playSectionTone(cue.back); setTrophy(null); }} /> : null}
        {image ? (
          <MediaViewer
            initial={image}
            initialList={imageList}
            live={live}
            close={() => {
              playSectionTone(cue.back);
              setImage(null);
              setImageList([]);
            }}
          />
        ) : null}
        {startupDone ? <SeasonalSnow active={!image && !keyboard && !pinEditorOpen} /> : null}
        {showHolidayNotice ? (
          <Box w={1600} h={900} c="#0812249E" style={{ zIndex: 14 }}>
            <FocusScope autoFocus trap onBack={() => { dismissHolidayNotice(false); return true; }} onAction={() => true}>
              <Box
                x={530}
                y={300}
                w={540}
                h={300}
                c={p.card}
                style={{
                  borderRadius: 16,
                  borderWidth: 1,
                  borderColor: p.line,
                  paddingTop: 30,
                  paddingBottom: 30,
                  paddingLeft: 32,
                  paddingRight: 32,
                  justifyContent: "space-between",
                }}
              >
                <View>
                  <View style={{ flexDirection: "row", alignItems: "center", gap: 10 }}>
                    <View style={{ width: 26, height: 26, borderRadius: 7, backgroundColor: "#D9383A", alignItems: "center", justifyContent: "center" }}>
                      <TrofyMark size={16} />
                    </View>
                    <Label size={12} bold color={p.accent} style={{ letterSpacing: 1.4 }}>TEMA DE NATAL</Label>
                  </View>
                  <Label size={24} bold color={p.ink} style={{ marginTop: 14 }}>Clima de Natal ativado</Label>
                  <Label size={16} color={p.muted} lines={3} style={{ marginTop: 10, lineHeight: 24 }}>
                    Adicionamos neve caindo e o gorro de Papai Noel no Play Hub. Se preferir o visual clássico, você pode desativar em Configurações → Interface.
                  </Label>
                </View>
                <View style={{ flexDirection: "row", gap: 12 }}>
                  <Button
                    p={p}
                    focusKey="holiday-popup-keep"
                    label="Continuar"
                    onPress={() => dismissHolidayNotice(false)}
                    nextFocusLeft="holiday-popup-keep"
                    nextFocusRight="holiday-popup-off"
                    nextFocusUp="holiday-popup-keep"
                    nextFocusDown="holiday-popup-keep"
                    style={{
                      flex: 1,
                      height: 46,
                      paddingTop: 0,
                      paddingBottom: 0,
                      borderRadius: 10,
                      justifyContent: "center",
                      backgroundColor: focusedKey === "holiday-popup-keep" ? p.accent : p.soft,
                      borderColor: focusedKey === "holiday-popup-keep" ? p.accent : p.line,
                    }}
                  >
                    <Label size={15} bold color={focusedKey === "holiday-popup-keep" ? "#FFFFFF" : p.ink}>Continuar</Label>
                  </Button>
                  <Button
                    p={p}
                    focusKey="holiday-popup-off"
                    label="Desativar agora"
                    onPress={() => dismissHolidayNotice(true)}
                    nextFocusLeft="holiday-popup-keep"
                    nextFocusRight="holiday-popup-off"
                    nextFocusUp="holiday-popup-off"
                    nextFocusDown="holiday-popup-off"
                    style={{
                      width: 196,
                      height: 46,
                      paddingTop: 0,
                      paddingBottom: 0,
                      borderRadius: 10,
                      justifyContent: "center",
                      backgroundColor: focusedKey === "holiday-popup-off" ? p.accent : p.card,
                      borderColor: focusedKey === "holiday-popup-off" ? p.accent : p.line,
                    }}
                  >
                    <Label size={15} bold color={focusedKey === "holiday-popup-off" ? "#FFFFFF" : p.ink}>Desativar agora</Label>
                  </Button>
                </View>
              </Box>
            </FocusScope>
          </Box>
        ) : null}
        {pinEditorOpen ? <PinEditorModal p={p} close={() => setPinEditorOpen(false)} /> : null}
      </View>
    </FocusScope>
  );
}
