import {SelectionRail} from "./selection";
import { useEffect, useLayoutEffect, useRef, useState } from "react";
import { View, FocusScope,useFocus,useNavigationEvents } from "@ps5-react/core";
import {SearchKeyboard} from "./search-keyboard";
import {ControlHint,Footer} from "./footer";
import { Home } from "./home";
import { useHomeArt } from "./home-art";
import {useHomePreviews} from "./home-previews";
import {useCollectionPage} from "./collection-pages";
import {highlightedTrophy} from "./home-data";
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
  palettes,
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
import {cue,ExperienceProvider,useExperience,getHolidayMusicStartedAt,playIfQuiet,playSectionTone,playTone} from "./experience";
import {SeasonalSnow} from "./seasonal-snow";
import {Settings,type SettingsSection} from "./settings";
import {PinEditorModal} from "./web-settings";
import {PlaytimeEditorModal} from "./playtime-editor";
import {MediaViewer} from "./media-viewer";
import {useAppUpdate,formatMegabytes} from "./update";
import config from "./app.json";
const appVersion=config.version.split(".").map(Number).join(".");
import {visibleCollection} from "./visibility";
import {ArtworkActivity,artworkLimitMiB,useOriginalArtState} from "./original-art";
import type {ArtKind} from "./original-art";
import {Opening,TrofyMark} from "./brand";
import {captureTitle} from "./i18n";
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
  return <ExperienceProvider><InterfaceBoundary><TrofyApp /></InterfaceBoundary></ExperienceProvider>;
}
function TrofyApp() {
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
  const [confirmApplyOpen,setConfirmApplyOpen]=useState(false);
  const [editPlaytimeGame,setEditPlaytimeGame]=useState<Game|null>(null);
  const [libraryPage, setLibraryPage] = useState(0);
  const [homeMomentPage, setHomeMomentPage] = useState(0);
  const [page, setPage] = useState<Page>("home"),
    [selected, setSelected] = useState<Game | null>(null),
    [trophy, setTrophy] = useState<Trophy | null>(null),
    [image, setImage] = useState<Memory | null>(null),
    [imageList, setImageList] = useState<Memory[]>([]),
    [rawSnapshot, setSnapshot] = useState<Snapshot>(emptySnapshot),
    [opening, setOpening] = useState(true),
    [splashExit, setSplashExit] = useState(false),
    [gameFilter, setGameFilter] = useState(false),
    [trophyFilter, setTrophyFilter] = useState("Todas"),
    [trophyGame, setTrophyGame] = useState("all"),
    [trophyPage, setTrophyPage] = useState(0),
    [query, setQuery] = useState(""),
    [keyboard, setKeyboard] = useState(false),
    [detailTab, setDetailTab] = useState("Resumo");
  const appUpdate=useAppUpdate({
    currentVersion:appVersion,
    autoCheck:false,
    startupReady:!opening,
    inUpdateSettings:page==="settings"&&settingsSection==="update",
    onApplying:()=>{(globalThis as {__ps5ReactNative?:{exit?:()=>void}}).__ps5ReactNative?.exit?.();},
  });
  const updateAvailable=appUpdate.status.available||appUpdate.status.state==="ready";
  const showUpdatePopup=!opening&&!keyboard&&!image&&!trophy&&!pinEditorOpen&&page!=="settings"&&page!=="diagnostics"&&updateAvailable&&Boolean(appUpdate.status.latestVersion)&&appUpdate.status.latestVersion!==preferences.dismissedUpdateVersion&&appUpdate.status.state!=="applying";
  const showHolidayNotice=!opening&&hydrated&&rawSnapshot.mode==="live"&&!showUpdatePopup&&!keyboard&&!image&&!trophy&&!pinEditorOpen&&page!=="settings"&&page!=="diagnostics"&&preferences.holidayTheme&&!preferences.holidayNoticeSeen;
  const snapshot=visibleCollection(rawSnapshot,preferences.hiddenGames);
  const p = palettes[theme];
  useEffect(()=>{
    if(confirmApplyOpen){
      pendingHeaderFocus.current=null;
      if(focusedKey!=="apply-popup-confirm"&&focusedKey!=="apply-popup-cancel"){focus("apply-popup-confirm");}
      return;
    }
    if(showUpdatePopup){
      pendingHeaderFocus.current=null;
      if(focusedKey!=="update-popup-open"&&focusedKey!=="update-popup-later"){focus("update-popup-open");}
      return;
    }
    if(showHolidayNotice){
      pendingHeaderFocus.current=null;
      if(focusedKey!=="holiday-popup-keep"&&focusedKey!=="holiday-popup-off"){focus("holiday-popup-keep");}
      return;
    }
    if(pendingHeaderFocus.current){focus(pendingHeaderFocus.current);pendingHeaderFocus.current=null;}
  },[page,keyboard,selected?.id,detailTab,confirmApplyOpen,showUpdatePopup,showHolidayNotice,focusedKey,focus]);
  useLayoutEffect(()=>{
    if(splashExit)focus("nav-home");
  },[splashExit,focus]);
  useNavigationEvents(event=>{
    if(!keyboard&&!opening&&event.type==="move"&&focusedKey?.startsWith("nav-"))playTone(preferences.sound);
  });
  const homePreviews=useHomePreviews(snapshot);
  const latest=snapshot.games[0];
  const live=snapshot.mode==="live";
  const trackOpening=opening||artworkLimitMiB()>=192;
  const galleryOpening=useCollectionPage("media",latest?.id??"","",live&&trackOpening&&!latest?.custom);
  const latestDetails=useCollectionPage("game",latest?.id??"","",live&&trackOpening&&!latest?.custom&&latest?.detailLoaded===false);
  const initialTrophies=useTrophyWindow(snapshot,undefined,"all","Todas",0);
  const openingAssets:OpeningAsset[]=trackOpening?(()=>{
    const featured=highlightedTrophy({...snapshot,trophies:[...(latestDetails.value?.trophies.filter(t=>t.gameId===latest?.id)??[]),...snapshot.trophies]});
    const covers=[...snapshot.games.slice(0,8),...[...snapshot.games].sort((a,b)=>b.minutes-a.minutes).slice(0,5)];
    const trophies=[...initialTrophies.list,...(featured?[featured]:[])].filter(t=>t.earned&&t.stateKnown!==false);
    const previews=(galleryOpening.value?.memories??snapshot.memories).filter(item=>item.gameId===latest?.id).slice(0,4);
    return [
      ...[...new Set(covers.map(g=>g.id))].filter(id=>/^(PPSA|CUSA|CUST)\d{5}$/.test(id)).map(id=>({kind:"cover" as const,id})),
      ...[...new Set(trophies.map(t=>t.id))].filter(id=>/^(PPSA|CUSA|CUST)\d{5}-\d{4}$/.test(id)).map(id=>({kind:"trophy" as const,id})),
      ...previews.filter(m=>!m.artKey&&!homePreviews.ids.has(m.id)).map(m=>({kind:"mediaThumb" as const,id:m.id})),
    ];
  })():[];
  useEffect(()=>subscribeStartupRefresh(value=>{localSnapshot.current=value;setSnapshot(value);}),[]);
  const homeArt = useHomeArt(snapshot.games[0]);
  const visualsReady=useRef(false);
  const openingImages=useRef(openingAssets);
  openingImages.current=openingAssets;
  visualsReady.current=!homeArt.pending&&!homePreviews.pending&&!initialTrophies.pending;
  useEffect(() => setHomeMomentPage(0), [snapshot.games[0]?.id]);
  useEffect(() => setLibraryPage(0), [query, gameFilter]);
  useEffect(() => {
    let active = true;
    let reveal: ReturnType<typeof setTimeout>,
      done: ReturnType<typeof setTimeout>;
    boundedStartup(readStartup, STARTUP_BUDGET_MS).then(({ snapshot: s, timedOut }) => {
      if (!active) return;
      const loaded = s.diagnostics ? s : {
        ...s,
        diagnostics: [timedOut ? "STARTUP:TIMEOUT" : s.mode === "demo" ? "PREVIEW:DEMO" : s.mode === "live" ? "READER:NO_CODES" : "STARTUP:FAILED"],
      };
      localSnapshot.current = loaded;
      setSnapshot(loaded);
      const shownAt=Date.now();
      const revealWhenReady=()=>{
        if(!active)return;
        const bridge=globalThis.__trofyArtwork;
        let imagesReady=true;
        try{imagesReady=!bridge?.peek||openingImages.current.every(({kind,id})=>bridge.peek?.(kind,id)?.pending===false);}catch{}
        const ready=visualsReady.current&&imagesReady;
        // A small first view, never the entire collection. Broken or stalled
        // assets cannot hold the splash beyond this fixed preparation window.
        if(!ready&&Date.now()-shownAt<5000){reveal=setTimeout(revealWhenReady,75);return;}
        const musicAt=loaded.mode==="live"?getHolidayMusicStartedAt():0;
        if(musicAt>0&&Date.now()-musicAt<6300&&Date.now()-shownAt<7800){reveal=setTimeout(revealWhenReady,50);return;}
        setSplashExit(true);
        done = setTimeout(() => {
          if (active) setOpening(false);
        }, preferences.motion ? 900 : 100);
      };
      reveal=setTimeout(revealWhenReady,300);
    });
    return () => {
      active = false;
      clearTimeout(reveal);
      clearTimeout(done);
    };
  }, []);
  function go(next: Page, options?: { settingsSection?: SettingsSection; silent?: boolean }) {
    if(next!==page&&!options?.silent)playIfQuiet(preferences.sound);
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
    if (editPlaytimeGame) { playSectionTone(cue.back); setEditPlaytimeGame(null); return true; }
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
    if (showUpdatePopup || showHolidayNotice) return true;
    if (keyboard || image || trophy || opening || editPlaytimeGame) return false;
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
  function handlePlaytimeSaved(id: string, minutes: number, reset: boolean) {
    const patch = (snap: Snapshot): Snapshot => ({
      ...snap,
      games: snap.games.map((g) => {
        if (g.id !== id) return g;
        if (reset) {
          const sys = typeof g.systemMinutes === "number" ? g.systemMinutes : 0;
          return { ...g, minutes: sys, timeKnown: sys > 0 || !g.custom, playtimeOverridden: false };
        }
        return { ...g, minutes, timeKnown: true, playtimeOverridden: !g.custom };
      }),
    });
    localSnapshot.current = patch(localSnapshot.current);
    setSnapshot(patch);
    setSelected((cur) => cur && cur.id === id ? patch({ ...rawSnapshot, games: [cur] }).games[0] : cur);
  }
  const props: ScreenProps = {
    p,
    s: snapshot,
    go,
    open,
    show: openImage,
    updateAvailable,
    inspect: openTrophy,
    demo: () => setSnapshot(demoSnapshot),
    momentLimit,
    homeArt,
    homeMomentPage,
    setHomeMomentPage,
    onPlaytimeChange: handlePlaytimeSaved,
    onEditPlaytime: setEditPlaytimeGame,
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
  function dismissUpdatePopup() {
    if(appUpdate.status.latestVersion)update({dismissedUpdateVersion:appUpdate.status.latestVersion});
    pendingHeaderFocus.current=selected?`detail-${detailTab}`:page==="games"?"library-all":`nav-${page}`;
    focus(pendingHeaderFocus.current);
  }
  function dismissHolidayNotice(disable: boolean) {
    playSectionTone(disable ? cue.back : cue.record);
    update(disable ? { holidayNoticeSeen: true, holidayTheme: false } : { holidayNoticeSeen: true });
    pendingHeaderFocus.current = selected ? `detail-${detailTab}` : page === "games" ? "library-all" : `nav-${page}`;
    focus(pendingHeaderFocus.current);
  }
  function openUpdateFromPopup() {
    playSectionTone(cue.record);
    if(appUpdate.status.latestVersion)update({dismissedUpdateVersion:appUpdate.status.latestVersion});
    pendingHeaderFocus.current=appUpdate.status.available||appUpdate.status.state==="ready"||appUpdate.status.state==="downloading"?"settings-update-action":"settings-update-check";
    go("settings",{settingsSection:"update",silent:true});
  }
  function settings() {
    return <Settings p={p} games={rawSnapshot.games} initialSection={settingsSection} appUpdate={appUpdate} diagnostics={()=>go("diagnostics",{silent:true})} onOpenPinEditor={()=>setPinEditorOpen(true)} onRequestApply={()=>setConfirmApplyOpen(true)}/>;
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
        {(opening||artworkLimitMiB()>=192?openingAssets:[]).map(asset=><OpeningImage key={asset.kind+":"+asset.id} {...asset}/>)}
        <ArtworkActivity active={!image&&!trophy}>
        {selected ? <GameBackdrop key={`backdrop-${selected.id}`} game={selected} p={p} cachedSource={selected.id === snapshot.games[0]?.id && homeArt.wallpaper ? homeArt.source : undefined} /> : null}
        <FocusScope key={`${page}:${selected?.id ?? "overview"}`} autoFocus={!carousel}>
          {page === "diagnostics" ? content() : carousel ? <LibraryCarousel {...props} onPhotoVisibilityChange={setPhotoVisible} index={libraryPage} setIndex={setLibraryPage} filter={gameFilter} setFilter={setGameFilter} query={query} clearQuery={()=>setQuery("")} search={search} openTrophies={g=>open(g,"Troféus")}/> : albumGallery?<AlbumGallery {...props} search={search}/>: page === "home" && !selected ? <Home {...props} /> : <>
            {!selected&&page!=="settings"&&page!=="stats"&&<Box x={155} y={108} w={1290}><CollectionMetrics s={snapshot} p={p} width={1290} /></Box>}
            <Box x={155} y={page==="settings"?110:selected||page==="stats"?128:190} w={1290} h={658}>{content()}</Box>
          </>}
          {page!=="diagnostics"&&!carousel&&!albumGallery ? <ConsoleHeader p={p} s={snapshot} page={page} home={page === "home" && !selected} go={go} search={search} trophyFilter={trophyFilter} updateAvailable={updateAvailable} /> : null}
        </FocusScope>
        </ArtworkActivity>
        {page!=="diagnostics"&&!photoVisible?<HeaderUnderline p={p} page={page} home={page==="home"&&!selected} focusedKey={focusedKey}/>:null}
        {page!=="diagnostics"&&!carousel?<Footer background={p.bg} right={snapshot.mode==="demo"?<Label size={12} color={p.muted}>Demonstração · Dados ilustrativos</Label>:undefined}>
          <ControlHint control="X" label={showUpdatePopup?"Selecionar":focusedKey?.startsWith("nav-")?"Selecionar":focusedKey?.startsWith("memory-")?"Abrir prévia":focusedKey?.startsWith("trophy-card-")?"Ver conquista":page==="home"||page==="activity"||page==="stats"?"Abrir registro":"Selecionar"} color={p.muted}/>
          {!showUpdatePopup&&(page!=="home"||selected)?<ControlHint control="○" label="Voltar" color={p.muted}/>:null}
          {!showUpdatePopup&&page!=="settings"?<ControlHint control={page==="gallery"?"L2 / R2":"L1 / R1"} label={page==="gallery"?"Rolar":"Navegar"} color={p.muted}/>:null}
          <ControlHint control="options" label="Sair" color={p.muted}/>
        </Footer>:null}
        {keyboard?<SearchKeyboard p={p} initial={query} submit={text=>{closeSearch();setQuery(text);go("games");}} close={closeSearch}
          shoulder={action=>{if(action==="l1"){closeSearch();goToTab("stats");}}}/>:null}
        {editPlaytimeGame ? <PlaytimeEditorModal p={p} game={editPlaytimeGame} onClose={() => setEditPlaytimeGame(null)} onSaved={(id, minutes, reset) => handlePlaytimeSaved(id, minutes, reset)} /> : null}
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
        {showUpdatePopup ? (() => {
          const popupSizeBytes = appUpdate.status.bytesTotal || appUpdate.status.size;
          const popupSize = popupSizeBytes > 0 ? formatMegabytes(popupSizeBytes) : "—";
          return (
            <Box w={1600} h={900} c="#0812249E" style={{ zIndex: 14 }}>
              <FocusScope autoFocus trap onBack={() => true} onAction={() => true}>
                <Box
                  x={530}
                  y={284}
                  w={540}
                  h={332}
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
                      <View
                        style={{
                          width: 26,
                          height: 26,
                          borderRadius: 7,
                          backgroundColor: "#0B2E82",
                          alignItems: "center",
                          justifyContent: "center",
                        }}
                      >
                        <TrofyMark size={16} />
                      </View>
                      <View style={{ flexDirection: "row", alignItems: "center", gap: 6 }}>
                        <Label translate={false} size={12} bold color={p.muted} style={{ letterSpacing: 1.4 }}>
                          TROFY
                        </Label>
                        <Label translate={false} size={12} bold color={p.muted}>
                          ·
                        </Label>
                        <Label size={12} bold color={p.muted} style={{ letterSpacing: 1.4 }}>
                          ATUALIZAÇÃO
                        </Label>
                      </View>
                    </View>

                    <Label size={26} bold color={p.ink} style={{ marginTop: 16 }}>
                      Atualização disponível
                    </Label>
                    <Label size={15} color={p.muted} lines={2} style={{ marginTop: 6 }}>
                      Nenhuma instalação automática acontece sem a sua confirmação.
                    </Label>

                    <View style={{ height: 1, backgroundColor: p.soft, marginTop: 18, marginBottom: 14 }} />

                    <View style={{ flexDirection: "row", justifyContent: "space-between", alignItems: "center" }}>
                      <View style={{ flexDirection: "row", alignItems: "center", gap: 5 }}>
                        <Label translate={false} size={14} color={p.muted}>
                          {`v${appUpdate.status.currentVersion} →`}
                        </Label>
                        <Label translate={false} size={14} bold color={p.ink}>
                          {`v${appUpdate.status.latestVersion}`}
                        </Label>
                      </View>
                      <View style={{ flexDirection: "row", alignItems: "center", gap: 6 }}>
                        <Label size={14} color={p.muted}>Tamanho</Label>
                        <Label translate={false} size={14} bold color={p.ink}>{popupSize}</Label>
                      </View>
                    </View>
                  </View>

                  <View style={{ flexDirection: "row", alignItems: "center", gap: 12 }}>
                    <View
                      style={{
                        flex: 1,
                        borderRadius: 12,
                        borderWidth: 2,
                        borderColor: focusedKey === "update-popup-open" ? "#082F6D" : "transparent",
                      }}
                    >
                      <Button
                        p={p}
                        focusKey="update-popup-open"
                        label="Atualizar"
                        pressScale={0.97}
                        onPress={openUpdateFromPopup}
                        nextFocusLeft="update-popup-open"
                        nextFocusRight="update-popup-later"
                        nextFocusUp="update-popup-open"
                        nextFocusDown="update-popup-open"
                        style={{
                          height: 46,
                          paddingTop: 0,
                          paddingBottom: 0,
                          borderRadius: 10,
                          borderWidth: 1,
                          backgroundColor: focusedKey === "update-popup-open" ? p.accent : p.card,
                          borderColor: focusedKey === "update-popup-open" ? p.accent : p.line,
                          justifyContent: "center",
                          gap: 8,
                        }}
                      >
                        <Icon name="download" size={17} color={focusedKey === "update-popup-open" ? "#FFFFFF" : p.ink} />
                        <Label size={15} bold color={focusedKey === "update-popup-open" ? "#FFFFFF" : p.ink}>Atualizar</Label>
                      </Button>
                    </View>
                    <View
                      style={{
                        width: 158,
                        borderRadius: 12,
                        borderWidth: 2,
                        borderColor: focusedKey === "update-popup-later" ? "#082F6D" : "transparent",
                      }}
                    >
                      <Button
                        p={p}
                        focusKey="update-popup-later"
                        label="Depois"
                        pressScale={0.97}
                        onPress={() => { playSectionTone(cue.back); dismissUpdatePopup(); }}
                        nextFocusLeft="update-popup-open"
                        nextFocusRight="update-popup-later"
                        nextFocusUp="update-popup-later"
                        nextFocusDown="update-popup-later"
                        style={{
                          height: 46,
                          paddingTop: 0,
                          paddingBottom: 0,
                          borderRadius: 10,
                          borderWidth: 1,
                          justifyContent: "center",
                          backgroundColor: focusedKey === "update-popup-later" ? p.accent : p.card,
                          borderColor: focusedKey === "update-popup-later" ? p.accent : p.line,
                        }}
                      >
                        <Label size={15} bold color={focusedKey === "update-popup-later" ? "#FFFFFF" : p.ink}>Depois</Label>
                      </Button>
                    </View>
                  </View>
                </Box>
              </FocusScope>
            </Box>
          );
        })() : null}
        {!opening ? <SeasonalSnow active={!keyboard && !pinEditorOpen && !confirmApplyOpen} /> : null}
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
                    Adicionamos neve caindo e o gorro de Papai Noel no Trofy. Se preferir o visual clássico, você pode desativar em Configurações → Interface.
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
        {confirmApplyOpen ? (
          <Box w={1600} h={900} c="#0812249E" style={{ zIndex: 15 }}>
            <FocusScope
              autoFocus
              trap
              onBack={() => {
                playSectionTone(cue.back);
                setConfirmApplyOpen(false);
                focus("settings-update-action");
                return true;
              }}
              onAction={() => true}
            >
              <Box
                x={520}
                y={290}
                w={560}
                h={320}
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
                    <View style={{ width: 26, height: 26, borderRadius: 7, backgroundColor: "#0B2E82", alignItems: "center", justifyContent: "center" }}>
                      <TrofyMark size={16} />
                    </View>
                    <Label size={12} bold color={p.accent} style={{ letterSpacing: 1.4 }}>ATUALIZAÇÃO</Label>
                  </View>
                  <Label size={24} bold color={p.ink} style={{ marginTop: 14 }}>Aplicar e fechar Trofy</Label>
                  <Label size={16} color={p.muted} lines={4} style={{ marginTop: 10, lineHeight: 24 }}>
                    O Trofy será fechado para instalar a atualização. Aguarde alguns segundos pela notificação do console antes de abrir novamente.
                  </Label>
                </View>
                <View style={{ flexDirection: "row", gap: 12 }}>
                  <Button
                    p={p}
                    focusKey="apply-popup-confirm"
                    label="Aplicar agora"
                    onPress={() => {
                      playTone(cue.key);
                      setConfirmApplyOpen(false);
                      appUpdate.applyUpdate();
                    }}
                    nextFocusLeft="apply-popup-confirm"
                    nextFocusRight="apply-popup-cancel"
                    nextFocusUp="apply-popup-confirm"
                    nextFocusDown="apply-popup-confirm"
                    style={{
                      flex: 1,
                      height: 46,
                      paddingTop: 0,
                      paddingBottom: 0,
                      borderRadius: 10,
                      justifyContent: "center",
                      backgroundColor: focusedKey === "apply-popup-confirm" ? p.accent : p.soft,
                      borderColor: focusedKey === "apply-popup-confirm" ? p.accent : p.line,
                    }}
                  >
                    <Label size={15} bold color={focusedKey === "apply-popup-confirm" ? "#FFFFFF" : p.ink}>Aplicar agora</Label>
                  </Button>
                  <Button
                    p={p}
                    focusKey="apply-popup-cancel"
                    label="Cancelar"
                    onPress={() => {
                      playSectionTone(cue.back);
                      setConfirmApplyOpen(false);
                      focus("settings-update-action");
                    }}
                    nextFocusLeft="apply-popup-confirm"
                    nextFocusRight="apply-popup-cancel"
                    nextFocusUp="apply-popup-cancel"
                    nextFocusDown="apply-popup-cancel"
                    style={{
                      width: 170,
                      height: 46,
                      paddingTop: 0,
                      paddingBottom: 0,
                      borderRadius: 10,
                      justifyContent: "center",
                      backgroundColor: focusedKey === "apply-popup-cancel" ? p.accent : p.card,
                      borderColor: focusedKey === "apply-popup-cancel" ? p.accent : p.line,
                    }}
                  >
                    <Label size={15} bold color={focusedKey === "apply-popup-cancel" ? "#FFFFFF" : p.ink}>Cancelar</Label>
                  </Button>
                </View>
              </Box>
            </FocusScope>
          </Box>
        ) : null}
        {opening ? <Opening ready={splashExit} motionEnabled={preferences.motion} showSlogan={hydrated}/> : null}
      </View>
    </FocusScope>
  );
}
