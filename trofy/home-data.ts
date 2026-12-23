import type { Game, Memory, Trophy } from "./model";
import { hours, percent, playedDate } from "./model.ts";
import type { PlaytimeFormat } from "./ui-config.ts";
import type { Snapshot } from "./startup";

// Rank only known earned medals. The source has no reliable earned timestamp.
export function highlightedTrophy(s: Snapshot): Trophy | undefined {
 const rank={platinum:4,gold:3,silver:2,bronze:1};
 const earned=s.trophies.filter(t=>t.earned&&t.stateKnown!==false);
 const latest=earned.filter(t=>t.gameId===s.games[0]?.id);
 return (latest.length?latest:earned).reduce<Trophy|undefined>((best,t)=>!best||rank[t.tier]>rank[best.tier]?t:best,undefined);
}

export function homeMemories(...groups: Memory[][]): Memory[] {
  return recentMemories(3, ...groups);
}
export function recentMemories(limit: number, ...groups: Memory[][]): Memory[] {
  const unique = new Map<string, Memory>();
  for (const rows of groups) for (const row of rows) {
    if (!unique.has(row.id)) unique.set(row.id, row);
  }
  // The native lite runtime supplies Date.now(), but no Date.parse/Date
  // objects. Valid UTC timestamps sort as fixed-width text. Normalize the
  // fraction so .1Z, .100Z and an absent fraction have correct ordering.
  const time = (m: Memory) => {
    const match = /^\d{4}-\d{2}-\d{2}T\d{2}:\d{2}:\d{2}(?:\.(\d{1,9}))?Z$/.exec(m.date);
    return match && playedDate(m.date) !== "Data indisponível"
      ? `${m.date.slice(0, 19)}.${(match[1] ?? "").padEnd(9, "0")}` : "";
  };
  return [...unique.values()].sort((a, b) => {
    const at = time(a), bt = time(b);
    return at === bt ? 0 : at > bt ? -1 : 1;
  }).slice(0, Math.max(0, Math.min(12, Math.floor(limit))));
}

export function platinumGameIds(s: Snapshot): Set<string> {
  const ids = new Set<string>();
  for (const t of s.trophies) {
    if (t.tier === "platinum" && t.earned && t.stateKnown !== false) ids.add(t.gameId);
  }
  for (const g of s.games) {
    if (g.platinum === true) ids.add(g.id);
  }
  return ids;
}

export function spotlightGames(s: Snapshot, limit = 4): { mode: "platinum" | "closest"; games: Game[] } {
  const platIds = platinumGameIds(s);
  const platinums = s.games.filter(g => platIds.has(g.id) && !g.trophyDuplicate);
  if (platinums.length > 0) return { mode: "platinum", games: platinums.slice(0, limit) };
  const closest = s.games
    .filter(g => !g.trophyDuplicate && g.total > 0 && g.earned < g.total)
    .sort((a, b) => percent(b) - percent(a) || b.earned - a.earned);
  if (closest.length > 0) return { mode: "closest", games: closest.slice(0, limit) };
  return { mode: "closest", games: s.games.slice(0, limit) };
}

export function collectionMetrics(s: Snapshot, playtimeFormat: PlaytimeFormat = "exact") {
  const available = s.mode !== "unavailable";
  const timeKnown = s.mode === "demo" || s.games.some((g) => g.timeKnown === true);
  const trophiesKnown = s.mode === "demo" || s.games.some((g) => g.total > 0 || g.trophiesKnown === true);
  const duplicateIds = new Set(s.games.filter(g => g.trophyDuplicate).map(g => g.id));
  const platinums = new Set(s.trophies.filter(t => !duplicateIds.has(t.gameId) && t.earned && t.stateKnown !== false && t.tier === "platinum").map(t => t.id)).size;
  const platinumKnown = platinums > 0 || (trophiesKnown && !s.detailsDeferred && !s.games.some(g => g.detailLoaded === false));
  const totalMin = s.games.reduce((n, g) => n + (g.timeKnown === false ? 0 : g.minutes), 0);
  return [
    { icon: "game", value: available ? String(s.games.length) : "—", label: "jogos" },
    { icon: "clock", value: available && timeKnown ? hours(totalMin, playtimeFormat) : "—", label: "jogadas" },
    { icon: "trophy", value: available && trophiesKnown ? String(s.games.reduce((n, g) => n + (g.trophyDuplicate ? 0 : g.earned), 0)) : "—", label: "troféus" },
    { icon: "trophy", value: available && platinumKnown ? String(platinums) : "—", label: "platinas" },
  ];
}
