export const uiLayoutIds = [
  "classic",
  "horizon",
  "switch",
  "steamdeck",
  "xmb_split",
  "bento",
  "cinema",
  "trophy_hunter",
  "collectors_wall",
  "compact_list",
] as const;

export type UiLayoutId = (typeof uiLayoutIds)[number];

export const playtimeFormats = ["human", "exact"] as const;
export type PlaytimeFormat = (typeof playtimeFormats)[number];

export const cardShapes = ["rounded", "sharp"] as const;
export type CardShape = (typeof cardShapes)[number];

export const coverStatsModes = ["always", "focus"] as const;
export type CoverStatsMode = (typeof coverStatsModes)[number];

export const galleryGridLayoutIds = ["2x2", "3x3", "4x3", "4x4"] as const;
export type GalleryGridLayout = (typeof galleryGridLayoutIds)[number];

export interface GalleryGridLayoutConfig {
  id: GalleryGridLayout;
  label: string;
  subtitle: string;
  cols: number;
  rows: number;
  perView: number;
  cardW: number;
  cardH: number;
  gapX: number;
  gapY: number;
  startX: number;
  startY: number;
  radius: number;
  focusRingPad: number;
  pillScale: number;
  pageStride: number;
  prefetchCount: number;
}

export const galleryGridLayouts: readonly GalleryGridLayoutConfig[] = [
  {
    id: "2x2",
    label: "2 × 2",
    subtitle: "Large · 4 per view",
    cols: 2,
    rows: 2,
    perView: 4,
    cardW: 528,
    cardH: 297,
    gapX: 28,
    gapY: 25,
    startX: 16,
    startY: 18,
    radius: 14,
    focusRingPad: 7,
    pillScale: 1.0,
    pageStride: 4,
    prefetchCount: 6,
  },
  {
    id: "3x3",
    label: "3 × 3",
    subtitle: "Balanced · 9 per view",
    cols: 3,
    rows: 3,
    perView: 9,
    cardW: 336,
    cardH: 189,
    gapX: 24,
    gapY: 20,
    startX: 30,
    startY: 23,
    radius: 12,
    focusRingPad: 5,
    pillScale: 0.86,
    pageStride: 9,
    prefetchCount: 12,
  },
  {
    id: "4x3",
    label: "4 × 3",
    subtitle: "Compact · 12 per view",
    cols: 4,
    rows: 3,
    perView: 12,
    cardW: 256,
    cardH: 144,
    gapX: 16,
    gapY: 22,
    startX: 22,
    startY: 36,
    radius: 10,
    focusRingPad: 4,
    pillScale: 0.78,
    pageStride: 12,
    prefetchCount: 16,
  },
  {
    id: "4x4",
    label: "4 × 4",
    subtitle: "Wall · 16 per view",
    cols: 4,
    rows: 4,
    perView: 16,
    cardW: 256,
    cardH: 144,
    gapX: 16,
    gapY: 12,
    startX: 22,
    startY: 18,
    radius: 10,
    focusRingPad: 4,
    pillScale: 0.78,
    pageStride: 16,
    prefetchCount: 20,
  },
];

export const galleryGridLayoutMap: Record<GalleryGridLayout, GalleryGridLayoutConfig> = Object.fromEntries(
  galleryGridLayouts.map(l => [l.id, l]),
) as Record<GalleryGridLayout, GalleryGridLayoutConfig>;

export function normalizeGalleryGridLayout(value: unknown): GalleryGridLayout {
  return typeof value === "string" && (galleryGridLayoutIds as readonly string[]).includes(value)
    ? (value as GalleryGridLayout)
    : "3x3";
}

export function getGalleryGridLayout(id: GalleryGridLayout): GalleryGridLayoutConfig {
  return galleryGridLayoutMap[normalizeGalleryGridLayout(id)];
}

export type LibraryFilter = "all" | "ps5" | "ps4" | "platinum" | "in_progress";
export type LibrarySort = "recent" | "most_played" | "highest_pct" | "alpha";

export const libraryFilterOrder: readonly { id: LibraryFilter; label: string; width: number }[] = [
  { id: "all", label: "Todos", width: 78 },
  { id: "platinum", label: "Platinados", width: 112 },
  { id: "ps5", label: "PS5", width: 64 },
  { id: "ps4", label: "PS4", width: 64 },
  { id: "in_progress", label: "In Progress", width: 116 },
];

export const librarySortOrder: readonly { id: LibrarySort; label: string }[] = [
  { id: "recent", label: "Recently Played" },
  { id: "most_played", label: "Most Played" },
  { id: "highest_pct", label: "Highest %" },
  { id: "alpha", label: "A–Z" },
];

export interface UiLayoutConfig {
  id: UiLayoutId;
  name: string;
  shortName: string;
  subtitle: string;
  libraryMode: "grid" | "rail" | "split" | "list";
  cols: number;
  visibleCount: number;
  pageStride: number;
  cardW: number;
  cardH: number;
  artW: number;
  artH: number;
  colGap: number;
  rowGap: number;
  startX: number;
  startY: number;
  showBarFused?: boolean;
  statsOnFocusByDefault?: boolean;
  trophySpotlight?: boolean;
  fit?: "contain" | "cover";
  squareTile?: boolean;
}

export const uiLayouts: readonly UiLayoutConfig[] = [
  {
    id: "classic",
    name: "Play Hub Classic",
    shortName: "Classic",
    subtitle: "Split-hero Home · 4-col grid",
    libraryMode: "grid",
    cols: 4,
    visibleCount: 12,
    pageStride: 8,
    cardW: 228,
    cardH: 329,
    artW: 216,
    artH: 216,
    colGap: 330,
    rowGap: 316,
    startX: 14,
    startY: 10,
    fit: "contain",
  },
  {
    id: "horizon",
    name: "PS5 Horizon",
    shortName: "Horizon",
    subtitle: "Floating 1-row game rail",
    libraryMode: "rail",
    cols: 5,
    visibleCount: 5,
    pageStride: 5,
    cardW: 224,
    cardH: 224,
    artW: 212,
    artH: 212,
    colGap: 256,
    rowGap: 0,
    startX: 18,
    startY: 84,
    fit: "cover",
    squareTile: true,
  },
  {
    id: "switch",
    name: "Switch Minimal",
    shortName: "Switch",
    subtitle: "Crisp square strip · minimal chrome",
    libraryMode: "rail",
    cols: 4,
    visibleCount: 4,
    pageStride: 4,
    cardW: 294,
    cardH: 294,
    artW: 278,
    artH: 278,
    colGap: 316,
    rowGap: 0,
    startX: 14,
    startY: 96,
    fit: "cover",
    squareTile: true,
  },
  {
    id: "steamdeck",
    name: "Steam Deck Big Picture",
    shortName: "Steam Deck",
    subtitle: "Rotation ribbon · 5-col fused bars",
    libraryMode: "grid",
    cols: 5,
    visibleCount: 10,
    pageStride: 5,
    cardW: 236,
    cardH: 312,
    artW: 224,
    artH: 238,
    colGap: 254,
    rowGap: 326,
    startX: 8,
    startY: 10,
    showBarFused: true,
    fit: "cover",
  },
  {
    id: "xmb_split",
    name: "XMB Split-View",
    shortName: "XMB Split",
    subtitle: "Left list · live right Showcase",
    libraryMode: "split",
    cols: 1,
    visibleCount: 7,
    pageStride: 7,
    cardW: 560,
    cardH: 82,
    artW: 62,
    artH: 62,
    colGap: 0,
    rowGap: 92,
    startX: 0,
    startY: 8,
    fit: "cover",
  },
  {
    id: "bento",
    name: "Bento Esports HUD",
    shortName: "Bento HUD",
    subtitle: "Modular stat tiles · 5-col grid",
    libraryMode: "grid",
    cols: 5,
    visibleCount: 10,
    pageStride: 5,
    cardW: 236,
    cardH: 306,
    artW: 224,
    artH: 214,
    colGap: 254,
    rowGap: 320,
    startX: 8,
    startY: 10,
    showBarFused: true,
    fit: "cover",
  },
  {
    id: "cinema",
    name: "Cinema Showcase",
    shortName: "Cinema",
    subtitle: "Framed 4K hero · wide 3-col cards",
    libraryMode: "grid",
    cols: 3,
    visibleCount: 6,
    pageStride: 3,
    cardW: 398,
    cardH: 312,
    artW: 386,
    artH: 216,
    colGap: 422,
    rowGap: 328,
    startX: 12,
    startY: 10,
    showBarFused: true,
    fit: "cover",
  },
  {
    id: "trophy_hunter",
    name: "Trophy Hunter Pro",
    shortName: "Trophy Pro",
    subtitle: "Platinum & closest-to-100% focus",
    libraryMode: "grid",
    cols: 4,
    visibleCount: 8,
    pageStride: 4,
    cardW: 298,
    cardH: 314,
    artW: 286,
    artH: 204,
    colGap: 316,
    rowGap: 326,
    startX: 10,
    startY: 10,
    showBarFused: true,
    trophySpotlight: true,
    fit: "cover",
  },
  {
    id: "collectors_wall",
    name: "Collector's Wall",
    shortName: "Wall 6×3",
    subtitle: "Edge-to-edge 6-col cover mosaic",
    libraryMode: "grid",
    cols: 6,
    visibleCount: 18,
    pageStride: 12,
    cardW: 202,
    cardH: 204,
    artW: 194,
    artH: 196,
    colGap: 210,
    rowGap: 214,
    startX: 4,
    startY: 10,
    statsOnFocusByDefault: true,
    fit: "cover",
  },
  {
    id: "compact_list",
    name: "Compact List Pro",
    shortName: "List Pro",
    subtitle: "High-speed rows for 100+ games",
    libraryMode: "list",
    cols: 1,
    visibleCount: 8,
    pageStride: 8,
    cardW: 1252,
    cardH: 72,
    artW: 54,
    artH: 54,
    colGap: 0,
    rowGap: 80,
    startX: 6,
    startY: 8,
    fit: "cover",
  },
];

export const uiLayoutMap: Record<UiLayoutId, UiLayoutConfig> = Object.fromEntries(
  uiLayouts.map(l => [l.id, l]),
) as Record<UiLayoutId, UiLayoutConfig>;

export function normalizeUiLayout(value: unknown): UiLayoutId {
  return typeof value === "string" && (uiLayoutIds as readonly string[]).includes(value)
    ? (value as UiLayoutId)
    : "classic";
}

export function normalizePlaytimeFormat(value: unknown): PlaytimeFormat {
  return value === "exact" ? "exact" : "human";
}

export function normalizeCardShape(value: unknown): CardShape {
  return value === "sharp" ? "sharp" : "rounded";
}

export function normalizeCoverStatsMode(value: unknown): CoverStatsMode {
  return value === "focus" ? "focus" : "always";
}

export function getUiLayout(id: UiLayoutId): UiLayoutConfig {
  return uiLayoutMap[normalizeUiLayout(id)];
}

export function cardRadius(shape: CardShape, base: number): number {
  if (shape === "sharp") return base <= 4 ? 1 : base <= 10 ? 2 : 3;
  return base;
}

function formatCommaInt(n: number): string {
  const s = String(Math.max(0, Math.round(n)));
  if (s.length <= 3) return s;
  let out = "";
  for (let i = 0; i < s.length; i++) {
    if (i > 0 && (s.length - i) % 3 === 0) out += ",";
    out += s[i];
  }
  return out;
}

export function formatExactPlaytime(totalMinutes: number): string {
  const total = Math.max(0, Math.floor(Number.isFinite(totalMinutes) ? totalMinutes : 0));
  const h = Math.floor(total / 60);
  const m = total % 60;
  return m > 0 ? `${h} h ${m} min` : `${h} h`;
}

export function formatPlaytime(totalMinutes: number, format: PlaytimeFormat = "human"): string {
  const safeMin = Math.max(0, Number.isFinite(totalMinutes) ? totalMinutes : 0);
  if (format === "exact") {
    if (safeMin > 0 && safeMin < 60) return `${Math.floor(safeMin)} min`;
    return formatExactPlaytime(safeMin);
  }
  if (safeMin <= 0) return "0 hours";
  const totalHours = Math.round(safeMin / 60);
  if (totalHours < 1) return "< 1 hour";
  if (totalHours < 24) return totalHours === 1 ? "about 1 hour" : `about ${totalHours} hours`;
  if (totalHours < 720) {
    const days = Math.max(1, Math.round(totalHours / 24));
    return `${days === 1 ? "1 day" : `${days} days`} (${formatCommaInt(totalHours)} hours)`;
  }
  if (totalHours < 8760) {
    const months = Math.max(1, Math.round(totalHours / 730));
    return `about ${months === 1 ? "1 month" : `${months} months`} (${formatCommaInt(totalHours)} hours)`;
  }
  const years = Math.max(1, Math.round(totalHours / 8760));
  return `about ${years === 1 ? "1 year" : `${years} years`} (${formatCommaInt(totalHours)} hours)`;
}

export const libraryLayoutIds = [
  "classic_grid",
  "ps5_horizon",
  "steam_poster",
  "xbox_bento",
  "switch_rail",
  "cinematic_wide",
  "cover_flow",
  "art_wall",
  "split_hero",
  "monolith_cases",
  "compact_vault",
] as const;

export type LibraryLayoutId = (typeof libraryLayoutIds)[number];

export interface LibraryLayoutConfig {
  id: LibraryLayoutId;
  name: string;
  subtitle: string;
  navMode: "grid" | "horizontal" | "vertical" | "bento";
  cols: number;
  visibleCount: number;
  pageStride: number;
}

export const libraryLayouts: readonly LibraryLayoutConfig[] = [
  { id: "classic_grid", name: "Classic Grid", subtitle: "4-col square cards", navMode: "grid", cols: 4, visibleCount: 12, pageStride: 8 },
  { id: "ps5_horizon", name: "PS5 Horizon Ribbon", subtitle: "Top ribbon + hero spotlight", navMode: "horizontal", cols: 6, visibleCount: 6, pageStride: 6 },
  { id: "steam_poster", name: "Steam Poster Shelf", subtitle: "5-col 2:3 poster shelf", navMode: "grid", cols: 5, visibleCount: 5, pageStride: 5 },
  { id: "xbox_bento", name: "Xbox Bento Mosaic", subtitle: "2×2 hero + 6 companions", navMode: "bento", cols: 4, visibleCount: 7, pageStride: 7 },
  { id: "switch_rail", name: "Switch Minimal Rail", subtitle: "4 bold centered tiles", navMode: "horizontal", cols: 4, visibleCount: 4, pageStride: 4 },
  { id: "cinematic_wide", name: "Cinematic Widescreen", subtitle: "3-col 16:9 panoramic", navMode: "grid", cols: 3, visibleCount: 6, pageStride: 6 },
  { id: "cover_flow", name: "Cover Flow Stage", subtitle: "Centered hero + stepped wings", navMode: "horizontal", cols: 5, visibleCount: 7, pageStride: 5 },
  { id: "art_wall", name: "Collector's Art Wall", subtitle: "5-col borderless mosaic", navMode: "grid", cols: 5, visibleCount: 10, pageStride: 10 },
  { id: "split_hero", name: "Split Hero Showcase", subtitle: "Left list + right showcase", navMode: "vertical", cols: 1, visibleCount: 7, pageStride: 7 },
  { id: "monolith_cases", name: "Monolith Disc Cases", subtitle: "4-col physical edition cases", navMode: "grid", cols: 4, visibleCount: 8, pageStride: 8 },
  { id: "compact_vault", name: "Ultra-Compact Vault", subtitle: "6-col squircle vault (18)", navMode: "grid", cols: 6, visibleCount: 18, pageStride: 18 },
];

export const libraryLayoutMap: Record<LibraryLayoutId, LibraryLayoutConfig> = Object.fromEntries(
  libraryLayouts.map(l => [l.id, l]),
) as Record<LibraryLayoutId, LibraryLayoutConfig>;

export function normalizeLibraryLayout(value: unknown): LibraryLayoutId {
  return typeof value === "string" && (libraryLayoutIds as readonly string[]).includes(value)
    ? (value as LibraryLayoutId)
    : "classic_grid";
}

export function getLibraryLayout(id: LibraryLayoutId): LibraryLayoutConfig {
  return libraryLayoutMap[normalizeLibraryLayout(id)];
}

