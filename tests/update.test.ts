import test from "node:test";
import assert from "node:assert/strict";
import { normalizePreferences } from "../trofy/preferences.ts";
import { emptyUpdateStatus, normalizeUpdateStatus, updateErrorMessageKey } from "../trofy/update.ts";
import { messages } from "../trofy/locales.ts";

test("update preferences persist auto-check and bounded dismissed version", () => {
  const defaults = normalizePreferences(null);
  assert.equal(defaults.updateAutoCheck, false);
  assert.equal(defaults.dismissedUpdateVersion, undefined);

  const saved = normalizePreferences({ updateAutoCheck: true, dismissedUpdateVersion: "0.3.46" });
  assert.equal(saved.updateAutoCheck, true);
  assert.equal(saved.dismissedUpdateVersion, "0.3.46");

  for (const bad of ["../0.3.46", "0.3.46-beta", "latest", 123, "v0.3.46"]) {
    assert.equal(normalizePreferences({ dismissedUpdateVersion: bad }).dismissedUpdateVersion, undefined);
  }
});

test("update status normalization sanitizes notes, bounds and partial patches", () => {
  const base = emptyUpdateStatus();
  const next = normalizeUpdateStatus({
    currentVersion: "0.3.45",
    state: "ready",
    available: true,
    latestVersion: "0.3.46",
    size: 134217728,
    bytesLoaded: 134217728,
    bytesTotal: 134217728,
    stagedVersion: "0.3.46",
    notes: ["A", "B", "C", "D", "E", 42],
    installKind: "exfat",
    targetName: "Trofy.exfat",
    targetCount: 1,
    writable: true,
    freeBytes: 500_000_000,
  }, base);

  assert.equal(next.state, "ready");
  assert.equal(next.available, true);
  assert.equal(next.latestVersion, "0.3.46");
  assert.deepEqual(next.notes, ["A", "B", "C", "D"]);
  assert.equal(next.installKind, "exfat");

  const unknownState = normalizeUpdateStatus({ state: "unknown", installKind: "usb" }, next);
  assert.equal(unknownState.state, "idle");
  assert.equal(unknownState.installKind, "external");
});

test("every mapped updater error key exists in UI localization catalog", () => {
  const catalogKeys = new Set(messages.map(row => row[0]));
  const codes = [
    "UPDATE:CANCELED",
    "UPDATE:DISK_FULL",
    "UPDATE:UNSUPPORTED_INSTALL",
    "UPDATE:INTERRUPTED",
    "UPDATE:SHA256_MISMATCH",
    "UPDATE:SIZE_MISMATCH",
    "UPDATE:INVALID_EXFAT",
    "UPDATE:STAGE_VERIFY_FAILED",
    "UPDATE:MANIFEST_URL",
    "NET:CONNECT",
    "UPDATER:CONNECT",
    "DISK:REPLACE_FAILED",
  ];
  for (const code of codes) {
    const key = updateErrorMessageKey(code);
    assert.equal(catalogKeys.has(key), true, `Missing catalog entry for ${code}: ${key}`);
  }
});
