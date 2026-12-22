export const themeIds = [
  "blue",
  "oled",
  "crimson",
  "gold",
  "cyber",
  "nordic",
  "emerald",
  "sakura",
  "ps2",
  "frost",
] as const;

export type ThemeId = (typeof themeIds)[number];

export interface ThemePalette {
  id: ThemeId;
  name: string;
  subtitle: string;
  bg: string;
  card: string;
  ink: string;
  muted: string;
  side: string;
  sideText: string;
  accent: string;
  accent2?: string;
  soft: string;
  line: string;
  banner: string;
  backdropScrim: string;
  onAccent: string;
  isLight: boolean;
}

export const tvThemes: Record<ThemeId, ThemePalette> = {
  blue: {
    id: "blue",
    name: "PS5 Midnight",
    subtitle: "Deep obsidian navy · electric blue",
    bg: "#070B14",
    card: "#0F1624",
    ink: "#F1F5FB",
    muted: "#9FB0C8",
    side: "#0A1120",
    sideText: "#C4D4EB",
    accent: "#0864F7",
    soft: "#182338",
    line: "#24344F",
    banner: "#15294A",
    backdropScrim: "#070B14D4",
    onAccent: "#FFFFFF",
    isLight: false,
  },
  oled: {
    id: "oled",
    name: "OLED Pitch Black",
    subtitle: "True black · platinum white",
    bg: "#000000",
    card: "#101216",
    ink: "#F5F7FA",
    muted: "#A7B4C2",
    side: "#090B0E",
    sideText: "#C7D1DC",
    accent: "#5799FF",
    soft: "#1A1E25",
    line: "#2D333D",
    banner: "#1D2C44",
    backdropScrim: "#000000DE",
    onAccent: "#06101F",
    isLight: false,
  },
  crimson: {
    id: "crimson",
    name: "Crimson Fury",
    subtitle: "Carbon black · bold crimson",
    bg: "#0E0A0C",
    card: "#181114",
    ink: "#F8F1F2",
    muted: "#C2A6AC",
    side: "#1A0B10",
    sideText: "#E8C4CC",
    accent: "#E52E4D",
    soft: "#28191F",
    line: "#3D252E",
    banner: "#3C1620",
    backdropScrim: "#0E0A0CD6",
    onAccent: "#FFFFFF",
    isLight: false,
  },
  gold: {
    id: "gold",
    name: "Platinum Gold",
    subtitle: "Warm slate · champagne gold",
    bg: "#100E0A",
    card: "#1A1610",
    ink: "#F9F5EB",
    muted: "#C8BC9F",
    side: "#18130B",
    sideText: "#E8D8B2",
    accent: "#D9A741",
    soft: "#282217",
    line: "#423622",
    banner: "#3B2E16",
    backdropScrim: "#100E0AD6",
    onAccent: "#141006",
    isLight: false,
  },
  cyber: {
    id: "cyber",
    name: "Cyber Neon",
    subtitle: "Midnight indigo · cyan & magenta",
    bg: "#090817",
    card: "#121028",
    ink: "#F2F0FF",
    muted: "#ABA6D6",
    side: "#120B2A",
    sideText: "#D6CEF8",
    accent: "#00D4FF",
    accent2: "#FF3B9A",
    soft: "#1E1A3D",
    line: "#322B63",
    banner: "#2B1445",
    backdropScrim: "#090817D6",
    onAccent: "#05131B",
    isLight: false,
  },
  nordic: {
    id: "nordic",
    name: "Nordic Ice",
    subtitle: "Arctic slate · glacier teal",
    bg: "#0B1419",
    card: "#122027",
    ink: "#EEF7FA",
    muted: "#9EC0CC",
    side: "#0E1B22",
    sideText: "#C3E0E9",
    accent: "#4FC3D9",
    soft: "#1B2F39",
    line: "#2B4654",
    banner: "#183944",
    backdropScrim: "#0B1419D6",
    onAccent: "#06151A",
    isLight: false,
  },
  emerald: {
    id: "emerald",
    name: "Emerald Tactical",
    subtitle: "Carbon green · vivid emerald",
    bg: "#08110D",
    card: "#0F1D16",
    ink: "#ECF7F1",
    muted: "#98BBA8",
    side: "#0B1912",
    sideText: "#BEE0CD",
    accent: "#18C97A",
    soft: "#172B21",
    line: "#264536",
    banner: "#133A28",
    backdropScrim: "#08110DD6",
    onAccent: "#04160E",
    isLight: false,
  },
  sakura: {
    id: "sakura",
    name: "Sakura Dusk",
    subtitle: "Plum charcoal · coral rose",
    bg: "#140D13",
    card: "#20151E",
    ink: "#FAF1F6",
    muted: "#CBB0C1",
    side: "#1B0F1A",
    sideText: "#E8CADB",
    accent: "#F4728A",
    accent2: "#F2A65A",
    soft: "#2E1F2C",
    line: "#493044",
    banner: "#422130",
    backdropScrim: "#140D13D6",
    onAccent: "#190910",
    isLight: false,
  },
  ps2: {
    id: "ps2",
    name: "PS2 Cosmos",
    subtitle: "Cobalt space · heritage blue",
    bg: "#060A1E",
    card: "#0D1538",
    ink: "#EEF2FF",
    muted: "#9EB0E0",
    side: "#081030",
    sideText: "#C4D2FF",
    accent: "#4A7CFF",
    soft: "#162254",
    line: "#25377A",
    banner: "#1B2B6B",
    backdropScrim: "#060A1ED6",
    onAccent: "#FFFFFF",
    isLight: false,
  },
  frost: {
    id: "frost",
    name: "Trofy Frost",
    subtitle: "Balanced light · classic TV",
    bg: "#F4F6F8",
    card: "#FFFFFF",
    ink: "#111923",
    muted: "#596573",
    side: "#112236",
    sideText: "#B7C9DD",
    accent: "#0864F7",
    soft: "#E9EFF5",
    line: "#D9E0E8",
    banner: "#DCEAFE",
    backdropScrim: "#F4F6F8E2",
    onAccent: "#FFFFFF",
    isLight: true,
  },
};

export const themeList: ThemePalette[] = themeIds.map((id) => tvThemes[id]);

export function normalizeThemeId(value: unknown): ThemeId {
  if (typeof value === "string" && (themeIds as readonly string[]).includes(value)) {
    return value as ThemeId;
  }
  return "blue";
}
