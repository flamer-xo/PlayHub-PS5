import {SelectionRail} from "./selection";
import { useEffect, useLayoutEffect, useRef, useState } from "react";
import { View, FocusScope,useFocus,useNavigationEvents } from "@ps5-react/core";
import {SearchKeyboard} from "./search-keyboard";
import {ControlHint,Footer} from "../../../trofy/footer";
import { Home } from "./home";
import { useHomeArt } from "../../../trofy/home-art";
import {useHomePreviews} from "../../../trofy/home-previews";
import { InterfaceBoundary } from "../../../trofy/interface-boundary";
import { ConsoleHeader, CollectionMetrics, HeaderUnderline } from "./console-header";
import { TrophyDetail } from "./trophy-detail";
import { Diagnostics } from "../../../trofy/diagnostics";
import type { Game, Memory, Trophy } from "../../../trofy/model";
import { playedDate } from "../../../trofy/model";
import {
  boundedStartup,
  readStartup,
  emptySnapshot,
  demoSnapshot,
  STARTUP_BUDGET_MS,
  subscribeStartupRefresh,
} from "../../../trofy/startup";
import type { Snapshot } from "../../../trofy/startup";
import {
  GameBackdrop,
  MemoryImage,
  Box,
  Button,
  Empty,
  Icon,
  Label,
  Panel,
  palettes,
  tierColor,
} from "../../../trofy/ui";
import {
  Games,
  Trophies,
  Gallery,
  GameSummary,
  Activity,
  Stats,
} from "./screens";
import type { Page, ScreenProps } from "./screens";
import {LibraryCarousel} from "./library-carousel";
import {AlbumGallery} from "./album-gallery";
import {cue,ExperienceProvider,useExperience,playSectionTone,playTone} from "../../../trofy/experience";
import {Settings} from "./settings";
import {visibleCollection} from "../../../trofy/visibility";
import {ArtworkActivity,prefetchArtwork} from "../../../trofy/original-art";
import {Opening} from "../../../trofy/brand";
import {captureTitle} from "../../../trofy/i18n";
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
  const pendingHeaderFocus=useRef<string|null>(null);
  const {preferences,update}=useExperience();
  const theme=preferences.theme;
  const momentLimit=preferences.momentLimit;
  const localSnapshot = useRef<Snapshot>(emptySnapshot);
  const [libraryPage, setLibraryPage] = useState(0);
  const [homeMomentPage, setHomeMomentPage] = useState(0);
  const [page, setPage] = useState<Page>("home"),
    [selected, setSelected] = useState<Game | null>(null),
    [trophy, setTrophy] = useState<Trophy | null>(null),
    [image, setImage] = useState<Memory | null>(null),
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
  const snapshot=visibleCollection(rawSnapshot,preferences.hiddenGames);
  const p = palettes[theme];
  useLayoutEffect(()=>{
    if(pendingHeaderFocus.current){focus(pendingHeaderFocus.current);pendingHeaderFocus.current=null;}
  },[page,keyboard,focus]);
  useNavigationEvents(event=>{
    if(!keyboard&&!opening&&event.type==="move"&&focusedKey?.startsWith("nav-"))playTone(preferences.sound);
  });
  const warmKey=snapshot.games.slice(0,8).map(g=>g.id).join(":")+"|"+snapshot.trophies.filter(t=>t.earned&&t.stateKnown!==false).slice(0,4).map(t=>t.id).join(":");
  useEffect(()=>{for(const g of snapshot.games.slice(0,8))prefetchArtwork("cover",g.id);for(const t of snapshot.trophies.filter(t=>t.earned&&t.stateKnown!==false).slice(0,4))prefetchArtwork("trophy",t.id);},[warmKey]);
  useEffect(()=>subscribeStartupRefresh(value=>{localSnapshot.current=value;setSnapshot(value);}),[]);
  const homeArt = useHomeArt(snapshot.games[0]);
  const homePreviews=useHomePreviews(snapshot);
  const visualsReady=useRef(false);
  visualsReady.current=!homeArt.pending&&!homePreviews.pending;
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
        let coversReady=true;
        try{coversReady=!bridge?.peek||loaded.games.slice(0,3).every(g=>{const art=bridge.peek?.("cover",g.id);return !!art&&!art.pending;});}catch{coversReady=true;}
        const ready=visualsReady.current&&coversReady;
        // A small first view, never the entire collection. Broken or stalled
        // assets cannot hold the splash beyond this fixed preparation window.
        if(!ready&&Date.now()-shownAt<3500){reveal=setTimeout(revealWhenReady,75);return;}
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
  function go(next: Page) {
    if(next!==page)playSectionTone(preferences.sound);
    setPage(next);
    setSelected(null);
    setImage(null);
    setTrophy(null);
    setTrophyPage(0);
    setKeyboard(false);
  }
  function open(g: Game) {
    playTone(cue.record);
    setSelected(g);
    setDetailTab("Resumo");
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
      setImage(null);
      return true;
    }
    if (trophy) { setTrophy(null); return true; }
    if (selected) {
      setSelected(null);
      return true;
    }
    if (page !== "home") {
      go(page === "diagnostics" ? "settings" : "home");
      return true;
    }
    return false;
  }
  function tabs(action: string) {
    if (keyboard || image || trophy || opening) return false;
    if(action==="touchpad"){go("settings");return true;}
    if (action !== "l1" && action !== "r1") return false;
    if (selected) {
      const detailTabs = ["Resumo", "Troféus", "Memórias"];
      playTone(preferences.sound);
      setDetailTab(
        detailTabs[
          (detailTabs.indexOf(detailTab) + (action === "r1" ? 1 : 2)) % 3
        ],
      );
      setTrophyPage(0);
    } else {
      const focusedTab=nav.findIndex(n=>focusedKey===`nav-${n.id}`);
      const currentTab=nav.findIndex(n=>n.id===page);
      if(currentTab<0)return true;
      const i=focusedKey==="nav-search"?nav.length:focusedTab>=0?focusedTab:currentTab;
      const total=nav.length+1;
      const next=(i+(action==="r1"?1:total-1))%total;
      if(next===nav.length){if(focus("nav-search"))playTone(preferences.sound);}
      else goToTab(nav[next].id);
    }
    return true;
  }
  const props: ScreenProps = {
    p,
    s: snapshot,
    go,
    open,
    show: setImage,
    inspect: setTrophy,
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
  function settings() {
    return <Settings p={p} games={rawSnapshot.games} diagnostics={()=>go("diagnostics")}/>;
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
            <Button p={p} onPress={() => setSelected(null)}>
              <Icon name="back" color={p.accent} />
              <Label color={p.accent}>Voltar</Label>
            </Button>
            <Label translate={false} size={30} bold color={p.ink} lines={1} style={{flex:1}}>
              {selected.title}
            </Label>
          </View>
          <Box y={56} w={500}>
            <SelectionRail p={p} selected={"detail-"+detailTab} choices={["Resumo","Troféus","Memórias"].map(tab=>({
              id:"detail-"+tab,label:tab,width:138,activate:()=>{setDetailTab(tab);setTrophyPage(0);}
            }))}/>
          </Box>
          <Box y={110} w={1290}>
            {detailTab === "Resumo" ? (
              <GameSummary {...props} game={selected} setTab={setDetailTab} />
            ) : detailTab === "Troféus" ? (
              <Trophies {...trophyProps} game={selected} />
            ) : (
              <Gallery {...props} game={selected} />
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
        <ArtworkActivity active={!image&&!trophy}>
        {selected ? <GameBackdrop key={`backdrop-${selected.id}`} game={selected} p={p} cachedSource={selected.id === snapshot.games[0]?.id && homeArt.wallpaper ? homeArt.source : undefined} /> : null}
        <FocusScope key={`${page}:${selected?.id ?? "overview"}`} autoFocus={!carousel}>
          {page === "diagnostics" ? content() : carousel ? <LibraryCarousel {...props} index={libraryPage} setIndex={setLibraryPage} filter={gameFilter} setFilter={setGameFilter} query={query} search={search} openTrophies={g=>{open(g);setDetailTab("Troféus");}}/> : albumGallery?<AlbumGallery {...props} search={search}/>: page === "home" && !selected ? <Home {...props} /> : <>
            {!selected&&page!=="settings"&&page!=="stats"&&<Box x={155} y={108} w={1290}><CollectionMetrics s={snapshot} p={p} width={1290} /></Box>}
            <Box x={155} y={page==="settings"?110:selected||page==="stats"?128:190} w={1290} h={658}>{content()}</Box>
          </>}
          {page!=="diagnostics"&&!carousel&&!albumGallery ? <ConsoleHeader p={p} s={snapshot} page={page} home={page === "home" && !selected} go={go} search={search} trophyGame={trophyGame} /> : null}
        </FocusScope>
        </ArtworkActivity>
        {page!=="diagnostics"?<HeaderUnderline p={p} page={page} home={page==="home"&&!selected} focusedKey={focusedKey}/>:null}
        {page!=="diagnostics"&&!carousel?<Footer background={p.bg} right={snapshot.mode==="demo"?<Label size={12} color={p.muted}>Demonstração · Dados ilustrativos</Label>:undefined}>
          <ControlHint control="X" label={focusedKey?.startsWith("nav-")?"Selecionar":focusedKey?.startsWith("memory-")?"Abrir prévia":focusedKey?.startsWith("trophy-card-")?"Ver conquista":page==="home"||page==="activity"||page==="stats"?"Abrir registro":"Selecionar"} color={p.muted}/>
          {page!=="home"||selected?<ControlHint control="○" label="Voltar" color={p.muted}/>:null}
          {page!=="settings"?<ControlHint control={page==="gallery"?"L2 / R2":"L1 / R1"} label={page==="gallery"?"Rolar":"Navegar"} color={p.muted}/>:null}
          <ControlHint control="options" label="Sair" color={p.muted}/>
        </Footer>:null}
        {keyboard?<SearchKeyboard p={p} initial={query} submit={text=>{closeSearch();setQuery(text);go("games");}} close={closeSearch}
          shoulder={action=>{closeSearch();goToTab(action==="r1"?"home":"stats");}}/>:null}
        {trophy ? <TrophyDetail trophy={trophy} snapshot={snapshot} p={p} show={setImage} close={() => setTrophy(null)} /> : null}
        {image ? (
          <Box w={1600} h={900} c="#0D1725" style={{ zIndex: 12 }}>
            <FocusScope
              autoFocus
              trap
              onBack={() => {
                setImage(null);
                return true;
              }}
            >
              <Box x={110} y={45} w={1380}>
                <View
                  style={{
                    flexDirection: "row",
                    justifyContent: "space-between",
                    alignItems: "center",
                  }}
                >
                  <Label translate={false} size={24} color="#FFFFFF" bold>
                    {captureTitle(image.title)}
                  </Label>
                  <Button
                    p={p}
                    onPress={() => setImage(null)}
                    label="Fechar imagem"
                  >
                    <Icon name="close" color="#FFFFFF" size={26} />
                  </Button>
                </View>
              </Box>
              <Box x={110} y={112}>
                <MemoryImage memory={image} width={1380} height={665} />
              </Box>
              {image.kind === "video" ? <Box x={110} y={780} w={1380}><Label size={19} color="#B7C9DD">Prévia do clipe · Veja o vídeo no Play Hub Web.</Label></Box> : null}
              <Box x={110} y={825} w={1380}>
                <View
                  style={{
                    flexDirection: "row",
                    justifyContent: "space-between",
                  }}
                >
                  <Label color="#B7C9DD" size={18}>
                    {playedDate(image.date)} · {image.artKey ? "Imagem ilustrativa" : image.kind === "video" ? "Prévia de vídeo local" : "Captura local"}
                  </Label>
                  <Label color="#B7C9DD" size={18}>
                    O Voltar
                  </Label>
                </View>
              </Box>
            </FocusScope>
          </Box>
        ) : null}
        {opening ? <Opening ready={splashExit} motionEnabled={preferences.motion}/> : null}
      </View>
    </FocusScope>
  );
}
