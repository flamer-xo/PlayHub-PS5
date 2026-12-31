import test from "node:test";
import assert from "node:assert/strict";
import { games, trophiesFor, summary, searchGames, complete, gameHours, trophyCount, percent, playedDate } from "../trofy/model.ts";
test("earned counts, rarity tiers and platinum agree for every demo game", () => {
  for (const game of games) {
    const trophies = trophiesFor(game);
    assert.equal(trophies.length, game.total);
    assert.equal(trophies.filter((t) => t.earned).length, game.earned);
    assert.equal(
      trophies.find((t) => t.tier === "platinum")?.earned,
      game.earned === game.total,
    );
    assert.equal(new Set(trophies.map((t) => t.id)).size, game.total);
  }
  const s = summary();
  assert.equal(
    s.trophies,
    games.reduce((sum, g) => sum + g.earned, 0),
  );
  assert.equal(
    Object.values(s.tiers).reduce((a, b) => a + b, 0),
    s.trophies,
  );
});
test("empty collections stay empty instead of synthesizing statistics", () => {
  assert.deepEqual(summary([]), {
    games: 0,
    minutes: 0,
    trophies: 0,
    tiers: { platinum: 0, gold: 0, silver: 0, bronze: 0 },
  });
});
test("search accepts accents and completion filter excludes incomplete records", () => {
  assert.equal(searchGames("ragnarok")[0].id, "gow");
  assert.equal(searchGames("RAGNARÖK")[0].id, "gow");
  assert.deepEqual(
    searchGames("", true).map((g) => g.id),
    ["spider"],
  );
});
test("missing native information never becomes a platinum or measured zero", () => {
  const game = { ...games[0], total: 0, earned: 0, timeKnown: false, trophiesKnown: false };
  assert.equal(complete(game), false);
  assert.equal(gameHours(game), "—");
  assert.equal(trophyCount(game), "—");
  assert.equal(percent(game), 0);
  assert.equal(complete({ ...game, total: 1, earned: 1 }), false);
});
test("native dates fit the timeline and preserve their declared UTC clock", () => {
  assert.equal(playedDate("2026-10-16T09:31:50.00Z", true), "16/10");
  assert.equal(playedDate("2026-10-16T09:31:50.00Z"), "16/10/2026 · 09:31 UTC");
  assert.equal(playedDate("2026-02-29T09:31:50Z"), "Data indisponível");
  assert.equal(playedDate("2024-02-29T09:31:50Z",true), "29/02");
  assert.equal(playedDate("2026-10-16T25:31:50Z"), "Data indisponível");
  assert.equal(playedDate("Hoje"), "Hoje");
});
test("formatPlaytime supports Days & Months human mode and Exact mode cleanly", async () => {
  const { formatPlaytime } = await import("../trofy/ui-config.ts");
  assert.equal(formatPlaytime(0, "human"), "0 hours");
  assert.equal(formatPlaytime(20, "human"), "< 1 hour");
  assert.equal(formatPlaytime(60, "human"), "about 1 hour");
  assert.equal(formatPlaytime(17 * 60, "human"), "about 17 hours");
  assert.equal(formatPlaytime(35 * 60, "human"), "1 day (35 hours)");
  assert.equal(formatPlaytime(188 * 60, "human"), "8 days (188 hours)");
  assert.equal(formatPlaytime(352 * 60, "human"), "15 days (352 hours)");
  assert.equal(formatPlaytime(744 * 60, "human"), "about 1 month (744 hours)");
  assert.equal(formatPlaytime(1500 * 60, "human"), "about 2 months (1,500 hours)");
  assert.equal(formatPlaytime(8760 * 60, "human"), "about 1 year (8,760 hours)");
  assert.equal(formatPlaytime(351 * 60 + 59, "exact"), "351 h 59 min");
  assert.equal(formatPlaytime(50 * 60 + 37, "exact"), "50 h 37 min");
  assert.equal(formatPlaytime(45, "exact"), "45 min");
});
test("isVideoMemory unifies photo/video classification across kind, format, and case-insensitive extensions", async () => {
  const { isVideoMemory } = await import("../trofy/model.ts");
  assert.equal(isVideoMemory({ id: "video/NPXS40087/PPSA00001/001/clip.mp4", kind: "video" }), true);
  assert.equal(isVideoMemory({ id: "video/_QkVidEdt/ASTRO BOT/Trophy Clip.MP4", kind: "image" }), true);
  assert.equal(isVideoMemory({ id: "video/NPXS40087/PPSA00001/001/clip.WEBM", kind: "image" }), true);
  assert.equal(isVideoMemory({ id: "video/custom/clip.bin", kind: "image", format: "MP4" }), true);
  assert.equal(isVideoMemory({ id: "video/custom/clip.mkv", kind: "image" }), true);
  assert.equal(isVideoMemory({ id: "photo/NPXS40087/PPSA00001/001/shot.jxr", kind: "image", format: "jxr" }), false);
  assert.equal(isVideoMemory({ id: "photo/NPXS40087/PPSA00001/001/shot.PNG", kind: "image", format: "png" }), false);
  assert.equal(isVideoMemory({ id: "photo/NPXS40087/PPSA00001/001/shot.jpg", kind: "image" }), false);
});
