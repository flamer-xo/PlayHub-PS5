import atlas from "../../../docs/images/atlas-das-nuvens.png";
import dunes from "../../../docs/images/dunas-de-ambar.png";
import tides from "../../../docs/images/mare-lunar.png";
import atlasPreview from "./atlas-preview.webp";
import dunesPreview from "./dunas-preview.webp";
import tidesPreview from "./mare-preview.webp";
import clip from "./mare-lunar-demo.mp4";
import type { Trophy } from "../../../trofy/model";

export { default as atlasHero } from "./atlas-hero.webp";

export interface Game {
  id: string;
  title: string;
  titleEditable?: boolean;
  genre: string;
  platform?: string;
  lastPlayed?: string;
  description: string;
  art: string;
  hours: number;
  timeKnown?: boolean;
  trophiesKnown?: boolean;
  earned: number;
  total: number;
  platinum?: boolean;
  custom?: boolean;
  order?: number;
  hasBackground?: boolean;
  background?: string;
  systemMinutes?: number;
  playtimeOverridden?: boolean;
  linked_npwr?: string;
  linkedCaptureTitleId?: string;
  hasTrophies?: boolean;
  trophyDuplicate?: boolean;
  unknownTrophies?: number;
  hiddenCount?: number;
  trophyCounts?: { platinum: number; gold: number; silver: number; bronze: number };
}

export interface Capture {
  id: string;
  gameId: string;
  title: string;
  kind: "photo" | "video";
  format?: string;
  hdr?: boolean;
  preview: string;
  source: string;
  downloadSource?: string;
  fileName: string;
  date: string;
  duration?: string;
  trophyIds?: readonly string[];
}

export type WebTrophy = Trophy & { earnedAt?: string; hidden?: boolean };

export const games: Game[] = [
  { id: "atlas", title: "Atlas das Nuvens", genre: "Aventura", description: "Trace novas rotas por um arquipélago suspenso entre nuvens e observatórios esquecidos.", art: atlasPreview, hours: 28, earned: 18, total: 36 },
  { id: "dunas", title: "Dunas de Âmbar", genre: "Exploração", description: "Atravesse as dunas em uma embarcação solar e encontre cidades escondidas entre arcos de arenito.", art: dunesPreview, hours: 18, earned: 12, total: 28 },
  { id: "mare", title: "Maré Lunar", genre: "Aventura", description: "Siga as luzes dos faróis pela costa e descubra os segredos que a maré deixa para trás.", art: tidesPreview, hours: 37, earned: 42, total: 42, platinum: true },
];

export const captures: Capture[] = [
  { id: "acima", gameId: "atlas", title: "Acima das nuvens", kind: "photo", preview: atlasPreview, source: atlas, fileName: "atlas-acima-das-nuvens.png", date: "31 out. 2026" },
  { id: "farol", gameId: "mare", title: "O farol da costa", kind: "video", preview: tidesPreview, source: clip, fileName: "mare-lunar-clipe-demo.mp4", date: "30 out. 2026", duration: "0:05", trophyIds: ["mare-farol"] },
  { id: "travessia", gameId: "dunas", title: "Travessia das dunas até o último arco de arenito ao pôr do sol", kind: "photo", preview: dunesPreview, source: dunes, fileName: "dunas-travessia.png", date: "29 out. 2026" },
  { id: "luzes", gameId: "mare", title: "Luzes da costa", kind: "photo", preview: tidesPreview, source: tides, fileName: "mare-lunar-luzes-da-costa.png", date: "28 out. 2026" },
];
