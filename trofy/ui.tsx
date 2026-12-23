import {displayText} from "./display-text";
import {translate as tr,captureTitle} from "./i18n";
import {useExperience} from "./experience";
import { useEffect, useState, type ReactNode } from "react";
import { View, Text, Image, Svg, Path, Circle } from "@ps5-react/core";
import F from "./assets/Inter-Regular.ttf";
import KoreanFont from "./assets/TrofyCJKkr.ttf";
import ChineseFont from "./assets/TrofyCJKsc.ttf";
import JapaneseFont from "./assets/TrofyCJKjp.ttf";
import {language} from "./i18n";
import { useOriginalArt, useOriginalArtState } from "./original-art";
import { art } from "./art";
import { perimeterPath } from "./visual-geometry";
import type { Game, Memory, Tier, Trophy } from "./model";
import { hours, percent, complete, gameHours, trophyCount, playedDate } from "./model";
import { tvThemes, type ThemePalette } from "./themes";
import { cardRadius } from "./ui-config";
export { tvThemes, darkThemes, lightThemes, themeList, getThemePalette, type ThemeId, type ThemeMode, type ThemePalette } from "./themes";
export const palettes = { ...tvThemes, night: tvThemes.oled };
export type Colors = ThemePalette;
export const tierLabels: Record<Tier, string> = {
  platinum: "Platina",
  gold: "Ouro",
  silver: "Prata",
  bronze: "Bronze",
};
export const tierColor: Record<Tier, string> = {
  platinum: "#5095E6",
  gold: "#C49130",
  silver: "#8397A9",
  bronze: "#AC7052",
};
const paths: Record<string, string> = {
  touchpad: "M3 5h18c1 0 1.5 1 1.2 2L19 18H5L1.8 7C1.5 6 2 5 3 5zM6 9h.01M10 9h.01M14 9h.01M18 9h.01M7 13h.01M11 13h.01M15 13h.01",
  network: "M3 8a15 15 0 0 1 18 0M6 12a10 10 0 0 1 12 0m-9 4a5 5 0 0 1 6 0m-3 4h.01",
  square: "M5 5h14v14H5z",
  options: "M6 3h12a3 3 0 0 1 3 3v12a3 3 0 0 1-3 3H6a3 3 0 0 1-3-3V6a3 3 0 0 1 3-3zM8 8h8M8 12h8M8 16h8",
  home: "M3 10 12 3l9 7v10h-6v-7H9v7H3z",
  game: "M6 8h12a4 4 0 0 1 4 4l-1 6a2 2 0 0 1-3 1l-3-3H9l-3 3a2 2 0 0 1-3-1l-1-6a4 4 0 0 1 4-4M7 10v5M4.5 12.5h5M16 11h.01M19 14h.01",
  trophy:
    "M7 3h10v6a5 5 0 0 1-10 0zM7 5H3v3a4 4 0 0 0 4 4M17 5h4v3a4 4 0 0 1-4 4M12 14v5M8 21h8M9 19h6",
  image: "M3 3h18v18H3zM3 17l6-6 4 4 3-3 5 5M16 7h.01",
  activity: "M3 12h4l3-8 4 16 3-8h4",
  chart: "M4 21V11h4v10M10 21V3h4v18M16 21V7h4v14",
  settings: "M9 3h6l1 3 3 1 2 5-2 5-3 1-1 3H9l-1-3-3-1-2-5 2-5 3-1z",
  arrow: "M4 12h16M14 6l6 6-6 6",
  back: "M20 12H4M10 6l-6 6 6 6",
  clock: "M12 3a9 9 0 1 0 0 18 9 9 0 1 0 0-18M12 7v5l3 2",
  search: "M10 3a7 7 0 1 0 0 14 7 7 0 1 0 0-14M15 15l6 6",
  bookmark: "M5 3h14v19l-7-4-7 4z",
  check: "M4 12l5 5L20 6",
  lock: "M6 10h12v11H6zM8 10V7a4 4 0 0 1 8 0v3",
  play: "M8 4l13 8-13 8z",
  close: "m6 6 12 12M6 18 18 6",
  left: "m15 5-7 7 7 7",
  right: "m9 5 7 7-7 7",
  download: "M12 4v11m0 0-4-4m4 4 4-4M5 17v2a2 2 0 0 0 2 2h10a2 2 0 0 0 2-2v-2",
  globe: "M12 3a9 9 0 1 0 0 18 9 9 0 1 0 0-18M3.6 9h16.8M3.6 15h16.8M12 3a14 14 0 0 1 0 18M12 3a14 14 0 0 0 0 18",
  eyeOff: "M3 3l18 18M10.6 10.6a2 2 0 0 0 2.8 2.8M9.9 5.1A10.5 10.5 0 0 1 12 5c5 0 9 4 10 7a11 11 0 0 1-3.3 4.6M6.6 6.6A11.3 11.3 0 0 0 2 12c1 3 5 7 10 7 1.6 0 3.1-.4 4.4-1.1",
  telegram: "M21 4L3 11l6.5 2.5L18 7l-6 8.5V20l3.2-3.1L18.5 19z",
  github: "M9 19c-4 1.2-4-2-6-2.5M15 21v-3.5a3.2 3.2 0 0 0-.9-2.5c3-.3 6.1-1.5 6.1-6.6a5.2 5.2 0 0 0-1.4-3.6 4.8 4.8 0 0 0-.1-3.6s-1.1-.4-3.7 1.4a12.8 12.8 0 0 0-6.7 0C5.7 1.4 4.6 1.8 4.6 1.8a4.8 4.8 0 0 0-.1 3.6 5.2 5.2 0 0 0-1.4 3.6c0 5.1 3.1 6.3 6.1 6.6a3.2 3.2 0 0 0-.9 2.5V21",
};
export function Icon({
  name,
  size = 24,
  color = "#63748B",
}: {
  name: string;
  size?: number;
  color?: string;
}) {
  return (
    <Svg
      width={size}
      height={size}
      viewBox="0 0 24 24"
      style={{ width: size, height: size }}
    >
      <Path
        d={paths[name] ?? paths.trophy}
        fill="none"
        stroke={color}
        strokeWidth={1.8}
        strokeLinecap="round"
        strokeLinejoin="round"
      />
      {name === "settings" ? (
        <Circle
          cx={12}
          cy={12}
          r={3}
          fill="none"
          stroke={color}
          strokeWidth={1.8}
        />
      ) : null}
    </Svg>
  );
}
export function Label({
  children,
  size = 18,
  color = "#111D32",
  bold = false,
  style = {},
  lines,
  translate = true,
}: {
  children: ReactNode;
  size?: number;
  color?: string;
  bold?: boolean;
  style?: any;
  lines?: number;
  translate?:boolean;
}) {
  const value=Array.isArray(children)&&children.every(v=>typeof v==="string"||typeof v==="number")?children.join(""):children;
  useExperience(); // Re-render even memoized page labels when language changes.
  const text=typeof value==="string"?displayText(translate?tr(value):value):Array.isArray(value)?value.map(v=>typeof v==="string"?displayText(translate?tr(v):v):v):value;
  const content=typeof text==="string"?text:Array.isArray(text)?text.filter(v=>typeof v==="string").join(""):"";
  const locale=language();
  const family=/[\uac00-\ud7af]/.test(content)?KoreanFont:/[\u3040-\u30ff]/.test(content)?JapaneseFont:/[\u3400-\u9fff]/.test(content)?(locale==="ja"?JapaneseFont:locale==="ko"?KoreanFont:ChineseFont):F;
  return (
    <Text
      numberOfLines={lines}
      style={{
        fontFamily: family,
        fontSize: size,
        lineHeight: family===F?size*1.4:Math.ceil(size*1.6),
        fontWeight: bold ? "700" : "400",
        color,
        ...style,
      }}
    >
      {text}
    </Text>
  );
}
export function Box({
  children,
  x = 0,
  y = 0,
  w,
  h,
  c,
  style = {},
}: {
  children?: ReactNode;
  x?: number;
  y?: number;
  w?: number;
  h?: number;
  c?: string;
  style?: any;
}) {
  return (
    <View
      style={{
        position: "absolute",
        left: x,
        top: y,
        width: w,
        height: h,
        backgroundColor: c,
        ...style,
      }}
    >
      {children}
    </View>
  );
}
export function Panel({
  children,
  x = 0,
  y = 0,
  w,
  h,
  p,
}: {
  children?: ReactNode;
  x?: number;
  y?: number;
  w: number;
  h: number;
  p: Colors;
}) {
  const { preferences } = useExperience();
  return (
    <Box
      x={x}
      y={y}
      w={w}
      h={h}
      c={p.card}
      style={{ borderRadius: cardRadius(preferences.cardShape, 16), borderWidth: 1, borderColor: p.line }}
    >
      {children}
    </Box>
  );
}
export function Button({
  children,
  onPress,
  p,
  style = {},
  label,
  focusKey,
  focusable = true,
  primary = false,
  pressScale,
  onFocus, nextFocusUp,nextFocusDown,nextFocusLeft,nextFocusRight,
}: {
  children?: ReactNode;
  onPress: () => void;
  p: Colors;
  style?: any;
  label?: string;
  focusKey?: string;
  focusable?: boolean;
  primary?: boolean;
  pressScale?: number;
  onFocus?: ()=>void;
  nextFocusUp?:string;nextFocusDown?:string;nextFocusLeft?:string;nextFocusRight?:string;
}) {
  const { preferences } = useExperience();
  const baseRadius = typeof style.borderRadius === "number" ? style.borderRadius : 10;
  return (
    <View
      onPress={onPress}
      focusable={focusable}
      focusKey={focusKey}
      onFocus={onFocus} nextFocusUp={nextFocusUp} nextFocusDown={nextFocusDown} nextFocusLeft={nextFocusLeft} nextFocusRight={nextFocusRight}
      accessibilityLabel={label?tr(label):undefined}
      style={({ focused, pressed }: { focused: boolean; pressed: boolean }) => ({
        padding: 10,
        borderWidth: 2,
        backgroundColor: primary ? p.accent : focused ? p.soft : "transparent",
        flexDirection: "row",
        alignItems: "center",
        gap: 10,
        ...style,
        borderRadius: cardRadius(preferences.cardShape, baseRadius),
        ...(pressScale ? {transform:[{scale:pressed?pressScale:1}]} : {}),
        borderColor: focused ? (primary ? "#FFFFFF" : p.accent) : (style.borderColor ?? "transparent"),
      })}
    >
      {children}
    </View>
  );
}
export function Progress({
  value,
  p,
  width = 260,
  height = 7,
}: {
  value: number;
  p: Colors;
  width?: number;
  height?: number;
}) {
  const { preferences } = useExperience();
  const r = cardRadius(preferences.cardShape, Math.max(2, Math.round(height / 2) + 1));
  return (
    <View
      style={{
        width,
        height,
        backgroundColor: p.line,
        borderRadius: r,
        overflow: "hidden",
      }}
    >
      <View
        style={{
          width: Math.round((width * Math.min(100, Math.max(0, value))) / 100),
          height,
          backgroundColor: p.accent,
          borderRadius: r,
        }}
      />
    </View>
  );
}
export function Artwork({
  game,
  kind = "cover",
  width,
  height,
  radius = 10,
  fit,
}: {
  game: Game;
  kind?: string;
  width: number;
  height: number;
  radius?: number;
  fit?: "cover" | "contain";
}) {
  const { preferences } = useExperience();
  const r = cardRadius(preferences.cardShape, radius);
  const original = useOriginalArt("cover", game.id, /^(PPSA|CUSA|CUST)\d{5}$/.test(game.id));
  const source = original ?? game.cover ?? art[`${game.id}_${kind}` as keyof typeof art];
  if (!source) return <View style={{ width, height, borderRadius: r, backgroundColor: "#293A50", alignItems: "center", justifyContent: "center" }}><Icon name="game" size={Math.min(56, height / 2)} color="#B7C9DD" /></View>;
  return (
    <Image
      source={source}
      resizeMode={fit ?? (original || game.cover ? "contain" : "cover")}
      style={{
        width,
        height,
        borderRadius: r,
        backgroundColor: "#293A50",
      }}
    />
  );
}
export function PhotoProgress({ p, width, height, value }: { p: Colors; width: number; height: number; value: number }) {
  const track = perimeterPath(width, height, 1), progress = perimeterPath(width, height, value);
  return <Box w={width} h={height}><Svg width={width} height={height} viewBox={`0 0 ${width} ${height}`}><Path d={track} fill="none" stroke={p.line} strokeWidth={4} />{progress ? <Path d={progress} fill="none" stroke={p.accent} strokeWidth={4} /> : null}</Svg></Box>;
}
export function Title({
  children,
  link,
  onLink,
  p,
  translate=true,
}: {
  children: ReactNode;
  link?: string;
  onLink?: () => void;
  p: Colors;
  translate?:boolean;
}) {
  return (
    <View
      style={{
        height: 44,
        flexDirection: "row",
        alignItems: "center",
        justifyContent: "space-between",
      }}
    >
      <Label translate={translate} size={24} bold color={p.ink}>
        {children}
      </Label>
      {link && onLink ? (
        <Button p={p} onPress={onLink}>
          <Label size={14} color={p.accent}>
            {link}
          </Label>
          <Icon name="arrow" size={18} color={p.accent} />
        </Button>
      ) : null}
    </View>
  );
}
export function Pill({
  label,
  selected,
  onPress,
  p,
  focusKey,
}: {
  label: string;
  selected?: boolean;
  onPress: () => void;
  p: Colors;
  focusKey?: string;
}) {
  return (
    <Button
      onPress={onPress}
      p={p}
      focusKey={focusKey}
      style={{
        backgroundColor: selected ? p.soft : p.card,
        paddingLeft: 18,
        paddingRight: 18,
      }}
    >
      <Label size={16} color={selected ? p.accent : p.muted} bold={selected}>
        {label}
      </Label>
    </Button>
  );
}
export function Empty({
  p,
  title,
  subtitle,
  action,
  onAction,
}: {
  p: Colors;
  title: string;
  subtitle: string;
  action?: string;
  onAction?: () => void;
}) {
  return (
    <View
      style={{
        alignItems: "center",
        justifyContent: "center",
        width: 1290,
        height: 610,
        gap: 20,
      }}
    >
      <Icon name="bookmark" size={60} color={p.accent} />
      <Label size={32} color={p.ink} bold>
        {title}
      </Label>
      <Label
        size={20}
        color={p.muted}
        style={{ width: 760, textAlign: "center" }}
      >
        {subtitle}
      </Label>
      {action && onAction ? (
        <Button
          p={p}
          onPress={onAction}
          primary
          style={{ paddingLeft: 24, paddingRight: 24 }}
        >
          <Label color="#FFFFFF">{action}</Label>
        </Button>
      ) : null}
    </View>
  );
}
export function TrophyStrip({
  trophies,
  p,
  incomplete,
}: {
  trophies: Trophy[];
  incomplete?: boolean;
  p: Colors;
}) {
  return (
    <View style={{ flexDirection: "row", justifyContent: "space-between" }}>
      {(Object.keys(tierLabels) as Tier[]).map((tier) => (
        <View
          key={tier}
          style={{
            flexDirection: "row",
            alignItems: "center",
            gap: 8,
            width: 110,
          }}
        >
          <View
            style={{ width: 44, height: 44, alignItems: "center", justifyContent: "center", backgroundColor: p.soft, borderRadius: 22 }}
          >
            <Icon name="trophy" size={28} color={tierColor[tier]} />
          </View>
          <View>
            <Label size={24} bold color={p.ink}>
              {trophies.some((t) => t.stateKnown !== false) ? trophies.filter((t) => t.earned && t.stateKnown !== false && t.tier === tier).length : "—"}
            </Label>
            <Label size={14} color={p.muted}>
              {tierLabels[tier]}
            </Label>
          </View>
        </View>
      ))}
    </View>
  );
}
export function TrophyArtwork({ trophy, p, size = 62 }: { trophy: Trophy; p: Colors; size?: number }) {
  const original = useOriginalArt("trophy", trophy.id, trophy.earned && trophy.stateKnown !== false && /^(PPSA|CUSA|CUST)\d{5}-\d{4}$/.test(trophy.id));
  const source = original ?? trophy.icon;
  if (trophy.earned && trophy.stateKnown !== false && source) return (
    <Image source={source} resizeMode="contain" style={{ width: size, height: size, borderRadius: size / 2, backgroundColor: p.soft }} />
  );
  return (
    <View style={{ width: size, height: size, borderRadius: size / 2, backgroundColor: p.soft, alignItems: "center", justifyContent: "center" }}>
      <Icon name={trophy.earned || trophy.stateKnown === false ? "trophy" : "lock"} size={Math.round(size / 2)} color={trophy.earned ? tierColor[trophy.tier] : p.muted} />
    </View>
  );
}
export function GameMini({
  game,
  p,
  onPress,
  width = 350,
}: {
  game: Game;
  p: Colors;
  onPress: () => void;
  width?: number;
}) {
  const { preferences } = useExperience();
  return (
    <Button
      onPress={onPress}
      p={p}
      label={`Abrir ${game.title}`}
      style={{
        width,
        height: 96,
        padding: 8,
        borderColor: p.line,
        backgroundColor: p.card,
      }}
    >
      <Artwork game={game} width={94} height={72} />
      <View style={{ flex: 1, gap: 5 }}>
        <Label translate={false} size={18} bold color={p.ink} lines={1}>
          {game.title}
        </Label>
        <View style={{ flexDirection: "row", gap: 14, alignItems: "center" }}>
          <Label size={14} color={p.muted}>
            {gameHours(game, preferences.playtimeFormat)}
          </Label>
          <Label size={14} color={p.muted}>
            {trophyCount(game)}
          </Label>
          {complete(game) ? (
            <Icon name="trophy" size={16} color={tierColor.platinum} />
          ) : null}
        </View>
        <Progress value={percent(game)} p={p} width={190} />
      </View>
    </Button>
  );
}
export function MemoryTile({
  memory,
  p,
  onPress,
  width = 350,
  height = 110,
  navigation = {},
  onFocus,
}: {
  memory: Memory;
  p: Colors;
  onPress: () => void;
  width?: number;
  height?: number;
  navigation?: Record<string,string>;
  onFocus?: ()=>void;
}) {
  const image = useOriginalArtState("mediaThumb", memory.id, !memory.artKey);
  const source = image.source ?? art[memory.artKey as keyof typeof art];
  return (
    <Button
      p={p}
      onPress={onPress}
      label={`${memory.kind === "video" ? "Abrir prévia do vídeo" : "Abrir imagem"}: ${memory.title}`}
      focusKey={`memory-${memory.id}`}
      {...navigation}
      onFocus={onFocus}
      style={{
        width,
        padding: 4,
        flexDirection: "column",
        alignItems: "stretch",
        gap: 4,
      }}
    >
      <View style={{ width: width - 8, height, borderRadius: 10, overflow: "hidden", backgroundColor: p.soft }}>
        {source ? <Image source={source} resizeMode="cover" style={{ width: width - 8, height }} />
          : <View style={{ width: width - 8, height, alignItems: "center", justifyContent: "center", gap: 6 }}><Icon name="image" size={30} color={p.muted} /><Label size={13} color={p.muted}>{image.pending ? "Carregando prévia" : "Prévia indisponível"}</Label></View>}
        {memory.kind === "video" ? <Box x={10} y={height - 34} w={110} h={26} c="#112236E8" style={{ borderRadius: 5, flexDirection: "row", alignItems: "center", gap: 5, paddingLeft: 7 }}><Icon name="play" size={15} color="#FFFFFF" /><Label size={12} color="#FFFFFF">Prévia do clipe</Label></Box> : null}
      </View>
      <Label translate={false} size={16} color={p.ink} lines={1}>
        {captureTitle(memory.title)}
      </Label>
      <Label size={13} color={p.muted} lines={1}>
        {playedDate(memory.date)} · {memory.kind === "video" ? "Prévia de vídeo" : "Imagem"}
      </Label>
    </Button>
  );
}

export function GameBackdrop({ game, p, cachedSource }: { game: Game; p: Colors; cachedSource?: string }) {
  const original = useOriginalArt("background", game.id, !cachedSource && /^(PPSA|CUSA|CUST)\d{5}$/.test(game.id) && (!game.custom || game.hasBackground !== false));
  const source = cachedSource ?? original ?? art[`${game.id}_hero` as keyof typeof art];
  if (!source) return null;
  return <Box w={1600} h={900}>
    <Image source={source} resizeMode="cover" style={{ width: 1600, height: 900 }} />
    <Box w={1600} h={900} c={p.backdropScrim} />
    <Box y={520} w={1600} h={380} c={p.isLight ? "#F4F6F8C0" : "#00000080"} />
  </Box>;
}
export function MediaBackdrop({ memory }: { memory: Memory }) {
  const kind = memory.kind === "video" ? "mediaThumb" : "photo";
  const original = useOriginalArtState(kind, memory.id, !memory.artKey);
  const thumbSource = !memory.artKey && kind === "photo" ? (() => {
    try { return globalThis.__trofyArtwork?.peek?.("mediaThumb", memory.id)?.source; } catch { return undefined; }
  })() : undefined;
  const source = original.source ?? thumbSource ?? art[memory.artKey as keyof typeof art];
  const [blurred, setBlurred] = useState<string | undefined>(() => {
    try {
      return globalThis.__trofyArtwork?.blurAsset?.(kind, memory.id)
        ?? (kind === "photo" ? globalThis.__trofyArtwork?.blurAsset?.("mediaThumb", memory.id) : null)
        ?? undefined;
    } catch { return undefined; }
  });
  useEffect(() => {
    try {
      const next = (original.source ? globalThis.__trofyArtwork?.blurAsset?.(kind, memory.id) : null)
        ?? (kind === "photo" ? globalThis.__trofyArtwork?.blurAsset?.("mediaThumb", memory.id) : null)
        ?? undefined;
      if (next) setBlurred(next);
    } catch {}
  }, [kind, memory.id, original.source]);
  useEffect(() => () => { try { globalThis.__trofyArtwork?.clearBackdrop?.(); } catch {} }, []);
  return (
    <Box w={1600} h={900} c="#0A0D12">
      {blurred ? <Image source={blurred} resizeMode="stretch" style={{ position: "absolute", left: 0, top: 0, width: 1600, height: 900 }} />
        : source && typeof window !== "undefined" ? <Image source={source} resizeMode="cover" style={{ position: "absolute", left: -40, top: -40, width: 1680, height: 980, filter: "blur(32px)" } as any} />
        : null}
      <Box w={1600} h={900} c="#0A0D12B8" />
    </Box>
  );
}
export function MemoryImage({ memory, width, height }: { memory: Memory; width: number; height: number }) {
  const kind = memory.kind === "video" ? "mediaThumb" : "photo";
  const original = useOriginalArtState(kind, memory.id, !memory.artKey);
  const thumbFallback = !original.source && !memory.artKey && kind === "photo" ? (() => {
    try { return globalThis.__trofyArtwork?.peek?.("mediaThumb", memory.id)?.source; } catch { return undefined; }
  })() : undefined;
  const source = original.source ?? thumbFallback ?? art[memory.artKey as keyof typeof art];
  return source ? <Image source={source} resizeMode="contain" style={{ width, height }} />
    : <View style={{ width, height, alignItems: "center", justifyContent: "center", gap: 18 }}><Icon name="image" size={64} color="#B7C9DD" /><Label size={22} color="#B7C9DD">{original.pending ? "Carregando imagem" : "Imagem indisponível nesta leitura"}</Label><Label size={17} color="#B7C9DD">{original.error ?? ""}</Label></View>;
}
