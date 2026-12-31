import { formatPlaytime, type PlaytimeFormat } from "./ui-config.ts";
export { formatPlaytime, type PlaytimeFormat };
export type Tier = "platinum" | "gold" | "silver" | "bronze";
export interface Game {
  id: string;
  title: string;
  platform: "PS5" | "PS4";
  minutes: number;
  earned: number;
  total: number;
  lastPlayed: string;
  genre: string;
  description: string;
  timeKnown?: boolean;
  trophiesKnown?: boolean;
  unknownTrophies?: number;
  cover?: string;
  detailLoaded?: boolean;
  historical?: boolean;
  historyRetained?: boolean;
  custom?: boolean;
  order?: number;
  hasBackground?: boolean;
  systemMinutes?: number;
  playtimeOverridden?: boolean;
  hasTrophies?: boolean;
  trophyDuplicate?: boolean;
  platinum?: boolean;
  hiddenCount?: number;
  trophyCounts?: { platinum: number; gold: number; silver: number; bronze: number };
  linkedCaptureTitleId?: string;
}
export interface Trophy {
  id: string;
  gameId: string;
  title: string;
  description: string;
  tier: Tier;
  earned: boolean;
  stateKnown?: boolean;
  hidden?: boolean;
  icon?: string;
}
export interface Memory {
  id: string;
  gameId: string;
  title: string;
  date: string;
  kind: "image" | "video";
  format?: string;
  artKey?: string;
  trophyIds?: string[];
  durationMs?: number;
}
export function isVideoMemory(m: Pick<Memory, "kind" | "id" | "format">): boolean {
  if (m.kind === "video") return true;
  const fmt = typeof m.format === "string" ? m.format.toLowerCase() : "";
  if (fmt === "mp4" || fmt === "webm" || fmt === "mkv" || fmt === "mov") return true;
  const id = typeof m.id === "string" ? m.id.toLowerCase() : "";
  return id.endsWith(".mp4") || id.endsWith(".webm") || id.endsWith(".mkv") || id.endsWith(".mov");
}
export const games: Game[] = [
  {
    id: "gow",
    title: "God of War Ragnarök",
    platform: "PS5",
    minutes: 2880,
    earned: 28,
    total: 36,
    lastPlayed: "Hoje",
    genre: "Ação e aventura",
    description:
      "Uma jornada pelos Nove Reinos. Acompanhe seus marcos e guarde os momentos que fizeram parte dela.",
  },
  {
    id: "ghost",
    title: "Ghost of Tsushima",
    platform: "PS5",
    minutes: 3120,
    earned: 42,
    total: 52,
    lastPlayed: "Ontem",
    genre: "Ação e aventura",
    description:
      "Cada caminho pela ilha conta uma história. Reúna a exploração, suas conquistas e as paisagens que ficaram.",
  },
  {
    id: "spider",
    title: "Marvel’s Spider-Man 2",
    platform: "PS5",
    minutes: 1920,
    earned: 42,
    total: 42,
    lastPlayed: "10 out.",
    genre: "Ação e aventura",
    description:
      "Uma cidade inteira de histórias. Sua coleção de conquistas está completa nesta demonstração.",
  },
  {
    id: "elden",
    title: "Elden Ring",
    platform: "PS5",
    minutes: 6180,
    earned: 24,
    total: 42,
    lastPlayed: "8 out.",
    genre: "RPG de ação",
    description:
      "Das primeiras descobertas aos grandes desafios, cada marco faz parte do seu caminho pelas Terras Intermédias.",
  },
  {
    id: "horizon",
    title: "Horizon Forbidden West",
    platform: "PS5",
    minutes: 2220,
    earned: 19,
    total: 59,
    lastPlayed: "5 out.",
    genre: "RPG de ação",
    description:
      "Novos horizontes, encontros e descobertas. Um registro pessoal das suas aventuras.",
  },
];
const names = [
  "A jornada completa",
  "Primeiros passos",
  "Além do horizonte",
  "Um novo caminho",
  "O primeiro desafio",
  "Explorador",
  "Encontro memorável",
  "Sem olhar para trás",
  "Novas histórias",
  "O próximo capítulo",
  "Uma longa jornada",
  "Colecionador",
  "Mundo afora",
  "Uma boa companhia",
  "Desafio superado",
  "Passo a passo",
  "Talento em ação",
  "De volta à aventura",
  "Um lugar especial",
  "O caminho adiante",
];
export function trophiesFor(game: Game): Trophy[] {
  return Array.from({ length: game.total }, (_, i) => ({
    id: `${game.id}-${i}`,
    gameId: game.id,
    title: names[i] ?? `Marco da jornada ${i + 1}`,
    description: "Conquista ilustrativa para explorar a interface do Play Hub.",
    tier: i === 0 ? "platinum" : i < 4 ? "gold" : i < 13 ? "silver" : "bronze",
    earned: i === 0 ? game.earned === game.total : i <= game.earned,
  }));
}
export const allTrophies = games.flatMap(trophiesFor);
export const memories: Memory[] = [
  {
    id: "m1",
    gameId: "ghost",
    title: "Entre caminhos e paisagens",
    date: "11 out. 2026",
    kind: "image",
    artKey: "ghost_memory",
  },
  {
    id: "m2",
    gameId: "gow",
    title: "Pelos Nove Reinos",
    date: "12 out. 2026",
    kind: "image",
    artKey: "gow_memory",
  },
  {
    id: "m3",
    gameId: "elden",
    title: "Uma nova descoberta",
    date: "8 out. 2026",
    kind: "image",
    artKey: "elden_memory",
  },
  {
    id: "m4",
    gameId: "horizon",
    title: "Um horizonte para lembrar",
    date: "5 out. 2026",
    kind: "image",
    artKey: "horizon_memory",
  },
];
export const sessions = [
  { gameId: "gow", label: "Hoje", date: "12 out. 2026", minutes: 102 },
  { gameId: "ghost", label: "Ontem", date: "11 out. 2026", minutes: 88 },
  { gameId: "spider", label: "10 out.", date: "10 out. 2026", minutes: 65 },
  { gameId: "elden", label: "8 out.", date: "8 out. 2026", minutes: 125 },
];
export function summary(list: Game[] = games) {
  const items = list.flatMap(trophiesFor).filter((t) => t.earned);
  return {
    games: list.length,
    minutes: list.reduce((a, g) => a + g.minutes, 0),
    trophies: items.length,
    tiers: {
      platinum: items.filter((t) => t.tier === "platinum").length,
      gold: items.filter((t) => t.tier === "gold").length,
      silver: items.filter((t) => t.tier === "silver").length,
      bronze: items.filter((t) => t.tier === "bronze").length,
    },
  };
}
export function percent(g: Game) {
  return g.total > 0 ? Math.round((g.earned / g.total) * 100) : 0;
}
export function complete(g: Game) { return g.total > 0 && g.trophiesKnown !== false && g.earned === g.total; }
export function gameHours(g: Game, format: PlaytimeFormat = "human") { return g.timeKnown === false ? "—" : formatPlaytime(g.minutes, format); }
export function trophyCount(g: Game) { return g.total > 0 ? `${g.earned} / ${g.total}${g.trophiesKnown === false ? " · parcial" : ""}` : "—"; }
export function hours(n: number, format: PlaytimeFormat = "exact") {
  return formatPlaytime(n, format);
}
// Native timestamps remain unchanged for ordering. Format only at display time;
// do not depend on Intl/locale data that may be absent in the console runtime.
export function playedDate(value: string, compact = false) {
  if (!value || value === "Indisponível" || value === "Unavailable") return "Data indisponível";
  const match = /^(\d{4})-(\d{2})-(\d{2})T(\d{2}):(\d{2}):(\d{2})(?:\.\d{1,9})?Z$/.exec(value);
  if (!match) return /^\d{4}-/.test(value) ? "Data indisponível" : value;
  const [, year, month, day, hour, minute, second] = match;
  const y=Number(year), m=Number(month), d=Number(day);
  const leap=y%4===0&&(y%100!==0||y%400===0);
  const days=[31,leap?29:28,31,30,31,30,31,31,30,31,30,31];
  if(m<1||m>12||d<1||d>days[m-1]||Number(hour)>23||Number(minute)>59||Number(second)>59) return "Data indisponível";
  if(compact)return `${day}/${month}`;
  return `${day}/${month}/${year} · ${hour}:${minute} UTC`;
}
export function normalized(s: string) {
  return s
    .normalize("NFD")
    .replace(/[\u0300-\u036f]/g, "")
    .toLowerCase();
}
export function searchGames(query: string, onlyComplete = false) {
  return games.filter(
    (g) =>
      (!onlyComplete || g.earned === g.total) &&
      normalized(g.title).includes(normalized(query)),
  );
}
