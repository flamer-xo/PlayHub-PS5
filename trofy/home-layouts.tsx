import { Image, View, useFocus } from "@ps5-react/core";
import { useState } from "react";
import { CollectionMetrics } from "./console-header";
import { cue, playSectionTone, useExperience } from "./experience";
import { spotlightGames } from "./home-data";
import { gameHours, percent, trophyCount, type Game, type Memory, type Trophy } from "./model";
import type { Snapshot } from "./startup";
import { Artwork, Box, Button, Icon, Label, MemoryTile, Progress, tierColor, type Colors } from "./ui";
import { cardRadius, type UiLayoutId } from "./ui-config";

export interface AltHomeProps {
  layout: Exclude<UiLayoutId, "classic">;
  p: Colors;
  s: Snapshot;
  latest: Game;
  homeArt?: { source?: string; pending?: boolean; wallpaper?: boolean };
  memories: Memory[];
  trophy?: Trophy;
  wrappedTiers: { platinum: number; gold: number; silver: number; bronze: number };
  avgCompletion: number;
  topPlayed?: Game;
  go: (page: any) => void;
  open: (g: Game) => void;
  show: (m: Memory, list: Memory[]) => void;
  inspect: (t: Trophy) => void;
}

export function SpotlightStrip({
  p,
  s,
  open,
  width,
  limit = 3,
  compact = false,
}: {
  p: Colors;
  s: Snapshot;
  open: (g: Game) => void;
  width: number;
  limit?: number;
  compact?: boolean;
}) {
  const { preferences } = useExperience();
  const r = cardRadius(preferences.cardShape, 12);
  const spot = spotlightGames(s, limit);
  if (!spot.games.length) return null;
  const heading = spot.mode === "platinum" ? "PLATINUM SHOWCASE" : "CLOSEST TO 100%";
  const cardGap = 8;
  const cardW = compact ? Math.floor((width - cardGap * (limit - 1)) / Math.max(1, Math.min(limit, spot.games.length))) : Math.floor((width - cardGap * (limit - 1)) / limit);
  return (
    <View style={{ width, gap: 6 }}>
      <View style={{ flexDirection: "row", alignItems: "center", justifyContent: "space-between" }}>
        <View style={{ flexDirection: "row", alignItems: "center", gap: 6 }}>
          <Icon name="trophy" size={14} color={spot.mode === "platinum" ? tierColor.platinum : p.accent} />
          <Label translate={false} size={11} bold color={spot.mode === "platinum" ? tierColor.platinum : p.accent} style={{ letterSpacing: 1.3 }}>
            {heading}
          </Label>
        </View>
        <Label translate={false} size={11} color={p.muted}>
          {spot.mode === "platinum" ? `${spot.games.length} earned` : "Top progress"}
        </Label>
      </View>
      <View style={{ flexDirection: "row", gap: cardGap }}>
        {spot.games.map(g => (
          <Button
            key={g.id}
            p={p}
            onPress={() => open(g)}
            focusKey={"home-spot-"+g.id}
            label={`${heading}: ${g.title}`}
            style={{
              width: cardW,
              height: compact ? 92 : 68,
              padding: 6,
              borderRadius: r,
              backgroundColor: p.card,
              borderWidth: 1,
              borderColor: p.line,
              flexDirection: compact ? "column" : "row",
              alignItems: "center",
              gap: compact ? 4 : 8,
            }}
          >
            <Artwork game={g} width={compact ? cardW - 14 : 48} height={compact ? 46 : 48} radius={6} fit="cover" />
            <View style={{ flex: 1, minWidth: 0, width: compact ? cardW - 14 : undefined, gap: 2 }}>
              <Label translate={false} size={compact ? 11 : 13} bold color={p.ink} lines={1}>
                {g.title}
              </Label>
              {compact ? (
                <Label translate={false} size={10} bold color={spot.mode === "platinum" ? tierColor.platinum : p.accent} lines={1}>
                  {g.total > 0 ? `${percent(g)}%` : g.platform}
                </Label>
              ) : (
                <View style={{ flexDirection: "row", alignItems: "center", gap: 6 }}>
                  <Progress p={p} value={percent(g)} width={Math.max(40, cardW - 118)} height={5} />
                  <Label translate={false} size={11} bold color={spot.mode === "platinum" ? tierColor.platinum : p.accent}>
                    {g.total > 0 ? `${percent(g)}%` : "—"}
                  </Label>
                </View>
              )}
            </View>
          </Button>
        ))}
      </View>
    </View>
  );
}

function TierRow({ p, tiers, size = 15 }: { p: Colors; tiers: AltHomeProps["wrappedTiers"]; size?: number }) {
  return (
    <View style={{ flexDirection: "row", alignItems: "center", gap: 16 }}>
      {(["platinum", "gold", "silver", "bronze"] as const).map(tier => (
        <View key={tier} style={{ flexDirection: "row", alignItems: "center", gap: 5 }}>
          <Icon name="trophy" size={size} color={tierColor[tier]} />
          <Label translate={false} size={size} bold color={p.ink}>{tiers[tier]}</Label>
        </View>
      ))}
    </View>
  );
}

function HomeHeroArt({
  source,
  wallpaper,
  w,
  h,
  p,
  radius,
}: {
  source?: string;
  wallpaper?: boolean;
  w: number;
  h: number;
  p: Colors;
  radius: number;
}) {
  return (
    <View style={{ width: w, height: h, backgroundColor: p.side, borderRadius: radius, overflow: "hidden", alignItems: "center", justifyContent: "center" }}>
      {source ? (
        <Image source={source} resizeMode={wallpaper ? "cover" : "contain"} style={{ width: w, height: h, position: "absolute", left: 0, top: 0 }} />
      ) : (
        <Icon name="game" size={Math.min(68, Math.round(h * 0.35))} color={p.sideText} />
      )}
    </View>
  );
}

export function AltHome(props: AltHomeProps) {
  const { layout, p, s, latest, homeArt, memories, wrappedTiers, avgCompletion, topPlayed, go, open, show } = props;
  const { preferences } = useExperience();
  const { focusedKey } = useFocus();
  const [splitIdx, setSplitIdx] = useState(0);
  const [railIdx, setRailIdx] = useState(0);
  const [wallIdx, setWallIdx] = useState(0);
  const playFmt = preferences.playtimeFormat;
  const rCard = cardRadius(preferences.cardShape, 16);
  const rTile = cardRadius(preferences.cardShape, 12);
  const rBadge = cardRadius(preferences.cardShape, 8);
  const totalMin = s.games.reduce((n, g) => n + (g.timeKnown === false ? 0 : g.minutes), 0);
  const topGames = s.games.slice(0, 6);
  const activeRailGame = topGames[Math.min(railIdx, Math.max(0, topGames.length - 1))] ?? latest;
  const activeSplitGame = s.games.slice(0, 7)[Math.min(splitIdx, Math.max(0, Math.min(7, s.games.length) - 1))] ?? latest;
  const wallGames = s.games.slice(0, 18);
  const activeWallGame = wallGames[Math.min(wallIdx, Math.max(0, wallGames.length - 1))] ?? latest;

  // Compact top bar shared cleanly under ConsoleHeader
  const headerBar = (
    <Box x={48} y={102} w={1504} h={58} c={p.card} style={{ borderWidth: 1, borderColor: p.line, borderRadius: rTile, justifyContent: "center", paddingLeft: 18, paddingRight: 18 }}>
      <CollectionMetrics s={s} p={p} width={1468} />
    </Box>
  );

  // 2. PS5 Horizon — single-row floating horizontal rail with enlarged focused cover & floating details
  if (layout === "horizon") {
    const row = s.games.slice(0, 5);
    return <>
      {headerBar}
      <Box x={48} y={180} w={1504} h={320} style={{ justifyContent: "center" }}>
        <View style={{ flexDirection: "row", alignItems: "center", gap: 22 }}>
          {row.map((g, i) => {
            const focused = i === railIdx || focusedKey === `horizon-tile-${i}`;
            const sz = focused ? 268 : 210;
            return (
              <Button
                key={g.id}
                p={p}
                focusKey={i === 0 ? "home-record" : `horizon-tile-${i}`}
                onFocus={() => setRailIdx(i)}
                onPress={() => open(g)}
                label={`Abrir ${g.title}`}
                style={{
                  width: sz + 14,
                  height: sz + 14,
                  padding: 5,
                  borderRadius: cardRadius(preferences.cardShape, 18),
                  borderWidth: focused ? 3 : 1,
                  borderColor: focused ? p.accent : p.line,
                  backgroundColor: focused ? p.soft : p.card,
                  justifyContent: "center",
                  alignItems: "center",
                }}
              >
                <Artwork game={g} width={sz} height={sz} radius={cardRadius(preferences.cardShape, 13)} fit="cover" />
              </Button>
            );
          })}
        </View>
      </Box>
      <Box x={48} y={512} w={1504} h={134} c={p.card} style={{ borderWidth: 1, borderColor: p.line, borderRadius: rCard, padding: 20 }}>
        <View style={{ flexDirection: "row", alignItems: "center", justifyContent: "space-between", gap: 24 }}>
          <View style={{ flex: 1, minWidth: 0, gap: 6 }}>
            <View style={{ flexDirection: "row", alignItems: "center", gap: 10 }}>
              <Label translate={false} size={11} bold color={p.accent} style={{ letterSpacing: 1.5 }}>PS5 HORIZON · {activeRailGame.platform}</Label>
              <View style={{ paddingLeft: 10, paddingRight: 10, paddingTop: 2, paddingBottom: 2, backgroundColor: p.soft, borderRadius: rBadge }}>
                <Label translate={false} size={13} bold color={p.ink} lines={1}>{gameHours(activeRailGame, playFmt)}</Label>
              </View>
            </View>
            <Label translate={false} size={34} bold color={p.ink} lines={1}>{activeRailGame.title}</Label>
            <View style={{ flexDirection: "row", alignItems: "center", gap: 14 }}>
              <Progress p={p} value={percent(activeRailGame)} width={520} height={8} />
              <Label translate={false} size={16} bold color={p.accent}>{trophyCount(activeRailGame)} · {percent(activeRailGame)}%</Label>
            </View>
          </View>
          <Button p={p} primary onPress={() => open(activeRailGame)} label="Ver registro" style={{ width: 220, height: 54, justifyContent: "center", borderRadius: rTile }}>
            <Icon name="arrow" color={p.onAccent} />
            <Label size={18} bold color={p.onAccent}>Ver registro</Label>
          </Button>
        </View>
      </Box>
      <Box x={48} y={668} w={920} h={172} c={p.card} style={{ borderWidth: 1, borderColor: p.line, borderRadius: rCard, padding: 16 }}>
        <SpotlightStrip p={p} s={s} open={open} width={888} limit={3} compact />
      </Box>
      <Box x={990} y={668} w={562} h={172} c={p.card} style={{ borderWidth: 1, borderColor: p.line, borderRadius: rCard, padding: 16 }}>
        <View style={{ flexDirection: "row", justifyContent: "space-between", alignItems: "center", marginBottom: 8 }}>
          <Label size={13} bold color={p.ink}>MOMENTOS DOS ÚLTIMOS JOGOS</Label>
          <Button p={p} onPress={() => { playSectionTone(cue.record); go("gallery"); }} label="Ver galeria" style={{ padding: 4 }}>
            <Label size={13} color={p.accent}>Ver galeria</Label>
          </Button>
        </View>
        <View style={{ flexDirection: "row", gap: 8 }}>
          {memories.slice(0, 2).map(m => <MemoryTile key={m.id} p={p} memory={m} width={258} height={96} onPress={() => show(m, memories)} />)}
          {!memories.length ? <Label size={14} color={p.muted}>Explore a galeria de cada jogo.</Label> : null}
        </View>
      </Box>
    </>;
  }

  // 3. Switch Minimal — oversized crisp square tiles in a spacious single horizontal strip
  if (layout === "switch") {
    const strip = s.games.slice(0, 4);
    return <>
      <Box x={48} y={136} w={1504} h={42}>
        <View style={{ flexDirection: "row", alignItems: "center", justifyContent: "space-between" }}>
          <Label translate={false} size={32} bold color={p.ink} lines={1}>{activeRailGame.title}</Label>
          <View style={{ flexDirection: "row", alignItems: "center", gap: 14 }}>
            <View style={{ paddingLeft: 12, paddingRight: 12, paddingTop: 4, paddingBottom: 4, borderRadius: rBadge, backgroundColor: p.card, borderWidth: 1, borderColor: p.line }}>
              <Label translate={false} size={15} color={p.ink} lines={1}>{gameHours(activeRailGame, playFmt)}</Label>
            </View>
            <Label translate={false} size={18} bold color={p.accent}>{percent(activeRailGame)}%</Label>
          </View>
        </View>
      </Box>
      <Box x={48} y={206} w={1504} h={382} style={{ justifyContent: "center" }}>
        <View style={{ flexDirection: "row", gap: 28, alignItems: "center" }}>
          {strip.map((g, i) => {
            const focused = i === railIdx || focusedKey === `switch-tile-${i}`;
            return (
              <Button
                key={g.id}
                p={p}
                focusKey={i === 0 ? "home-record" : `switch-tile-${i}`}
                onFocus={() => setRailIdx(i)}
                onPress={() => open(g)}
                label={`Abrir ${g.title}`}
                style={{
                  width: 354,
                  height: 354,
                  padding: 8,
                  borderRadius: cardRadius(preferences.cardShape, 20),
                  borderWidth: focused ? 5 : 2,
                  borderColor: focused ? p.accent : p.line,
                  backgroundColor: p.card,
                  justifyContent: "center",
                  alignItems: "center",
                }}
              >
                <Artwork game={g} width={332} height={332} radius={cardRadius(preferences.cardShape, 12)} fit="cover" />
              </Button>
            );
          })}
        </View>
      </Box>
      <Box x={48} y={626} w={1504} h={198} c={p.card} style={{ borderWidth: 1, borderColor: p.line, borderRadius: rCard, padding: 20 }}>
        <View style={{ flexDirection: "row", gap: 28, alignItems: "center" }}>
          <View style={{ flex: 1 }}>
            <SpotlightStrip p={p} s={s} open={open} width={960} limit={3} compact />
          </View>
          <View style={{ width: 1, height: 120, backgroundColor: p.line }} />
          <View style={{ width: 420, gap: 10 }}>
            <Label translate={false} size={12} bold color={p.muted} style={{ letterSpacing: 1.4 }}>{s.games.length} GAMES · {avgCompletion}% AVG</Label>
            <Label translate={false} size={20} bold color={p.ink} lines={2}>{gameHours({ ...latest, minutes: totalMin, timeKnown: true }, playFmt)}</Label>
            <TierRow p={p} tiers={wrappedTiers} size={15} />
          </View>
        </View>
      </Box>
    </>;
  }

  // 4. Steam Deck Big Picture — "Current Rotation" hero ribbon + dense 5-column cards with fused bottom bars
  if (layout === "steamdeck") {
    const rotation = s.games.slice(0, 5);
    return <>
      {headerBar}
      <Box x={48} y={178} w={1504} h={228} c={p.card} style={{ borderWidth: 1, borderColor: p.line, borderRadius: rCard, overflow: "hidden", padding: 18 }}>
        <View style={{ flexDirection: "row", gap: 22, alignItems: "center" }}>
          <HomeHeroArt source={homeArt?.source} wallpaper={homeArt?.wallpaper} w={340} h={192} p={p} radius={rTile} />
          <View style={{ flex: 1, minWidth: 0, gap: 8 }}>
            <Label translate={false} size={12} bold color={p.accent} style={{ letterSpacing: 1.6 }}>CURRENT ROTATION · {latest.platform}</Label>
            <Label translate={false} size={36} bold color={p.ink} lines={1}>{latest.title}</Label>
            <View style={{ flexDirection: "row", alignItems: "center", gap: 18 }}>
              <Label translate={false} size={18} color={p.muted} lines={1}>{gameHours(latest, playFmt)}</Label>
              <Label translate={false} size={18} bold color={p.ink}>{trophyCount(latest)}</Label>
              <Label translate={false} size={18} bold color={p.accent}>{percent(latest)}%</Label>
            </View>
            <Progress p={p} value={percent(latest)} width={620} height={8} />
          </View>
          <Button p={p} primary focusKey="home-record" onPress={() => open(latest)} label="Ver registro" style={{ width: 220, height: 56, justifyContent: "center", borderRadius: rTile }}>
            <Icon name="arrow" color={p.onAccent} />
            <Label size={18} bold color={p.onAccent}>Ver registro</Label>
          </Button>
        </View>
      </Box>
      <Box x={48} y={422} w={1504} h={28}>
        <Label translate={false} size={12} bold color={p.muted} style={{ letterSpacing: 1.4 }}>RECENTLY PLAYED</Label>
      </Box>
      <Box x={48} y={452} w={1504} h={262}>
        <View style={{ flexDirection: "row", gap: 18 }}>
          {rotation.map(g => (
            <Button
              key={g.id}
              p={p}
              onPress={() => open(g)}
              label={`Abrir ${g.title}`}
              style={{
                width: 286,
                height: 256,
                padding: 0,
                borderRadius: rTile,
                borderWidth: 1,
                borderColor: p.line,
                backgroundColor: p.card,
                flexDirection: "column",
                alignItems: "stretch",
                gap: 0,
                overflow: "hidden",
              }}
            >
              <Artwork game={g} width={282} height={192} radius={0} fit="cover" />
              <Progress p={p} value={percent(g)} width={282} height={6} />
              <View style={{ padding: 8, gap: 2 }}>
                <Label translate={false} size={14} bold color={p.ink} lines={1}>{g.title}</Label>
                <Label translate={false} size={12} color={p.muted} lines={1}>{gameHours(g, playFmt)}</Label>
              </View>
            </Button>
          ))}
        </View>
      </Box>
      <Box x={48} y={726} w={1504} h={118}>
        <SpotlightStrip p={p} s={s} open={open} width={1504} limit={4} />
      </Box>
    </>;
  }

  // 5. XMB Split-View — left vertical list + live right-side Showcase Panel updating on focus
  if (layout === "xmb_split") {
    const listRows = s.games.slice(0, 7);
    const showHeroForFocus = activeSplitGame.id === latest.id && homeArt?.source;
    return <>
      {headerBar}
      <Box x={48} y={178} w={612} h={660} c={p.card} style={{ borderWidth: 1, borderColor: p.line, borderRadius: rCard, padding: 12 }}>
        <View style={{ gap: 8 }}>
          {listRows.map((g, i) => {
            const active = i === splitIdx;
            return (
              <Button
                key={g.id}
                p={p}
                focusKey={i === 0 ? "home-record" : `xmb-home-${i}`}
                onFocus={() => setSplitIdx(i)}
                onPress={() => open(g)}
                label={`Abrir ${g.title}`}
                style={{
                  width: 586,
                  height: 82,
                  padding: 8,
                  borderRadius: rTile,
                  backgroundColor: active ? p.soft : p.bg,
                  borderWidth: active ? 2 : 1,
                  borderColor: active ? p.accent : p.line,
                  gap: 12,
                }}
              >
                <Artwork game={g} width={62} height={62} radius={6} fit="cover" />
                <View style={{ flex: 1, minWidth: 0, gap: 3 }}>
                  <Label translate={false} size={17} bold color={p.ink} lines={1}>{g.title}</Label>
                  <Label translate={false} size={13} color={p.muted} lines={1}>{gameHours(g, playFmt)}</Label>
                </View>
                <Label translate={false} size={18} bold color={p.accent}>{g.total > 0 ? `${percent(g)}%` : "—"}</Label>
              </Button>
            );
          })}
        </View>
      </Box>
      <Box x={682} y={178} w={870} h={660} c={p.card} style={{ borderWidth: 1, borderColor: p.line, borderRadius: rCard, padding: 22 }}>
        <View style={{ gap: 14 }}>
          {showHeroForFocus ? (
            <HomeHeroArt source={homeArt?.source} wallpaper={homeArt?.wallpaper} w={824} h={280} p={p} radius={rTile} />
          ) : (
            <Artwork game={activeSplitGame} width={824} height={280} radius={rTile} fit="cover" />
          )}
          <View style={{ flexDirection: "row", alignItems: "center", justifyContent: "space-between", gap: 12 }}>
            <View style={{ flex: 1, minWidth: 0 }}>
              <Label translate={false} size={12} bold color={p.accent} style={{ letterSpacing: 1.4 }}>{activeSplitGame.platform} · SHOWCASE</Label>
              <Label translate={false} size={32} bold color={p.ink} lines={1}>{activeSplitGame.title}</Label>
            </View>
            <Button p={p} primary onPress={() => open(activeSplitGame)} label="Ver registro" style={{ width: 196, height: 50, justifyContent: "center", borderRadius: rTile }}>
              <Label size={16} bold color={p.onAccent}>Ver registro</Label>
            </Button>
          </View>
          <View style={{ flexDirection: "row", alignItems: "center", justifyContent: "space-between" }}>
            <Label translate={false} size={18} color={p.muted} lines={1}>{gameHours(activeSplitGame, playFmt)}</Label>
            <Label translate={false} size={18} bold color={p.ink}>{trophyCount(activeSplitGame)} · {percent(activeSplitGame)}%</Label>
          </View>
          <Progress p={p} value={percent(activeSplitGame)} width={824} height={9} />
          <TierRow p={p} tiers={activeSplitGame.trophyCounts ?? wrappedTiers} size={16} />
          <SpotlightStrip p={p} s={s} open={open} width={824} limit={3} />
        </View>
      </Box>
    </>;
  }

  // 6. Bento Esports HUD — modular bordered Bento-box tiles
  if (layout === "bento") {
    return <>
      <Box x={48} y={108} w={740} h={374} c={p.card} style={{ borderWidth: 1, borderColor: p.line, borderRadius: rCard, overflow: "hidden", padding: 18 }}>
        <View style={{ flexDirection: "row", gap: 18, height: 338 }}>
          <HomeHeroArt source={homeArt?.source} wallpaper={homeArt?.wallpaper} w={278} h={338} p={p} radius={rTile} />
          <View style={{ flex: 1, minWidth: 0, justifyContent: "space-between" }}>
            <View style={{ gap: 8 }}>
              <Label translate={false} size={11} bold color={p.accent} style={{ letterSpacing: 1.5 }}>BENTO HUD · {latest.platform}</Label>
              <Label translate={false} size={32} bold color={p.ink} lines={2}>{latest.title}</Label>
              <Label translate={false} size={16} color={p.muted} lines={1}>{gameHours(latest, playFmt)}</Label>
              <Progress p={p} value={percent(latest)} width={390} height={8} />
              <Label translate={false} size={15} bold color={p.ink}>{trophyCount(latest)} · {percent(latest)}%</Label>
            </View>
            <Button p={p} primary focusKey="home-record" onPress={() => open(latest)} label="Ver registro" style={{ width: 220, height: 52, justifyContent: "center", borderRadius: rTile }}>
              <Icon name="arrow" color={p.onAccent} />
              <Label size={18} bold color={p.onAccent}>Ver registro</Label>
            </Button>
          </View>
        </View>
      </Box>
      <Box x={806} y={108} w={364} h={178} c={p.card} style={{ borderWidth: 1, borderColor: p.line, borderRadius: rCard, padding: 18, justifyContent: "space-between" }}>
        <Label translate={false} size={12} bold color={p.accent} style={{ letterSpacing: 1.4 }}>TOTAL PLAYTIME</Label>
        <Label translate={false} size={24} bold color={p.ink} lines={2}>{gameHours({ ...latest, minutes: totalMin, timeKnown: true }, playFmt)}</Label>
        <Label translate={false} size={14} color={p.muted}>{s.games.length} games tracked</Label>
      </Box>
      <Box x={1188} y={108} w={364} h={178} c={p.card} style={{ borderWidth: 1, borderColor: p.line, borderRadius: rCard, padding: 18, justifyContent: "space-between" }}>
        <Label translate={false} size={12} bold color={tierColor.platinum} style={{ letterSpacing: 1.4 }}>PLATINUM CASE</Label>
        <Label translate={false} size={42} bold color={p.ink}>{wrappedTiers.platinum}</Label>
        <TierRow p={p} tiers={wrappedTiers} size={14} />
      </Box>
      <Box x={806} y={304} w={364} h={178} c={p.card} style={{ borderWidth: 1, borderColor: p.line, borderRadius: rCard, padding: 18, justifyContent: "space-between" }}>
        <Label translate={false} size={12} bold color={p.accent} style={{ letterSpacing: 1.4 }}>TOP PLAYED</Label>
        {topPlayed ? (
          <View style={{ flexDirection: "row", alignItems: "center", gap: 12 }}>
            <Artwork game={topPlayed} width={68} height={68} radius={rBadge} fit="cover" />
            <View style={{ flex: 1, minWidth: 0, gap: 4 }}>
              <Label translate={false} size={16} bold color={p.ink} lines={2}>{topPlayed.title}</Label>
              <Label translate={false} size={13} color={p.muted} lines={1}>{gameHours(topPlayed, playFmt)}</Label>
            </View>
          </View>
        ) : <Label size={14} color={p.muted}>—</Label>}
        <Label translate={false} size={13} bold color={p.accent}>{avgCompletion}% avg completion</Label>
      </Box>
      <Box x={1188} y={304} w={364} h={178} c={p.card} style={{ borderWidth: 1, borderColor: p.line, borderRadius: rCard, padding: 18, justifyContent: "space-between" }}>
        <Label translate={false} size={12} bold color={p.accent} style={{ letterSpacing: 1.4 }}>RECENT MOMENTS</Label>
        <View style={{ flexDirection: "row", gap: 8 }}>
          {memories.slice(0, 2).map(m => <MemoryTile key={m.id} p={p} memory={m} width={156} height={92} onPress={() => show(m, memories)} />)}
          {!memories.length ? <Button p={p} onPress={() => go("gallery")} label="Ver galeria" style={{ padding: 8 }}><Label size={14} color={p.accent}>Ver galeria →</Label></Button> : null}
        </View>
      </Box>
      <Box x={48} y={502} w={1504} h={208} c={p.card} style={{ borderWidth: 1, borderColor: p.line, borderRadius: rCard, padding: 16 }}>
        <View style={{ flexDirection: "row", gap: 16 }}>
          {s.games.slice(0, 5).map(g => (
            <Button key={g.id} p={p} onPress={() => open(g)} label={`Abrir ${g.title}`} style={{ width: 280, height: 174, padding: 8, borderRadius: rTile, borderWidth: 1, borderColor: p.line, backgroundColor: p.bg, flexDirection: "column", alignItems: "stretch", gap: 4 }}>
              <Artwork game={g} width={262} height={106} radius={rBadge} fit="cover" />
              <Label translate={false} size={14} bold color={p.ink} lines={1}>{g.title}</Label>
              <Label translate={false} size={12} color={p.muted} lines={1}>{gameHours(g, playFmt)}</Label>
            </Button>
          ))}
        </View>
      </Box>
      <Box x={48} y={726} w={1504} h={118}>
        <SpotlightStrip p={p} s={s} open={open} width={1504} limit={4} />
      </Box>
    </>;
  }

  // 7. Cinema Showcase — framed 4K living-room hero banner + wide 3-column showcase cards
  if (layout === "cinema") {
    return <>
      <Box x={48} y={108} w={1504} h={316} c={p.card} style={{ borderWidth: 2, borderColor: p.line, borderRadius: cardRadius(preferences.cardShape, 20), overflow: "hidden" }}>
        <HomeHeroArt source={homeArt?.source} wallpaper={homeArt?.wallpaper} w={1504} h={316} p={p} radius={0} />
        <Box x={28} y={150} w={920} h={142} c={p.backdropScrim} style={{ borderRadius: rCard, padding: 20, justifyContent: "center", gap: 6 }}>
          <Label translate={false} size={12} bold color={p.accent} style={{ letterSpacing: 1.6 }}>CINEMA SHOWCASE · {latest.platform}</Label>
          <Label translate={false} size={36} bold color={p.ink} lines={1}>{latest.title}</Label>
          <Label translate={false} size={17} color={p.muted} lines={1}>{gameHours(latest, playFmt)} · {trophyCount(latest)} · {percent(latest)}%</Label>
        </Box>
        <Box x={1230} y={214} w={244} h={62}>
          <Button p={p} primary focusKey="home-record" onPress={() => open(latest)} label="Ver registro" style={{ width: 244, height: 60, justifyContent: "center", borderRadius: rTile }}>
            <Icon name="arrow" color={p.onAccent} />
            <Label size={19} bold color={p.onAccent}>Ver registro</Label>
          </Button>
        </Box>
      </Box>
      <Box x={48} y={442} w={1504} h={268}>
        <View style={{ flexDirection: "row", gap: 22 }}>
          {s.games.slice(0, 3).map(g => (
            <Button key={g.id} p={p} onPress={() => open(g)} label={`Abrir ${g.title}`} style={{ width: 486, height: 262, padding: 0, borderRadius: rCard, borderWidth: 1, borderColor: p.line, backgroundColor: p.card, flexDirection: "column", alignItems: "stretch", gap: 0, overflow: "hidden" }}>
              <Artwork game={g} width={482} height={186} radius={0} fit="cover" />
              <View style={{ padding: 12, gap: 4 }}>
                <Label translate={false} size={19} bold color={p.ink} lines={1}>{g.title}</Label>
                <View style={{ flexDirection: "row", justifyContent: "space-between", alignItems: "center" }}>
                  <Label translate={false} size={14} color={p.muted} lines={1}>{gameHours(g, playFmt)}</Label>
                  <Label translate={false} size={15} bold color={p.accent}>{percent(g)}%</Label>
                </View>
              </View>
            </Button>
          ))}
        </View>
      </Box>
      <Box x={48} y={726} w={1504} h={118}>
        <SpotlightStrip p={p} s={s} open={open} width={1504} limit={4} />
      </Box>
    </>;
  }

  // 8. Trophy Hunter Pro — Platinum/Gold spotlight + bold Closest to 100%
  if (layout === "trophy_hunter") {
    const closestList = [...s.games]
      .filter(g => !g.trophyDuplicate && g.total > 0)
      .sort((a, b) => (b.earned === b.total ? 1 : 0) - (a.earned === a.total ? 1 : 0) || percent(b) - percent(a))
      .slice(0, 4);
    const displayList = closestList.length ? closestList : s.games.slice(0, 4);
    return <>
      {headerBar}
      <Box x={48} y={178} w={920} h={250} c={p.card} style={{ borderWidth: 2, borderColor: tierColor.platinum, borderRadius: rCard, padding: 20 }}>
        <View style={{ flexDirection: "row", gap: 20, height: 210 }}>
          <HomeHeroArt source={homeArt?.source} wallpaper={homeArt?.wallpaper} w={210} h={210} p={p} radius={rTile} />
          <View style={{ flex: 1, minWidth: 0, justifyContent: "space-between" }}>
            <View style={{ gap: 6 }}>
              <Label translate={false} size={12} bold color={tierColor.platinum} style={{ letterSpacing: 1.5 }}>TROPHY HUNTER PRO · {avgCompletion}% AVG</Label>
              <Label translate={false} size={30} bold color={p.ink} lines={2}>{latest.title}</Label>
              <Label translate={false} size={16} color={p.muted} lines={1}>{gameHours(latest, playFmt)} · {trophyCount(latest)}</Label>
            </View>
            <Button p={p} primary focusKey="home-record" onPress={() => open(latest)} label="Ver registro" style={{ width: 218, height: 50, justifyContent: "center", borderRadius: rTile }}>
              <Icon name="trophy" color={p.onAccent} />
              <Label size={17} bold color={p.onAccent}>Ver registro</Label>
            </Button>
          </View>
        </View>
      </Box>
      <Box x={990} y={178} w={562} h={250} c={p.card} style={{ borderWidth: 1, borderColor: p.line, borderRadius: rCard, padding: 20, justifyContent: "space-between" }}>
        <Label translate={false} size={12} bold color={tierColor.gold} style={{ letterSpacing: 1.5 }}>TROPHY CABINET</Label>
        <View style={{ flexDirection: "row", justifyContent: "space-between" }}>
          {(["platinum", "gold", "silver", "bronze"] as const).map(tier => (
            <View key={tier} style={{ alignItems: "center", gap: 6, width: 120, paddingTop: 14, paddingBottom: 14, backgroundColor: p.bg, borderRadius: rTile, borderWidth: 1, borderColor: p.line }}>
              <Icon name="trophy" size={28} color={tierColor[tier]} />
              <Label translate={false} size={28} bold color={p.ink}>{wrappedTiers[tier]}</Label>
              <Label translate={false} size={11} color={p.muted}>{tier.toUpperCase()}</Label>
            </View>
          ))}
        </View>
      </Box>
      <Box x={48} y={448} w={1504} h={252}>
        <View style={{ flexDirection: "row", gap: 18 }}>
          {displayList.map(g => (
            <Button key={g.id} p={p} onPress={() => open(g)} label={`Abrir ${g.title}`} style={{ width: 362, height: 244, padding: 14, borderRadius: rCard, borderWidth: 1, borderColor: g.platinum ? tierColor.platinum : p.line, backgroundColor: p.card, flexDirection: "column", alignItems: "stretch", gap: 8 }}>
              <View style={{ flexDirection: "row", gap: 12, alignItems: "center" }}>
                <Artwork game={g} width={96} height={96} radius={rBadge} fit="cover" />
                <View style={{ flex: 1, minWidth: 0, gap: 4 }}>
                  <Label translate={false} size={17} bold color={p.ink} lines={2}>{g.title}</Label>
                  <Label translate={false} size={30} bold color={g.platinum ? tierColor.platinum : p.accent}>{g.total > 0 ? `${percent(g)}%` : "—"}</Label>
                </View>
              </View>
              <Progress p={p} value={percent(g)} width={332} height={10} />
              <View style={{ flexDirection: "row", justifyContent: "space-between", alignItems: "center" }}>
                <Label translate={false} size={14} color={p.muted} lines={1}>{trophyCount(g)}</Label>
                <Label translate={false} size={13} color={p.muted} lines={1}>{gameHours(g, playFmt)}</Label>
              </View>
            </Button>
          ))}
        </View>
      </Box>
      <Box x={48} y={722} w={1504} h={118}>
        <SpotlightStrip p={p} s={s} open={open} width={1504} limit={4} />
      </Box>
    </>;
  }

  // 9. Collector's Wall — edge-to-edge 6-column cover mosaic with focus-reveal HUD bar
  if (layout === "collectors_wall") {
    return <>
      <Box x={48} y={102} w={1504} h={624}>
        <View style={{ position: "relative", width: 1504, height: 624 }}>
          {wallGames.map((g, i) => {
            const col = i % 6, row = Math.floor(i / 6);
            const focused = i === wallIdx;
            return (
              <Box key={g.id} x={col * 252} y={row * 206} w={244} h={198}>
                <Button
                  p={p}
                  focusKey={i === 0 ? "home-record" : `wall-home-${i}`}
                  onFocus={() => setWallIdx(i)}
                  onPress={() => open(g)}
                  label={`Abrir ${g.title}`}
                  style={{
                    width: 244,
                    height: 198,
                    padding: 3,
                    borderRadius: rTile,
                    borderWidth: focused ? 3 : 1,
                    borderColor: focused ? p.accent : p.line,
                    backgroundColor: p.card,
                    overflow: "hidden",
                  }}
                >
                  <Artwork game={g} width={236} height={190} radius={cardRadius(preferences.cardShape, 9)} fit="cover" />
                </Button>
              </Box>
            );
          })}
        </View>
      </Box>
      <Box x={48} y={736} w={1504} h={108} c={p.card} style={{ borderWidth: 1, borderColor: p.line, borderRadius: rCard, padding: 16 }}>
        <View style={{ flexDirection: "row", alignItems: "center", justifyContent: "space-between", gap: 20 }}>
          <View style={{ flexDirection: "row", alignItems: "center", gap: 14, flex: 1, minWidth: 0 }}>
            <Artwork game={activeWallGame} width={72} height={72} radius={rBadge} fit="cover" />
            <View style={{ flex: 1, minWidth: 0, gap: 4 }}>
              <Label translate={false} size={24} bold color={p.ink} lines={1}>{activeWallGame.title}</Label>
              <Label translate={false} size={15} color={p.muted} lines={1}>{activeWallGame.platform} · {gameHours(activeWallGame, playFmt)} · {trophyCount(activeWallGame)} · {percent(activeWallGame)}%</Label>
            </View>
          </View>
          <View style={{ flexDirection: "row", alignItems: "center", gap: 14 }}>
            <TierRow p={p} tiers={wrappedTiers} size={15} />
            <Button p={p} primary onPress={() => go("games")} label="Ver jogos" style={{ width: 170, height: 48, justifyContent: "center", borderRadius: rTile }}>
              <Label size={16} bold color={p.onAccent}>Ver jogos</Label>
            </Button>
          </View>
        </View>
      </Box>
    </>;
  }

  // 10. Compact List Pro — high-speed horizontal rows for 100+ games
  return <>
    {headerBar}
    <Box x={48} y={176} w={1504} h={532} c={p.card} style={{ borderWidth: 1, borderColor: p.line, borderRadius: rCard, padding: 14 }}>
      <View style={{ gap: 8 }}>
        {s.games.slice(0, 6).map((g, i) => (
          <Button
            key={g.id}
            p={p}
            focusKey={i === 0 ? "home-record" : `compact-home-${i}`}
            onPress={() => open(g)}
            label={`Abrir ${g.title}`}
            style={{ width: 1474, height: 76, padding: 10, borderRadius: rTile, backgroundColor: p.bg, borderWidth: 1, borderColor: p.line, gap: 14 }}
          >
            <Artwork game={g} width={54} height={54} radius={6} fit="cover" />
            <View style={{ width: 460 }}>
              <Label translate={false} size={18} bold color={p.ink} lines={1}>{g.title}</Label>
            </View>
            <View style={{ paddingLeft: 10, paddingRight: 10, paddingTop: 3, paddingBottom: 3, backgroundColor: p.soft, borderRadius: rBadge }}>
              <Label translate={false} size={12} bold color={p.accent}>{g.platform}</Label>
            </View>
            <View style={{ width: 280 }}>
              <Label translate={false} size={15} color={p.muted} lines={1}>{gameHours(g, playFmt)}</Label>
            </View>
            <View style={{ width: 120 }}>
              <Label translate={false} size={15} color={p.ink} lines={1}>{trophyCount(g)}</Label>
            </View>
            <Progress p={p} value={percent(g)} width={260} height={8} />
            <Label translate={false} size={17} bold color={p.accent} style={{ width: 64, textAlign: "right" }}>{g.total > 0 ? `${percent(g)}%` : "—"}</Label>
          </Button>
        ))}
      </View>
    </Box>
    <Box x={48} y={724} w={1504} h={118}>
      <SpotlightStrip p={p} s={s} open={open} width={1504} limit={4} />
    </Box>
  </>;
}
