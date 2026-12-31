import { Image, Path, Svg, View, useFocus, useNavigationEvents } from "@ps5-react/core";
import { useState } from "react";
import { getRecentIndexedMemories, useCollectionPage, useMediaIndexVersion } from "./collection-pages";
import { CollectionMetrics } from "./console-header";
import { cue, playNavigationIfQuiet, playSectionTone, useExperience } from "./experience";
import { highlightedTrophy, recentMemories } from "./home-data";
import { AltHome, SpotlightStrip } from "./home-layouts";
import { Artwork, Box, Button, Empty, Icon, Label, MemoryTile, Progress, TrophyArtwork, tierColor, tierLabels } from "./ui";
import { gameHours, percent, playedDate, trophyCount } from "./model";
import { cardRadius } from "./ui-config";
import type { ScreenProps } from "./screens";

export function Home({ p, s, go, open, show, inspect, demo, momentLimit = 3, homeArt, homeMomentPage, setHomeMomentPage }: ScreenProps) {
  const { preferences } = useExperience();
  const { focusedKey } = useFocus();
  useNavigationEvents(event => {
    if (event.type === "move" && !focusedKey?.startsWith("nav-")) playNavigationIfQuiet(preferences.sound);
  });
  const [localPage, setLocalPage] = useState(0);
  const momentPage = homeMomentPage ?? localPage;
  const setMomentPage = setHomeMomentPage ?? setLocalPage;
  useMediaIndexVersion();
  const latest = s.games[0];
  const key = latest?.id ?? "";
  // At most two first pages, never recurse through the collection.
  // Existing bounded page/image LRUs retain results when leaving this screen.
  const first = useCollectionPage("media", key, "", s.mode === "live");
  const second = useCollectionPage("media", s.games[1]?.id ?? "", "", s.mode === "live");
  const visibleIds=new Set(s.games.map(g=>g.id));
  const indexed = getRecentIndexedMemories(visibleIds, momentLimit);
  const recent = recentMemories(momentLimit, s.memories, first.value?.memories ?? [], second.value?.memories ?? [], indexed).filter(m=>visibleIds.has(m.gameId));
  const pageCount = Math.max(1, Math.ceil(recent.length / 3));
  const currentPage = Math.min(momentPage, pageCount - 1);
  const memories = recent.slice(currentPage * 3, currentPage * 3 + 3);
  const latestDetails=useCollectionPage("game",key,"",s.mode==="live"&&!latest?.custom&&latest?.detailLoaded===false);
  const homeSnapshot = {...s,trophies:[...(latestDetails.value?.trophies.filter(t => visibleIds.has(t.gameId))??[]),...s.trophies]};
  const trophy = highlightedTrophy(homeSnapshot);
  const source = homeArt?.source;
  const visibleGames = s.games;
  const dedupedTrophies = homeSnapshot.trophies.filter(t => visibleIds.has(t.gameId) && t.earned && t.stateKnown !== false);
  const nonDupIds = new Set(visibleGames.filter(g => !g.trophyDuplicate).map(g => g.id));
  const tierTotals = {
    platinum: new Set(dedupedTrophies.filter(t => nonDupIds.has(t.gameId) && t.tier === "platinum").map(t => t.id)).size,
    gold: new Set(dedupedTrophies.filter(t => nonDupIds.has(t.gameId) && t.tier === "gold").map(t => t.id)).size,
    silver: new Set(dedupedTrophies.filter(t => nonDupIds.has(t.gameId) && t.tier === "silver").map(t => t.id)).size,
    bronze: new Set(dedupedTrophies.filter(t => nonDupIds.has(t.gameId) && t.tier === "bronze").map(t => t.id)).size,
  };
  const useCountsFallback = tierTotals.platinum + tierTotals.gold + tierTotals.silver + tierTotals.bronze === 0;
  const wrappedTiers = useCountsFallback ? visibleGames.reduce((acc, g) => {
    if (g.trophyDuplicate || !g.trophyCounts) return acc;
    return {
      platinum: acc.platinum + (g.trophyCounts.platinum || 0),
      gold: acc.gold + (g.trophyCounts.gold || 0),
      silver: acc.silver + (g.trophyCounts.silver || 0),
      bronze: acc.bronze + (g.trophyCounts.bronze || 0),
    };
  }, { platinum: 0, gold: 0, silver: 0, bronze: 0 }) : tierTotals;
  const gamesWithTrophies = visibleGames.filter(g => !g.trophyDuplicate && g.total > 0);
  const avgCompletion = gamesWithTrophies.length
    ? Math.round(gamesWithTrophies.reduce((sum, g) => sum + percent(g), 0) / gamesWithTrophies.length)
    : 0;
  const topPlayed = [...visibleGames].sort((a, b) => (b.timeKnown === false ? 0 : b.minutes) - (a.timeKnown === false ? 0 : a.minutes))[0];
  if (!latest) return <Box x={155} y={180}><Empty p={p} title={s.mode==="unavailable"?"Sua história começa aqui":"Nenhum jogo na sua coleção"} subtitle={s.mode==="unavailable"?"Os dados locais não estão disponíveis nesta sessão. Consulte o diagnóstico de leitura.":"Jogos ocultos podem ser restaurados nas configurações."} action="Configurações" onAction={()=>go("settings")} /></Box>;
  if (preferences.uiLayout !== "classic") {
    return (
      <AltHome
        layout={preferences.uiLayout}
        p={p}
        s={homeSnapshot}
        latest={latest}
        homeArt={homeArt}
        memories={memories}
        trophy={trophy}
        wrappedTiers={wrappedTiers}
        avgCompletion={avgCompletion}
        topPlayed={topPlayed}
        go={go}
        open={open}
        show={show}
        inspect={inspect}
      />
    );
  }
  const latestTime = gameHours(latest, preferences.playtimeFormat);
  const rCard = cardRadius(preferences.cardShape, 20);
  const rSm = cardRadius(preferences.cardShape, 14);
  return <>
    <Box w={602} h={654} c={p.side} style={{ overflow: "hidden" }}>
      {source ? <Image source={source} resizeMode={homeArt?.wallpaper ? "cover" : "contain"} style={{width:602,height:654,left:0,top:0,position:"absolute"}}/>
        : <View style={{ width: 480, height: 624, alignItems: "center", justifyContent: "center", gap: 18 }}><Icon name="game" size={78} color={p.sideText} /><Label size={18} color={p.sideText}>{homeArt?.pending ? "Preparando imagem" : "Imagem indisponível"}</Label></View>}
    </Box>
    <Box x={480} w={122} h={624}>
      <Svg width={122} height={624} viewBox="0 0 122 624"><Path d="M122 0 V624 H74 L15 428 Q-4 382 13 325 Z" fill={p.bg} /></Svg>
    </Box>
    <Box w={252} h={104}>
      <Svg width={252} height={104} viewBox="0 0 252 104"><Path d="M0 0 H252 L221 58 Q212 78 185 79 L0 104 Z" fill={p.bg} /></Svg>
    </Box>
    <Box x={610} y={112} w={944} h={72} c={p.card} style={{borderWidth:1,borderColor:p.line,borderRadius:cardRadius(preferences.cardShape,15),justifyContent:"center",paddingLeft:18}}><CollectionMetrics s={homeSnapshot} p={p} width={906} /></Box>
    <Box x={570} y={212} w={610} h={155} style={{ overflow: "hidden" }}>
      <Label size={14} color={p.muted} style={{ letterSpacing: 2 }}>SEU ÚLTIMO JOGO</Label>
      <Label translate={false} size={latest.title.length > 28 ? 39 : 49} bold color={p.ink} lines={2} style={{ marginTop: 13, lineHeight: latest.title.length > 28 ? 50 : 60 }}>{latest.title}</Label>
    </Box>
    <Box x={574} y={377} w={596}>
      {latest.lastPlayed && latest.lastPlayed !== "Indisponível" && latest.lastPlayed !== "Unavailable" ? <Label size={18} color={p.muted}>Última sessão · {playedDate(latest.lastPlayed)}</Label> : null}
      <View style={{ flexDirection: "row", gap: 10, alignItems: "center", marginTop: 20 }}>
        <Icon name="clock" color={p.muted} />
        <Label translate={false} size={latestTime.length > 20 ? 16 : latestTime.length > 13 ? 19 : 22} color={p.ink} lines={1} style={{ maxWidth: 320 }}>{latestTime}</Label>
        <View style={{ width: 1, height: 24, backgroundColor: p.line, marginLeft: 8, marginRight: 8 }} />
        <Icon name="trophy" color={p.muted} /><Label size={22} color={p.ink}>{trophyCount(latest)}</Label>
      </View>
      <View style={{ marginTop: 18 }}><Progress p={p} width={596} value={percent(latest)} /></View>
      <Button p={p} primary focusKey="home-record" onPress={() => open(latest)} label="Ver registro do último jogo" style={{ marginTop: 26, width: 274, height: 57, borderRadius: 13, justifyContent: "center", gap: 14 }}><Icon name="arrow" color={p.onAccent} /><Label size={20} bold color={p.onAccent}>Ver registro</Label></Button>
    </Box>
    <Box x={868} y={494} w={326} h={112} c={p.card} style={{ borderWidth: 1, borderColor: p.line, borderRadius: rSm, padding: 12 }}>
      <Button p={p} onPress={() => { playSectionTone(cue.record); go("stats"); }} label="Wrapped Stats" style={{ width: 302, height: 88, padding: 0, flexDirection: "column", alignItems: "stretch", justifyContent: "space-between", gap: 4, borderWidth: 0 }}>
        <View style={{ flexDirection: "row", alignItems: "center", justifyContent: "space-between" }}>
          <Label translate={false} size={11} bold color={p.accent} style={{ letterSpacing: 1.4 }}>WRAPPED STATS</Label>
          <Label translate={false} size={12} bold color={p.ink}>{gamesWithTrophies.length ? `${avgCompletion}% avg` : "—"}</Label>
        </View>
        <View style={{ flexDirection: "row", justifyContent: "space-between", alignItems: "center" }}>
          {(["platinum", "gold", "silver", "bronze"] as const).map(tier => (
            <View key={tier} style={{ flexDirection: "row", alignItems: "center", gap: 4 }}>
              <Icon name="trophy" size={14} color={tierColor[tier]} />
              <Label translate={false} size={15} bold color={p.ink}>{wrappedTiers[tier]}</Label>
            </View>
          ))}
        </View>
        <Label translate={false} size={12} color={p.muted} lines={1}>
          {topPlayed ? `#1 ${topPlayed.title} · ${gameHours(topPlayed, preferences.playtimeFormat)}` : `${visibleGames.length} games tracked`}
        </Label>
      </Button>
    </Box>
    <Box x={1218} y={208} w={336} h={262} c={p.soft} style={{ borderRadius: rCard }}>
      {trophy ? <Button p={p} onPress={() => inspect(trophy)} label={`Ver conquista: ${trophy.title}`} style={{ width: 336, height: 262, padding: 14, flexDirection: "column", justifyContent: "center", gap: 5, borderRadius: rCard }}>
        <Label size={12} color={p.muted} style={{ letterSpacing: 1.5, marginBottom: 4 }}>CONQUISTA EM DESTAQUE</Label>
        <TrophyArtwork trophy={trophy} p={p} size={102} />
        <Label translate={false} size={19} color={p.ink} bold lines={1} style={{ textAlign: "center", width: 296, marginTop: 4 }}>{trophy.title}</Label>
        <Label size={14} color={tierColor[trophy.tier]}>{tierLabels[trophy.tier]}</Label>
        <Label translate={false} size={13} color={p.muted} lines={1} style={{ width: 286, textAlign: "center" }}>{trophy.description}</Label>
      </Button> : <Button p={p} onPress={() => { playSectionTone(cue.record); go("trophies"); }} label="Ver conquistas" style={{ width: 336, height: 262, flexDirection: "column", justifyContent: "center", gap: 12 }}><Icon name="trophy" size={58} color={p.muted} /><Label size={21} bold color={p.ink}>Suas conquistas</Label><Label size={14} color={p.muted} style={{ width: 270, textAlign: "center" }}>Consulte os troféus disponíveis na sua coleção.</Label><Label size={15} color={p.accent}>Ver conquistas →</Label></Button>}
    </Box>
    <Box x={1218} y={486} w={336} h={120}>
      <SpotlightStrip p={p} s={homeSnapshot} open={open} width={336} limit={3} compact />
    </Box>
    <Box y={624} w={1600} h={238} c={p.card} style={{ borderTopLeftRadius: cardRadius(preferences.cardShape, 30), borderTopRightRadius: cardRadius(preferences.cardShape, 30) }}>
      <Box x={36} y={14} w={814}>
        <View style={{ flexDirection: "row", alignItems: "center", justifyContent: "space-between", height: 45 }}><Label size={15} bold color={p.ink}>MOMENTOS DOS ÚLTIMOS JOGOS</Label><View style={{ flexDirection: "row", alignItems: "center", gap: 4 }}>{pageCount > 1 ? <><Button p={p} onPress={() => setMomentPage((currentPage + pageCount - 1) % pageCount)} label="Momentos anteriores"><Icon name="back" size={18} color={p.accent} /></Button><Label size={13} color={p.muted}>{currentPage + 1}/{pageCount}</Label><Button p={p} onPress={() => setMomentPage((currentPage + 1) % pageCount)} label="Próximos momentos"><Icon name="arrow" size={18} color={p.accent} /></Button></> : null}<Button p={p} onPress={() => { playSectionTone(cue.record); go("gallery"); }} label="Ver galeria"><Label size={15} color={p.accent}>Ver galeria</Label></Button></View></View>
        <View style={{ flexDirection: "row", gap: 10 }}>
          {memories.map((m) => <MemoryTile key={m.id} p={p} memory={m} width={264} height={119} onPress={() => show(m, memories)} />)}
          {!memories.length ? <Button p={p} onPress={() => { playSectionTone(cue.record); go("gallery"); }} label="Explorar capturas locais" style={{ width: 804, height: 160, backgroundColor: p.bg, gap: 20, padding: 22 }}><Icon name="image" size={42} color={p.muted} /><View style={{ gap: 7, flex: 1 }}><Label size={21} color={p.ink}>Fotos e clipes da sua jornada</Label><Label size={16} color={p.muted}>{first.error && second.error ? "As prévias não estão disponíveis nesta sessão." : first.value && (second.value || !s.games[1]) ? "Nenhuma captura acessível nos dois últimos jogos." : "Explore a galeria de cada jogo."}</Label></View><Icon name="arrow" color={p.accent} /></Button> : null}
        </View>
      </Box>
      <Box x={887} y={24} w={1} h={191} c={p.line} />
      <Box x={924} y={14} w={630}>
        <View style={{ flexDirection: "row", alignItems: "center", justifyContent: "space-between", height: 45 }}><Label size={16} bold color={p.ink} style={{ letterSpacing: 1 }}>SEUS JOGOS</Label><Button p={p} onPress={() => { playSectionTone(cue.record); go("games"); }} label="Ver todos os jogos"><Label size={15} color={p.accent}>Ver jogos</Label><Icon name="arrow" size={18} color={p.accent} /></Button></View>
        <View style={{ flexDirection: "row", gap: 10 }}>{s.games.slice(0, 3).map((g) => <Button key={g.id} focusKey={"home-game-"+g.id} p={p} onPress={() => open(g)} label={`Ver registro: ${g.title}`} style={{ width: 202, padding: 4, flexDirection: "column", alignItems: "stretch", gap: 4 }}><Artwork game={g} width={194} height={119} radius={8} /><Label translate={false} size={16} color={p.ink} bold lines={1}>{g.title}</Label><Label translate={false} size={12} color={p.muted} lines={1}>{gameHours(g, preferences.playtimeFormat)}</Label></Button>)}</View>
      </Box>
    </Box>
  </>;
}
