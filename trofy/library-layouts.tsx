import { useMemo } from "react";
import { Svg, Circle, Path, View } from "@ps5-react/core";
import { Artwork, Box, Icon, Label, Progress, tierColor } from "./ui";
import type { Colors } from "./ui";
import { gameHours, percent, trophyCount } from "./model";
import type { Game, Trophy } from "./model";
import { cardRadius, type CardShape, type LibraryLayoutId, type PlaytimeFormat } from "./ui-config";
import { ringPath } from "./visual-geometry";

function sortKeyDate(value: string): string {
  const match = /^\d{4}-\d{2}-\d{2}T\d{2}:\d{2}:\d{2}/.exec(value);
  return match ? value.slice(0, 19) : /^\d{4}-\d{2}-\d{2}/.test(value) ? value.slice(0, 10) : "";
}

function platformSpineColor(platform: string, p: Colors): { bg: string; ink: string; label: string } {
  if (platform === "PS5") return { bg: !p.isLight ? "#E9EEF5" : "#F3F6FA", ink: "#0B1628", label: "PS5" };
  if (platform === "PS4") return { bg: "#0055C4", ink: "#FFFFFF", label: "PS4" };
  return { bg: !p.isLight ? "#2E3B4E" : "#38465A", ink: "#FFFFFF", label: "CUSTOM" };
}

function HoldOverlay({ holdProgress, size }: { holdProgress: number | null; size: number }) {
  if (holdProgress === null) return null;
  const cx = Math.floor(size / 2) - 38;
  return (
    <Box x={cx} y={cx} w={76} h={76} c="#071426E8" style={{ borderRadius: 38, alignItems: "center", justifyContent: "center", pointerEvents: "none" }}>
      <Svg width={60} height={60} viewBox="0 0 60 60">
        <Circle cx={30} cy={30} r={27} fill="none" stroke="#FFFFFF44" strokeWidth={3} />
        {holdProgress > 0 ? <Path d={ringPath(60, holdProgress / 100)} fill="none" stroke="#FFFFFF" strokeWidth={3} /> : null}
      </Svg>
      <Box x={24} y={25}><Icon name="square" size={28} color="#FFFFFF" /></Box>
    </Box>
  );
}

function PlatBadge({ x, y, size = 28 }: { x: number; y: number; size?: number }) {
  return (
    <Box x={x} y={y} w={size} h={size} c="#071426D8" style={{ borderRadius: Math.round(size / 2), alignItems: "center", justifyContent: "center" }}>
      <Icon name="trophy" size={Math.round(size * 0.54)} color="#9CC7FF" />
    </Box>
  );
}

export interface LibraryShowcaseProps {
  layoutId: Exclude<LibraryLayoutId, "classic_grid">;
  p: Colors;
  list: Game[];
  visible: Game[];
  start: number;
  pos: number;
  selected?: Game;
  platinum: Set<string>;
  trophies: Trophy[];
  shape: CardShape;
  playFmt: PlaytimeFormat;
  libFilter: string;
  focusedKey?: string | null;
  holdProgress: number | null;
  stageW: number;
  stageH: number;
  select: (index: number) => void;
  open: (game: Game) => void;
}

export function LibraryShowcaseLayout(props: LibraryShowcaseProps) {
  const {
    layoutId, p, list, visible, start, pos, selected, platinum, trophies,
    shape, playFmt, libFilter, focusedKey, holdProgress, stageW, stageH, select, open,
  } = props;
  const earned = useMemo(() => {
    const counts = new Map<string, number>();
    for (const t of trophies) {
      if (!t.earned || t.stateKnown === false) continue;
      const key = t.gameId + ":" + t.tier;
      counts.set(key, (counts.get(key) ?? 0) + 1);
    }
    return counts;
  }, [trophies]);
  if (!visible.length || !selected) return null;
  const rTile = cardRadius(shape, 14);
  const rCover = cardRadius(shape, 10);
  const rBadge = cardRadius(shape, 7);
  const focusRing = (active: boolean) => (active ? p.accent : p.line);
  const isCoverFocused = !!focusedKey?.startsWith("library-cover-");

  const tierCount = (g: Game, tier: "platinum" | "gold" | "silver" | "bronze") =>
    g.trophyCounts?.[tier] ?? earned.get(g.id + ":" + tier) ?? 0;

  // 2. PS5 Horizon Ribbon: horizontal top ribbon + expansive lower Hero Spotlight Deck
  if (layoutId === "ps5_horizon") {
    const slotW = 228;
    const gap = 20;
    const rowW = visible.length * slotW + Math.max(0, visible.length - 1) * gap;
    const baseX = Math.max(16, Math.floor((stageW - rowW) / 2));
    return (
      <>
        {visible.map((entry, i) => {
          const g = selected && entry.id === selected.id ? selected : entry;
          const n = start + i;
          const isSel = n === pos;
          const isFoc = isSel && isCoverFocused;
          const sz = isSel ? 222 : 192;
          const x = baseX + i * (slotW + gap) + Math.floor((slotW - sz) / 2);
          const y = isSel ? 18 : 34;
          return (
            <View
              key={g.id}
              focusable
              focusKey={`library-cover-${n}`}
              nextFocusUp={`library-${libFilter}`}
              nextFocusDown={`library-cover-${n}`}
              nextFocusLeft={n > 0 ? `library-cover-${n - 1}` : `library-cover-${n}`}
              nextFocusRight={n + 1 < list.length ? `library-cover-${n + 1}` : `library-cover-${n}`}
              onFocus={() => { if (n !== pos) select(n); }}
              onPress={() => { select(n); open(g); }}
              accessibilityLabel={`Abrir registro de ${g.title}`}
              style={{
                position: "absolute", left: x, top: y, width: sz + 12, height: sz + 12, padding: 2,
                borderRadius: cardRadius(shape, 20), borderWidth: isFoc ? 4 : isSel ? 2 : 1,
                borderColor: isSel ? p.accent : p.line, backgroundColor: isSel ? p.soft : p.card,
                alignItems: "center", justifyContent: "center", overflow: "hidden",
              }}
            >
              <Artwork game={g} width={sz} height={sz} fit="cover" radius={cardRadius(shape, 16)} />
              {platinum.has(g.id) ? <PlatBadge x={sz - 28} y={10} size={26} /> : null}
              {isSel ? <HoldOverlay holdProgress={holdProgress} size={sz + 12} /> : null}
            </View>
          );
        })}
        {selected ? (
          <Box x={24} y={288} w={stageW - 48} h={344} c={p.card} style={{ borderRadius: cardRadius(shape, 20), borderWidth: 1, borderColor: p.line, padding: 28 }}>
            <View style={{ flexDirection: "row", gap: 30, alignItems: "center", height: 288 }}>
              <Artwork game={selected} width={276} height={276} fit="cover" radius={cardRadius(shape, 16)} />
              <View style={{ flex: 1, minWidth: 0, gap: 12 }}>
                <View style={{ flexDirection: "row", gap: 10, alignItems: "center" }}>
                  <View style={{ paddingLeft: 12, paddingRight: 12, paddingTop: 4, paddingBottom: 4, backgroundColor: p.soft, borderRadius: rBadge, borderWidth: 1, borderColor: p.line }}>
                    <Label translate={false} size={13} bold color={p.accent}>{selected.platform}</Label>
                  </View>
                  {platinum.has(selected.id) ? (
                    <View style={{ paddingLeft: 12, paddingRight: 12, paddingTop: 4, paddingBottom: 4, backgroundColor: "#071426E0", borderRadius: rBadge }}>
                      <Label translate={false} size={12} bold color={tierColor.platinum}>PLATINUM</Label>
                    </View>
                  ) : null}
                  <Label translate={false} size={15} color={p.muted} lines={1}>{gameHours(selected, playFmt)}</Label>
                </View>
                <Label translate={false} size={36} bold color={p.ink} lines={2}>{selected.title}</Label>
                <View style={{ flexDirection: "row", alignItems: "center", justifyContent: "space-between", marginTop: 4 }}>
                  <Label translate={false} size={16} color={p.muted}>Trophy completion · {trophyCount(selected)}</Label>
                  <Label translate={false} size={28} bold color={platinum.has(selected.id) ? tierColor.platinum : p.accent}>{selected.total > 0 ? `${percent(selected)}%` : "—"}</Label>
                </View>
                <Progress p={p} value={percent(selected)} width={stageW - 412} height={12} />
                <View style={{ flexDirection: "row", gap: 18, marginTop: 2 }}>
                  {(["platinum", "gold", "silver", "bronze"] as const).map(tier => (
                    <View key={tier} style={{ flexDirection: "row", alignItems: "center", gap: 6 }}>
                      <Icon name="trophy" size={16} color={tierColor[tier]} />
                      <Label translate={false} size={15} bold color={p.ink}>{tierCount(selected, tier)}</Label>
                    </View>
                  ))}
                </View>
              </View>
            </View>
          </Box>
        ) : null}
      </>
    );
  }

  // 3. Steam Poster Shelf: 5-column cinematic vertical 2:3 poster cover cards
  if (layoutId === "steam_poster") {
    const cols = 5;
    const cardW = 276;
    const artW = 264;
    const artH = 396; // Exact 2:3 vertical poster ratio
    const gap = 22;
    const rowW = cols * cardW + (cols - 1) * gap;
    const baseX = Math.floor((stageW - rowW) / 2);
    const baseY = 66;
    return (
      <>
        {visible.map((entry, i) => {
          const g = selected && entry.id === selected.id ? selected : entry;
          const n = start + i;
          const isSel = n === pos;
          const isFoc = isSel && isCoverFocused;
          const x = baseX + i * (cardW + gap);
          return (
            <View
              key={g.id}
              focusable
              focusKey={`library-cover-${n}`}
              nextFocusUp={n >= cols ? `library-cover-${n}` : `library-${libFilter}`}
              nextFocusDown={`library-cover-${n}`}
              nextFocusLeft={i > 0 ? `library-cover-${n - 1}` : `library-cover-${n}`}
              nextFocusRight={i + 1 < visible.length ? `library-cover-${n + 1}` : `library-cover-${n}`}
              onFocus={() => { if (n !== pos) select(n); }}
              onPress={() => { select(n); open(g); }}
              accessibilityLabel={`Abrir registro de ${g.title}`}
              style={{
                position: "absolute", left: x, top: baseY, width: cardW, height: 504,
                borderRadius: rTile, backgroundColor: p.card, borderWidth: isFoc ? 4 : isSel ? 2 : 1,
                borderColor: focusRing(isSel), overflow: "hidden", padding: 4,
              }}
            >
              <Box x={4} y={4} w={artW} h={artH} style={{ borderRadius: rCover, overflow: "hidden" }}>
                <Artwork game={g} width={artW} height={artH} fit="cover" radius={rCover} />
                {platinum.has(g.id) ? <PlatBadge x={artW - 38} y={10} size={28} /> : null}
                {isSel ? <HoldOverlay holdProgress={holdProgress} size={artW} /> : null}
              </Box>
              <Box x={10} y={artH + 14} w={artW - 12} h={82}>
                <Label translate={false} size={17} bold color={p.ink} lines={1} style={{ width: artW - 12 }}>{g.title}</Label>
                <View style={{ flexDirection: "row", justifyContent: "space-between", alignItems: "center", marginTop: 4 }}>
                  <Label translate={false} size={13} color={p.muted} lines={1} style={{ maxWidth: 160 }}>{gameHours(g, playFmt)}</Label>
                  <Label translate={false} size={14} bold color={platinum.has(g.id) ? tierColor.platinum : p.accent}>{g.total > 0 ? `${percent(g)}%` : g.platform}</Label>
                </View>
                <Box y={58} w={artW - 12}>
                  <Progress p={p} value={percent(g)} width={artW - 12} height={6} />
                </Box>
              </Box>
            </View>
          );
        })}
        <Box x={baseX} y={596} w={rowW} h={36} style={{ alignItems: "center", justifyContent: "center" }}>
          <Label translate={false} size={14} color={p.muted}>Shelf {Math.floor(pos / cols) + 1} of {Math.max(1, Math.ceil(list.length / cols))} · ↑↓ Switch Shelf · L2 / R2 Page</Label>
        </Box>
      </>
    );
  }

  // 4. Xbox Bento Mosaic: bold 2×2 hero tile + crisp 3×2 companion grid
  if (layoutId === "xbox_bento") {
    const hero = visible[0];
    const companions = visible.slice(1, 7);
    const heroX = 18;
    const heroY = 30;
    const heroW = 560;
    const heroH = 594;
    const compX = 602;
    const compW = 282;
    const compH = 287;
    const compGapX = 20;
    const compGapY = 20;
    return (
      <>
        {hero ? (() => {
          const g = selected && hero.id === selected.id ? selected : hero;
          const n = start;
          const isSel = n === pos;
          const isFoc = isSel && isCoverFocused;
          return (
            <View
              key={g.id}
              focusable
              focusKey={`library-cover-${n}`}
              nextFocusUp={`library-${libFilter}`}
              nextFocusDown={`library-cover-${n}`}
              nextFocusLeft={`library-cover-${n}`}
              nextFocusRight={companions.length ? `library-cover-${n + 1}` : `library-cover-${n}`}
              onFocus={() => { if (n !== pos) select(n); }}
              onPress={() => { select(n); open(g); }}
              accessibilityLabel={`Abrir registro de ${g.title}`}
              style={{
                position: "absolute", left: heroX, top: heroY, width: heroW, height: heroH,
                borderRadius: cardRadius(shape, 20), backgroundColor: p.card,
                borderWidth: isFoc ? 4 : isSel ? 2 : 1, borderColor: focusRing(isSel), overflow: "hidden",
              }}
            >
              <Box x={14} y={14} w={heroW - 32} h={432} style={{ borderRadius: cardRadius(shape, 14), overflow: "hidden" }}>
                <Artwork game={g} width={heroW - 32} height={432} fit="cover" radius={cardRadius(shape, 14)} />
                {platinum.has(g.id) ? <PlatBadge x={heroW - 76} y={14} size={34} /> : null}
                {isSel ? <HoldOverlay holdProgress={holdProgress} size={432} /> : null}
              </Box>
              <Box x={20} y={460} w={heroW - 44} h={118}>
                <View style={{ flexDirection: "row", alignItems: "center", justifyContent: "space-between" }}>
                  <Label translate={false} size={13} bold color={p.accent}>{g.platform} · FEATURED</Label>
                  <Label translate={false} size={18} bold color={platinum.has(g.id) ? tierColor.platinum : p.accent}>{g.total > 0 ? `${percent(g)}%` : "—"}</Label>
                </View>
                <Label translate={false} size={28} bold color={p.ink} lines={1} style={{ marginTop: 4 }}>{g.title}</Label>
                <Label translate={false} size={15} color={p.muted} lines={1} style={{ marginTop: 2 }}>{gameHours(g, playFmt)} · {trophyCount(g)}</Label>
                <Box y={96} w={heroW - 44}>
                  <Progress p={p} value={percent(g)} width={heroW - 44} height={9} />
                </Box>
              </Box>
            </View>
          );
        })() : null}
        {companions.map((entry, ci) => {
          const g = selected && entry.id === selected.id ? selected : entry;
          const n = start + 1 + ci;
          const isSel = n === pos;
          const isFoc = isSel && isCoverFocused;
          const col = ci % 3;
          const row = Math.floor(ci / 3);
          const x = compX + col * (compW + compGapX);
          const y = heroY + row * (compH + compGapY);
          return (
            <View
              key={g.id}
              focusable
              focusKey={`library-cover-${n}`}
              nextFocusUp={row === 0 ? `library-${libFilter}` : `library-cover-${n - 3}`}
              nextFocusDown={row === 0 && ci + 3 < companions.length ? `library-cover-${n + 3}` : `library-cover-${n}`}
              nextFocusLeft={col === 0 ? `library-cover-${start}` : `library-cover-${n - 1}`}
              nextFocusRight={col < 2 && ci + 1 < companions.length ? `library-cover-${n + 1}` : `library-cover-${n}`}
              onFocus={() => { if (n !== pos) select(n); }}
              onPress={() => { select(n); open(g); }}
              accessibilityLabel={`Abrir registro de ${g.title}`}
              style={{
                position: "absolute", left: x, top: y, width: compW, height: compH,
                borderRadius: rTile, backgroundColor: p.card, borderWidth: isFoc ? 4 : isSel ? 2 : 1,
                borderColor: focusRing(isSel), overflow: "hidden",
              }}
            >
              <Box x={8} y={8} w={compW - 20} h={194} style={{ borderRadius: rCover, overflow: "hidden" }}>
                <Artwork game={g} width={compW - 20} height={194} fit="cover" radius={rCover} />
                {platinum.has(g.id) ? <PlatBadge x={compW - 56} y={8} size={26} /> : null}
                {isSel ? <HoldOverlay holdProgress={holdProgress} size={194} /> : null}
              </Box>
              <Box x={10} y={210} w={compW - 24} h={66}>
                <Label translate={false} size={16} bold color={p.ink} lines={1}>{g.title}</Label>
                <View style={{ flexDirection: "row", justifyContent: "space-between", alignItems: "center", marginTop: 2 }}>
                  <Label translate={false} size={12} color={p.muted} lines={1} style={{ maxWidth: 168 }}>{gameHours(g, playFmt)}</Label>
                  <Label translate={false} size={13} bold color={platinum.has(g.id) ? tierColor.platinum : p.accent}>{g.total > 0 ? `${percent(g)}%` : g.platform}</Label>
                </View>
                <Box y={50} w={compW - 24}>
                  <Progress p={p} value={percent(g)} width={compW - 24} height={5} />
                </Box>
              </Box>
            </View>
          );
        })}
      </>
    );
  }

  // 5. Switch Minimal Rail: ultra-clean single centered row of bold square tiles + floating title above
  if (layoutId === "switch_rail") {
    const slotW = 326;
    const gap = 30;
    const rowW = visible.length * slotW + Math.max(0, visible.length - 1) * gap;
    const baseX = Math.floor((stageW - rowW) / 2);
    return (
      <>
        {selected ? (
          <Box x={80} y={62} w={stageW - 160} h={60} style={{ alignItems: "center", justifyContent: "center" }}>
            <Label translate={false} size={36} bold color={p.accent} lines={1} style={{ textAlign: "center" }}>{selected.title}</Label>
          </Box>
        ) : null}
        {visible.map((entry, i) => {
          const g = selected && entry.id === selected.id ? selected : entry;
          const n = start + i;
          const isSel = n === pos;
          const isFoc = isSel && isCoverFocused;
          const sz = isSel ? 320 : 284;
          const x = baseX + i * (slotW + gap) + Math.floor((slotW - sz) / 2);
          const y = isSel ? 150 : 168;
          return (
            <View
              key={g.id}
              focusable
              focusKey={`library-cover-${n}`}
              nextFocusUp={`library-${libFilter}`}
              nextFocusDown={`library-cover-${n}`}
              nextFocusLeft={n > 0 ? `library-cover-${n - 1}` : `library-cover-${n}`}
              nextFocusRight={n + 1 < list.length ? `library-cover-${n + 1}` : `library-cover-${n}`}
              onFocus={() => { if (n !== pos) select(n); }}
              onPress={() => { select(n); open(g); }}
              accessibilityLabel={`Abrir registro de ${g.title}`}
              style={{
                position: "absolute", left: x, top: y, width: sz + 14, height: sz + 14, padding: 3,
                borderRadius: cardRadius(shape, 18), borderWidth: isFoc ? 5 : isSel ? 3 : 1,
                borderColor: focusRing(isSel), backgroundColor: p.card, alignItems: "center", justifyContent: "center",
              }}
            >
              <Artwork game={g} width={sz} height={sz} fit="cover" radius={cardRadius(shape, 12)} />
              {platinum.has(g.id) ? <PlatBadge x={sz - 34} y={12} size={30} /> : null}
              {isSel ? <HoldOverlay holdProgress={holdProgress} size={sz + 14} /> : null}
            </View>
          );
        })}
        {selected ? (
          <Box x={260} y={536} w={stageW - 520} h={64} c={p.card} style={{ borderRadius: 32, borderWidth: 1, borderColor: p.line, paddingLeft: 28, paddingRight: 28, flexDirection: "row", alignItems: "center", justifyContent: "space-between" }}>
            <Label translate={false} size={16} bold color={p.accent}>{selected.platform}</Label>
            <Label translate={false} size={16} color={p.muted}>{gameHours(selected, playFmt)}</Label>
            <Label translate={false} size={16} bold color={platinum.has(selected.id) ? tierColor.platinum : p.ink}>{trophyCount(selected)} · {selected.total > 0 ? `${percent(selected)}%` : "—"}</Label>
          </Box>
        ) : null}
      </>
    );
  }

  // 6. Cinematic Widescreen: 3-col panoramic 16:9 widescreen cards
  if (layoutId === "cinematic_wide") {
    const cols = 3;
    const cardW = 474;
    const artW = 458;
    const artH = 258; // ~16:9 exact
    const gapX = 24;
    const gapY = 18;
    const baseX = Math.floor((stageW - (cols * cardW + (cols - 1) * gapX)) / 2);
    return (
      <>
        {visible.map((entry, i) => {
          const g = selected && entry.id === selected.id ? selected : entry;
          const n = start + i;
          const col = i % cols;
          const row = Math.floor(i / cols);
          const isSel = n === pos;
          const isFoc = isSel && isCoverFocused;
          const x = baseX + col * (cardW + gapX);
          const y = 8 + row * (318 + gapY);
          return (
            <View
              key={g.id}
              focusable
              focusKey={`library-cover-${n}`}
              nextFocusUp={n >= cols ? `library-cover-${n}` : `library-${libFilter}`}
              nextFocusDown={`library-cover-${n}`}
              nextFocusLeft={col > 0 ? `library-cover-${n - 1}` : `library-cover-${n}`}
              nextFocusRight={col < cols - 1 && i + 1 < visible.length ? `library-cover-${n + 1}` : `library-cover-${n}`}
              onFocus={() => { if (n !== pos) select(n); }}
              onPress={() => { select(n); open(g); }}
              accessibilityLabel={`Abrir registro de ${g.title}`}
              style={{
                position: "absolute", left: x, top: y, width: cardW, height: 318,
                borderRadius: rTile, backgroundColor: p.card, borderWidth: isFoc ? 4 : isSel ? 2 : 1,
                borderColor: focusRing(isSel), overflow: "hidden",
              }}
            >
              <Box x={6} y={6} w={artW} h={artH} style={{ borderRadius: rCover, overflow: "hidden" }}>
                <Artwork game={g} width={artW} height={artH} fit="cover" radius={rCover} />
                {platinum.has(g.id) ? <PlatBadge x={artW - 38} y={10} size={28} /> : null}
                {isSel ? <HoldOverlay holdProgress={holdProgress} size={artH} /> : null}
              </Box>
              <Box x={12} y={artH + 14} w={artW - 12} h={40}>
                <View style={{ flexDirection: "row", justifyContent: "space-between", alignItems: "center", gap: 12 }}>
                  <Label translate={false} size={18} bold color={p.ink} lines={1} style={{ flex: 1 }}>{g.title}</Label>
                  <Label translate={false} size={14} color={p.muted} lines={1}>{gameHours(g, playFmt)}</Label>
                  <Label translate={false} size={15} bold color={platinum.has(g.id) ? tierColor.platinum : p.accent}>{g.total > 0 ? `${percent(g)}%` : g.platform}</Label>
                </View>
                <Box y={30} w={artW - 12}>
                  <Progress p={p} value={percent(g)} width={artW - 12} height={4} />
                </Box>
              </Box>
            </View>
          );
        })}
      </>
    );
  }

  // 7. Cover Flow Stage: oversized centered hero flanked by discrete stepped-down neighbors (1:1 snapped)
  if (layoutId === "cover_flow") {
    const offsets = [-3, -2, -1, 0, 1, 2, 3];
    const centerX = Math.floor(stageW / 2);
    const stageSpec: Record<number, { sz: number; dx: number; y: number; z: number }> = {
      [-3]: { sz: 132, dx: -598, y: 156, z: 1 },
      [-2]: { sz: 184, dx: -454, y: 130, z: 2 },
      [-1]: { sz: 256, dx: -268, y: 94, z: 3 },
      [0]: { sz: 368, dx: 0, y: 38, z: 5 },
      [1]: { sz: 256, dx: 268, y: 94, z: 3 },
      [2]: { sz: 184, dx: 454, y: 130, z: 2 },
      [3]: { sz: 132, dx: 598, y: 156, z: 1 },
    };
    return (
      <>
        {offsets.map(off => {
          const n = pos + off;
          if (n < 0 || n >= list.length) return null;
          const entry = list[n];
          if (!entry) return null;
          const g = selected && entry.id === selected.id ? selected : entry;
          const sp = stageSpec[off];
          const isSel = off === 0;
          const isFoc = isSel && isCoverFocused;
          const x = centerX + sp.dx - Math.floor(sp.sz / 2);
          return (
            <View
              key={g.id}
              focusable={isSel}
              focusKey={`library-cover-${n}`}
              nextFocusUp={`library-${libFilter}`}
              nextFocusDown={`library-cover-${n}`}
              nextFocusLeft={n > 0 ? `library-cover-${n - 1}` : `library-cover-${n}`}
              nextFocusRight={n + 1 < list.length ? `library-cover-${n + 1}` : `library-cover-${n}`}
              onFocus={() => { if (n !== pos) select(n); }}
              onPress={() => { select(n); open(g); }}
              accessibilityLabel={`Abrir registro de ${g.title}`}
              style={{
                position: "absolute", left: x, top: sp.y, width: sp.sz + 12, height: sp.sz + 12,
                padding: 2, borderRadius: cardRadius(shape, isSel ? 18 : 12),
                borderWidth: isFoc ? 4 : isSel ? 2 : 1, borderColor: focusRing(isSel),
                backgroundColor: p.card, alignItems: "center", justifyContent: "center",
                opacity: Math.abs(off) === 3 ? 0.65 : Math.abs(off) === 2 ? 0.82 : 1,
                zIndex: sp.z,
              }}
            >
              <Artwork game={g} width={sp.sz} height={sp.sz} fit="cover" radius={cardRadius(shape, isSel ? 14 : 9)} />
              {isSel && platinum.has(g.id) ? <PlatBadge x={sp.sz - 34} y={12} size={30} /> : null}
              {isSel ? <HoldOverlay holdProgress={holdProgress} size={sp.sz + 12} /> : null}
            </View>
          );
        })}
        {selected ? (
          <Box x={280} y={456} w={stageW - 560} h={172} c={p.card} style={{ borderRadius: cardRadius(shape, 18), borderWidth: 1, borderColor: p.line, padding: 22, alignItems: "center", justifyContent: "center", gap: 10 }}>
            <Label translate={false} size={32} bold color={p.ink} lines={1} style={{ textAlign: "center" }}>{selected.title}</Label>
            <Label translate={false} size={16} color={p.muted} lines={1}>{selected.platform} · {gameHours(selected, playFmt)} · {trophyCount(selected)} · {selected.total > 0 ? `${percent(selected)}%` : "—"}</Label>
            <Progress p={p} value={percent(selected)} width={560} height={10} />
          </Box>
        ) : null}
      </>
    );
  }

  // 8. Collector's Art Wall: 5-col borderless tight-gutter full-bleed square cover wall + status bar
  if (layoutId === "art_wall") {
    const cols = 5;
    const sz = 286;
    const gap = 10;
    const rowW = cols * sz + (cols - 1) * gap;
    const baseX = Math.floor((stageW - rowW) / 2);
    return (
      <>
        {visible.map((entry, i) => {
          const g = selected && entry.id === selected.id ? selected : entry;
          const n = start + i;
          const col = i % cols;
          const row = Math.floor(i / cols);
          const isSel = n === pos;
          const isFoc = isSel && isCoverFocused;
          const x = baseX + col * (sz + gap);
          const y = 8 + row * (sz + gap);
          return (
            <View
              key={g.id}
              focusable
              focusKey={`library-cover-${n}`}
              nextFocusUp={n >= cols ? `library-cover-${n}` : `library-${libFilter}`}
              nextFocusDown={`library-cover-${n}`}
              nextFocusLeft={col > 0 ? `library-cover-${n - 1}` : `library-cover-${n}`}
              nextFocusRight={col < cols - 1 && i + 1 < visible.length ? `library-cover-${n + 1}` : `library-cover-${n}`}
              onFocus={() => { if (n !== pos) select(n); }}
              onPress={() => { select(n); open(g); }}
              accessibilityLabel={`Abrir registro de ${g.title}`}
              style={{
                position: "absolute", left: x, top: y, width: sz, height: sz,
                overflow: "hidden", borderWidth: isFoc ? 4 : isSel ? 2 : 0,
                borderColor: p.accent, borderRadius: cardRadius(shape, 4),
              }}
            >
              <Artwork game={g} width={sz} height={sz} fit="cover" radius={cardRadius(shape, 2)} />
              {platinum.has(g.id) ? <PlatBadge x={sz - 34} y={8} size={26} /> : null}
              {isSel ? <HoldOverlay holdProgress={holdProgress} size={sz} /> : null}
            </View>
          );
        })}
        {selected ? (
          <Box x={baseX} y={602} w={rowW} h={52} c={p.card} style={{ borderRadius: rBadge, borderWidth: 1, borderColor: p.line, paddingLeft: 20, paddingRight: 20, flexDirection: "row", alignItems: "center", justifyContent: "space-between", gap: 16 }}>
            <Label translate={false} size={18} bold color={p.ink} lines={1} style={{ flex: 1 }}>{selected.title}</Label>
            <Label translate={false} size={14} bold color={p.accent}>{selected.platform}</Label>
            <Label translate={false} size={14} color={p.muted}>{gameHours(selected, playFmt)}</Label>
            <Label translate={false} size={16} bold color={platinum.has(selected.id) ? tierColor.platinum : p.accent}>{selected.total > 0 ? `${trophyCount(selected)} · ${percent(selected)}%` : "—"}</Label>
          </Box>
        ) : null}
      </>
    );
  }

  // 9. Split Hero Showcase: scrollable left game list + massive right-hand showcase card
  if (layoutId === "split_hero") {
    return (
      <>
        <View style={{ width: 576, height: stageH, position: "relative" }}>
          {visible.map((entry, i) => {
            const g = selected && entry.id === selected.id ? selected : entry;
            const n = start + i;
            const isSel = n === pos;
            const isFoc = isSel && isCoverFocused;
            return (
              <View
                key={g.id}
                focusable
                focusKey={`library-cover-${n}`}
                nextFocusUp={n === 0 ? `library-${libFilter}` : `library-cover-${n - 1}`}
                nextFocusDown={n + 1 < list.length ? `library-cover-${n + 1}` : `library-cover-${n}`}
                nextFocusLeft={`library-cover-${n}`}
                nextFocusRight={`library-cover-${n}`}
                onFocus={() => { if (n !== pos) select(n); }}
                onPress={() => { select(n); open(g); }}
                accessibilityLabel={`Abrir registro de ${g.title}`}
                style={{
                  position: "absolute", left: 4, top: 8 + i * 92, width: 568, height: 82,
                  borderRadius: rTile, padding: 8, flexDirection: "row", alignItems: "center", gap: 12,
                  backgroundColor: isSel ? p.soft : p.card, borderWidth: isFoc ? 3 : isSel ? 2 : 1,
                  borderColor: focusRing(isSel),
                }}
              >
                <Artwork game={g} width={62} height={62} fit="cover" radius={rCover} />
                <View style={{ flex: 1, minWidth: 0, gap: 3 }}>
                  <Label translate={false} size={16} bold color={p.ink} lines={1}>{g.title}</Label>
                  <Label translate={false} size={13} color={p.muted} lines={1}>{gameHours(g, playFmt)}</Label>
                </View>
                {platinum.has(g.id) ? <Icon name="trophy" size={16} color={tierColor.platinum} /> : null}
                <View style={{ paddingLeft: 10, paddingRight: 10, paddingTop: 4, paddingBottom: 4, borderRadius: rBadge, backgroundColor: p.bg, borderWidth: 1, borderColor: p.line }}>
                  <Label translate={false} size={14} bold color={p.accent}>{g.total > 0 ? `${percent(g)}%` : "—"}</Label>
                </View>
              </View>
            );
          })}
        </View>
        {selected ? (
          <Box x={604} y={8} w={900} h={644} c={p.card} style={{ borderWidth: 1, borderColor: p.line, borderRadius: cardRadius(shape, 18), padding: 28 }}>
            <View style={{ gap: 18 }}>
              <View style={{ flexDirection: "row", gap: 26, alignItems: "center" }}>
                <Artwork game={selected} width={296} height={296} fit="cover" radius={cardRadius(shape, 16)} />
                <View style={{ flex: 1, minWidth: 0, gap: 10 }}>
                  <View style={{ flexDirection: "row", alignItems: "center", gap: 8 }}>
                    <View style={{ paddingLeft: 12, paddingRight: 12, paddingTop: 4, paddingBottom: 4, backgroundColor: p.soft, borderRadius: rBadge }}>
                      <Label translate={false} size={13} bold color={p.accent}>{selected.platform}</Label>
                    </View>
                    {platinum.has(selected.id) ? (
                      <View style={{ paddingLeft: 12, paddingRight: 12, paddingTop: 4, paddingBottom: 4, backgroundColor: "#071426E0", borderRadius: rBadge }}>
                        <Label translate={false} size={12} bold color={tierColor.platinum}>PLATINUM</Label>
                      </View>
                    ) : null}
                  </View>
                  <Label translate={false} size={34} bold color={p.ink} lines={2}>{selected.title}</Label>
                  <Label translate={false} size={19} color={p.muted} lines={1}>{gameHours(selected, playFmt)}</Label>
                  {selected.lastPlayed && sortKeyDate(selected.lastPlayed) ? (
                    <Label translate={false} size={14} color={p.muted}>Last played: {sortKeyDate(selected.lastPlayed)}</Label>
                  ) : null}
                </View>
              </View>
              <View style={{ height: 1, backgroundColor: p.line }} />
              <View style={{ flexDirection: "row", justifyContent: "space-between", alignItems: "center" }}>
                <Label translate={false} size={19} bold color={p.ink}>Trophy Progress · {trophyCount(selected)}</Label>
                <Label translate={false} size={30} bold color={platinum.has(selected.id) ? tierColor.platinum : p.accent}>{selected.total > 0 ? `${percent(selected)}%` : "—"}</Label>
              </View>
              <Progress p={p} value={percent(selected)} width={842} height={12} />
              <View style={{ flexDirection: "row", gap: 16 }}>
                {(["platinum", "gold", "silver", "bronze"] as const).map(tier => (
                  <View key={tier} style={{ flex: 1, backgroundColor: p.bg, borderWidth: 1, borderColor: p.line, borderRadius: rTile, padding: 14, alignItems: "center", gap: 4 }}>
                    <Icon name="trophy" size={24} color={tierColor[tier]} />
                    <Label translate={false} size={24} bold color={p.ink}>{tierCount(selected, tier)}</Label>
                    <Label translate={false} size={11} color={p.muted}>{tier.toUpperCase()}</Label>
                  </View>
                ))}
              </View>
            </View>
          </Box>
        ) : null}
      </>
    );
  }

  // 10. Monolith Disc Cases: 4-col physical-edition disc cases with PS5/PS4/CUSTOM header spine
  if (layoutId === "monolith_cases") {
    const cols = 4;
    const colW = 352;
    const caseW = 240;
    const artW = 228;
    const artH = 228;
    const gapX = 24;
    const gapY = 18;
    const baseX = Math.floor((stageW - (cols * colW + (cols - 1) * gapX)) / 2);
    return (
      <>
        {visible.map((entry, i) => {
          const g = selected && entry.id === selected.id ? selected : entry;
          const n = start + i;
          const col = i % cols;
          const row = Math.floor(i / cols);
          const isSel = n === pos;
          const isFoc = isSel && isCoverFocused;
          const spine = platformSpineColor(g.custom ? "CUSTOM" : g.platform, p);
          const x = baseX + col * (colW + gapX) + Math.floor((colW - caseW) / 2);
          const y = 8 + row * (314 + gapY);
          return (
            <View
              key={g.id}
              focusable
              focusKey={`library-cover-${n}`}
              nextFocusUp={n >= cols ? `library-cover-${n}` : `library-${libFilter}`}
              nextFocusDown={`library-cover-${n}`}
              nextFocusLeft={col > 0 ? `library-cover-${n - 1}` : `library-cover-${n}`}
              nextFocusRight={col < cols - 1 && i + 1 < visible.length ? `library-cover-${n + 1}` : `library-cover-${n}`}
              onFocus={() => { if (n !== pos) select(n); }}
              onPress={() => { select(n); open(g); }}
              accessibilityLabel={`Abrir registro de ${g.title}`}
              style={{
                position: "absolute", left: x, top: y, width: caseW, height: 314,
                borderRadius: cardRadius(shape, 10), backgroundColor: p.card,
                borderWidth: isFoc ? 4 : isSel ? 2 : 1, borderColor: focusRing(isSel), overflow: "hidden",
              }}
            >
              <Box x={0} y={0} w={caseW} h={24} c={spine.bg} style={{ alignItems: "center", justifyContent: "center" }}>
                <Label translate={false} size={12} bold color={spine.ink} style={{ letterSpacing: 2 }}>{spine.label}</Label>
              </Box>
              <Box x={4} y={24} w={artW} h={artH} style={{ overflow: "hidden" }}>
                <Artwork game={g} width={artW} height={artH} fit="cover" radius={0} />
                {platinum.has(g.id) ? <PlatBadge x={artW - 34} y={8} size={26} /> : null}
                {isSel ? <HoldOverlay holdProgress={holdProgress} size={artW} /> : null}
              </Box>
              <Box x={8} y={256} w={caseW - 20} h={48}>
                <Label translate={false} size={14} bold color={p.ink} lines={1}>{g.title}</Label>
                <View style={{ flexDirection: "row", justifyContent: "space-between", alignItems: "center", marginTop: 2 }}>
                  <Label translate={false} size={11} color={p.muted} lines={1} style={{ maxWidth: 140 }}>{gameHours(g, playFmt)}</Label>
                  <Label translate={false} size={12} bold color={platinum.has(g.id) ? tierColor.platinum : p.accent}>{g.total > 0 ? `${percent(g)}%` : "—"}</Label>
                </View>
                <Box y={39} w={caseW - 20}>
                  <Progress p={p} value={percent(g)} width={caseW - 20} height={4} />
                </Box>
              </Box>
            </View>
          );
        })}
      </>
    );
  }

  // 11. Ultra-Compact Vault: 6-col × 3-row high-density squircle vault (18 per view)
  const cols = 6;
  const sz = 190;
  const gapX = 24;
  const gapY = 16;
  const baseX = Math.floor((stageW - (cols * sz + (cols - 1) * gapX)) / 2);
  return (
    <>
      {visible.map((entry, i) => {
        const g = selected && entry.id === selected.id ? selected : entry;
        const n = start + i;
        const col = i % cols;
        const row = Math.floor(i / cols);
        const isSel = n === pos;
        const isFoc = isSel && isCoverFocused;
        const x = baseX + col * (sz + gapX);
        const y = 8 + row * (sz + gapY);
        return (
          <View
            key={g.id}
            focusable
            focusKey={`library-cover-${n}`}
            nextFocusUp={n >= cols ? `library-cover-${n}` : `library-${libFilter}`}
            nextFocusDown={`library-cover-${n}`}
            nextFocusLeft={col > 0 ? `library-cover-${n - 1}` : `library-cover-${n}`}
            nextFocusRight={col < cols - 1 && i + 1 < visible.length ? `library-cover-${n + 1}` : `library-cover-${n}`}
            onFocus={() => { if (n !== pos) select(n); }}
            onPress={() => { select(n); open(g); }}
            accessibilityLabel={`Abrir registro de ${g.title}`}
            style={{
              position: "absolute", left: x, top: y, width: sz, height: sz,
              borderRadius: cardRadius(shape, 20), backgroundColor: p.card,
              borderWidth: isFoc ? 4 : isSel ? 2 : 1, borderColor: focusRing(isSel), overflow: "hidden",
            }}
          >
            <Artwork game={g} width={sz} height={sz} fit="cover" radius={cardRadius(shape, 18)} />
            {platinum.has(g.id) ? <PlatBadge x={sz - 30} y={8} size={24} /> : null}
            {g.total > 0 ? (
              <Box x={0} y={sz - 5} w={sz} h={5}>
                <Progress p={p} value={percent(g)} width={sz} height={5} />
              </Box>
            ) : null}
            {isSel ? <HoldOverlay holdProgress={holdProgress} size={sz} /> : null}
          </View>
        );
      })}
      {selected ? (
        <Box x={baseX} y={620} w={cols * sz + (cols - 1) * gapX} h={38} c={p.card} style={{ borderRadius: rBadge, borderWidth: 1, borderColor: p.line, paddingLeft: 16, paddingRight: 16, flexDirection: "row", alignItems: "center", justifyContent: "space-between" }}>
          <Label translate={false} size={15} bold color={p.ink} lines={1} style={{ flex: 1 }}>{selected.title}</Label>
          <Label translate={false} size={13} color={p.muted}>{selected.platform} · {gameHours(selected, playFmt)} · {selected.total > 0 ? `${percent(selected)}%` : "—"}</Label>
        </Box>
      ) : null}
    </>
  );
}
