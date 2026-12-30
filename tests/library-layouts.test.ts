import test from "node:test";
import assert from "node:assert/strict";
import { normalizePreferences } from "../trofy/preferences.ts";
import { libraryLayoutIds, libraryLayouts, normalizeLibraryLayout, getLibraryLayout } from "../trofy/ui-config.ts";
import { computeLibraryWindow, resolveLibraryMove } from "../trofy/library-layout-math.ts";

test("all 11 library layouts are registered with classic_grid as default", () => {
  assert.equal(libraryLayoutIds.length, 11);
  assert.equal(libraryLayouts.length, 11);
  assert.equal(libraryLayoutIds[0], "classic_grid");
  assert.equal(normalizeLibraryLayout(undefined), "classic_grid");
  assert.equal(normalizeLibraryLayout("invalid_layout"), "classic_grid");
  for (const id of libraryLayoutIds) {
    assert.equal(normalizeLibraryLayout(id), id);
    const prefs = normalizePreferences({ libraryLayout: id });
    assert.equal(prefs.libraryLayout, id);
    const cfg = getLibraryLayout(id);
    assert.equal(cfg.id, id);
    assert.ok(cfg.visibleCount >= 4 && cfg.visibleCount <= 18);
    assert.ok(cfg.pageStride >= 4 && cfg.pageStride <= 18);
  }
});

test("windowing and navigation handle 0, 1, 34, and 500 games cleanly across all 11 layouts", () => {
  for (const id of libraryLayoutIds) {
    for (const invalid of [NaN, Infinity, -Infinity, -1, 0.7, 9e15]) {
      const window = computeLibraryWindow(id, invalid, 34);
      assert.ok(Number.isInteger(window.start) && window.start >= 0 && window.end <= 34);
      const next = resolveLibraryMove(id, invalid, 34, "right");
      assert.ok(next !== null && Number.isInteger(next) && next >= 0 && next < 34);
    }
    assert.equal(resolveLibraryMove(id, 1, NaN, "down"), null);
    assert.deepEqual(computeLibraryWindow(id, 1, Infinity), { start: 0, end: 0, count: 0 });
    // 0 games
    const empty = computeLibraryWindow(id, 0, 0);
    assert.deepEqual(empty, { start: 0, end: 0, count: 0 });
    assert.equal(resolveLibraryMove(id, 0, 0, "right"), null);
    assert.equal(resolveLibraryMove(id, 0, 0, "r2"), null);

    // 1 game
    const single = computeLibraryWindow(id, 0, 1);
    assert.deepEqual(single, { start: 0, end: 1, count: 1 });
    assert.equal(resolveLibraryMove(id, 0, 1, "right"), 0);
    assert.equal(resolveLibraryMove(id, 0, 1, "left"), 0);
    assert.equal(resolveLibraryMove(id, 0, 1, "r2"), 0);
    assert.equal(resolveLibraryMove(id, 0, 1, "l2"), 0);

    // 34 games & 500 games (catalog500)
    for (const total of [34, 500]) {
      const cfg = getLibraryLayout(id);
      const w0 = computeLibraryWindow(id, 0, total);
      assert.ok(w0.start === 0 && w0.count <= cfg.visibleCount && w0.count > 0);
      const wMid = computeLibraryWindow(id, Math.floor(total / 2), total);
      assert.ok(wMid.start >= 0 && wMid.end <= total && wMid.count <= cfg.visibleCount);
      assert.ok(Math.floor(total / 2) >= wMid.start && Math.floor(total / 2) < wMid.end);
      const wEnd = computeLibraryWindow(id, total - 1, total);
      assert.ok(wEnd.end === total && wEnd.count <= cfg.visibleCount);

      // L2/R2 jumps are strictly bounded
      const r2 = resolveLibraryMove(id, 0, total, "r2");
      assert.equal(r2, cfg.pageStride);
      const l2 = resolveLibraryMove(id, r2!, total, "l2");
      assert.equal(l2, 0);
      assert.equal(resolveLibraryMove(id, total - 1, total, "r2"), total - 1);
      assert.equal(resolveLibraryMove(id, 0, total, "l2"), 0);
    }
  }
});

test("horizontal, vertical, bento, and grid D-pad math stays deterministic", () => {
  // Horizontal rail / cover flow
  for (const id of ["ps5_horizon", "switch_rail", "cover_flow"] as const) {
    assert.equal(resolveLibraryMove(id, 0, 10, "right"), 1);
    assert.equal(resolveLibraryMove(id, 1, 10, "left"), 0);
    assert.equal(resolveLibraryMove(id, 0, 10, "up"), null);
  }
  // Vertical split showcase
  assert.equal(resolveLibraryMove("split_hero", 0, 10, "down"), 1);
  assert.equal(resolveLibraryMove("split_hero", 1, 10, "up"), 0);
  assert.equal(resolveLibraryMove("split_hero", 0, 10, "up"), null);
  // Xbox Bento Mosaic: hero (0) <-> companions (1..6) <-> next page (7)
  assert.equal(resolveLibraryMove("xbox_bento", 0, 14, "right"), 1);
  assert.equal(resolveLibraryMove("xbox_bento", 1, 14, "left"), 0);
  assert.equal(resolveLibraryMove("xbox_bento", 1, 14, "down"), 4);
  assert.equal(resolveLibraryMove("xbox_bento", 4, 14, "up"), 1);
  assert.equal(resolveLibraryMove("xbox_bento", 4, 14, "left"), 0);
  assert.equal(resolveLibraryMove("xbox_bento", 3, 14, "right"), 7);
  assert.equal(resolveLibraryMove("xbox_bento", 7, 14, "left"), 0);
  // Grids: exact column strides
  assert.equal(resolveLibraryMove("steam_poster", 0, 20, "down"), 5);
  assert.equal(resolveLibraryMove("cinematic_wide", 0, 20, "down"), 3);
  assert.equal(resolveLibraryMove("art_wall", 0, 20, "down"), 5);
  assert.equal(resolveLibraryMove("monolith_cases", 0, 20, "down"), 4);
  assert.equal(resolveLibraryMove("compact_vault", 0, 34, "down"), 6);
  assert.equal(resolveLibraryMove("compact_vault", 0, 34, "up"), null);
});
