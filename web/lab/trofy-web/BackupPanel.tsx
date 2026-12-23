import { useState, type ChangeEvent } from "react";
import { observedFetch } from "./diagnostics";
import { getThemePalette, themeList, type ThemeId, type ThemeMode } from "../../../trofy/themes";
import {
  uiLayouts,
  type CardShape,
  type CoverStatsMode,
  type PlaytimeFormat,
  type UiLayoutId,
} from "../../../trofy/ui-config";

interface ImportSummary {
  ok?: boolean;
  mode?: string;
  addedGames?: number;
  addedOverrides?: number;
  restoredFiles?: number;
  skippedFiles?: number;
  snapshotSaved?: boolean;
  error?: string;
}

function CssLayoutWireframe({ id }: { id: UiLayoutId }) {
  return (
    <span className={`wf-box wf-${id}`} aria-hidden="true">
      {id === "classic" && <><i className="wf-hero" /><i className="wf-top" /><i className="wf-mid" /><i className="wf-side" /><i className="wf-bot" /></>}
      {id === "horizon" && <><i className="wf-r1" /><i className="wf-r2 wf-hi" /><i className="wf-r3" /><i className="wf-r4" /><i className="wf-r5" /><i className="wf-bar" /></>}
      {id === "switch" && <><i className="wf-s1 wf-hi" /><i className="wf-s2" /><i className="wf-s3" /><i className="wf-s4" /></>}
      {id === "steamdeck" && <><i className="wf-rib wf-hi" /><i className="wf-g5" /></>}
      {id === "xmb_split" && <><i className="wf-xlist" /><i className="wf-xpanel" /></>}
      {id === "bento" && <><i className="wf-bh wf-hi" /><i className="wf-bs1" /><i className="wf-bs2" /><i className="wf-g5b" /></>}
      {id === "cinema" && <><i className="wf-cb wf-hi" /><i className="wf-c3" /></>}
      {id === "trophy_hunter" && <><i className="wf-th wf-hi" /><i className="wf-tc" /><i className="wf-t4" /></>}
      {id === "collectors_wall" && <><i className="wf-wgrid" /><i className="wf-whud" /></>}
      {id === "compact_list" && <><i className="wf-rows" /></>}
    </span>
  );
}

export function BackupPanel({
  live,
  themeId,
  themeMode,
  onSelectTheme,
  onSelectThemeMode,
  uiLayout,
  onSelectUiLayout,
  playtimeFormat,
  onSelectPlaytimeFormat,
  cardShape,
  onSelectCardShape,
  coverStatsMode,
  onSelectCoverStatsMode,
  includeAllProfiles,
  onToggleAllProfiles,
  onCatalogRefresh,
}: {
  live: boolean;
  themeId: ThemeId;
  themeMode: ThemeMode;
  onSelectTheme: (id: ThemeId) => void;
  onSelectThemeMode: (mode: ThemeMode) => void;
  uiLayout: UiLayoutId;
  onSelectUiLayout: (id: UiLayoutId) => void;
  playtimeFormat: PlaytimeFormat;
  onSelectPlaytimeFormat: (fmt: PlaytimeFormat) => void;
  cardShape: CardShape;
  onSelectCardShape: (shape: CardShape) => void;
  coverStatsMode: CoverStatsMode;
  onSelectCoverStatsMode: (mode: CoverStatsMode) => void;
  includeAllProfiles: boolean;
  onToggleAllProfiles: (next: boolean) => void;
  onCatalogRefresh?: () => void;
}) {
  const [busy, setBusy] = useState(false);
  const [mode, setMode] = useState<"merge" | "replace">("merge");
  const [file, setFile] = useState<File | null>(null);
  const [status, setStatus] = useState("");
  const [error, setError] = useState("");

  async function handleExport() {
    if (!live || busy) return;
    setBusy(true);
    setError("");
    setStatus("");
    try {
      const res = await observedFetch("/api/backup/export", { cache: "no-store" }, "backup-export");
      if (!res.ok) throw new Error(`HTTP ${res.status}`);
      const blob = await res.blob();
      const dateStr = new Date().toISOString().slice(0, 10);
      const url = URL.createObjectURL(blob);
      const a = document.createElement("a");
      a.href = url;
      a.download = `trofy-backup-${dateStr}.tbak`;
      document.body.appendChild(a);
      a.click();
      a.remove();
      window.setTimeout(() => URL.revokeObjectURL(url), 1500);
      setStatus(`Exported backup (${(blob.size / 1024).toFixed(1)} KiB).`);
    } catch {
      setError("Could not export backup from the PS5.");
    } finally {
      setBusy(false);
    }
  }

  function pickFile(e: ChangeEvent<HTMLInputElement>) {
    const f = e.target.files?.[0] ?? null;
    if (f && f.size > 64 * 1024 * 1024) {
      setError("Backup file exceeds 64 MiB limit.");
      e.target.value = "";
      return;
    }
    setError("");
    setFile(f);
  }

  async function handleImport() {
    if (!live || busy || !file) return;
    if (mode === "replace" && !window.confirm("Full Replace will overwrite /data/trofy/ with this backup (a rolling safety snapshot is saved first). Continue?")) {
      return;
    }
    setBusy(true);
    setError("");
    setStatus("");
    try {
      const res = await observedFetch(`/api/backup/import?mode=${mode}`, {
        method: "POST",
        headers: { "Content-Type": "application/octet-stream" },
        body: file,
      }, "backup-import");
      const data: ImportSummary = await res.json().catch(() => ({}));
      if (!res.ok) throw new Error(data.error || `HTTP ${res.status}`);
      setStatus(
        `Restore (${data.mode || mode}) complete: +${data.addedGames ?? 0} custom game(s), +${data.addedOverrides ?? 0} playtime override(s), ${data.restoredFiles ?? 0} file(s) restored, ${data.skippedFiles ?? 0} skipped. Safety snapshot saved.`,
      );
      setFile(null);
      onCatalogRefresh?.();
    } catch (err) {
      setError(err instanceof Error ? err.message : "Backup restore failed.");
    } finally {
      setBusy(false);
    }
  }

  return (
    <section className="backup-panel" aria-label="Backup and Settings">
      <p className="eyebrow">Format-Proof Recovery · /data/trofy/</p>
      <h1>Backup &amp; Settings</h1>
      <p className="muted">
        Export or restore everything inside <code>/data/trofy/</code> in one integrity-checked <code>.tbak</code> bundle (custom games, covers, backgrounds, custom gallery, playtime overrides, PS4 trophy sync, Wrapped profile/avatar, and preferences).
      </p>

      {error && <p className="custom-error" role="alert">{error}</p>}
      {status && <p className="custom-ok" role="status">{status}</p>}

      <div className="backup-grid">
        <article className="wrapped-card">
          <h3>Export Full Backup</h3>
          <p className="muted">Downloads a single versioned, SHA-256 verified bundle containing all your custom data and themes.</p>
          <button type="button" className="primary" disabled={!live || busy} onClick={() => void handleExport()}>
            {busy ? "Working…" : "Export Backup (.tbak)"}
          </button>
          {!live && <small className="muted">Connect to your PS5 over Wi-Fi to export.</small>}
        </article>

        <article className="wrapped-card">
          <h3>Import &amp; Restore</h3>
          <label className="wrapped-file">
            <span>Select .tbak backup file (max 64 MiB)</span>
            <input type="file" accept=".tbak,application/octet-stream" disabled={!live || busy} onChange={pickFile} />
          </label>
          <div className="filters" role="group" aria-label="Restore mode">
            <button type="button" aria-pressed={mode === "merge"} onClick={() => setMode("merge")}>Merge</button>
            <button type="button" aria-pressed={mode === "replace"} onClick={() => setMode("replace")}>Full Replace</button>
          </div>
          <p className="muted">
            {mode === "merge"
              ? "Adds missing items without deleting existing data."
              : "Clean restore after a PS5 format (saves a rolling safety snapshot before overwriting)."}
          </p>
          <button type="button" className="primary" disabled={!live || busy || !file} onClick={() => void handleImport()}>
            {mode === "replace" ? "Restore Full Replace" : "Import & Merge"}
          </button>
        </article>
      </div>

      <article className="wrapped-card">
        <h3>Console Data Scope</h3>
        <label className="toggle-row">
          <input
            type="checkbox"
            checked={includeAllProfiles}
            onChange={e => onToggleAllProfiles(e.target.checked)}
          />
          <span>
            <strong>Include captures &amp; trophies from all local profiles</strong>
            <small className="muted">Default ON. Reads hidden captures under <code>/user/av_contents/</code> (including <code>_QkVidEdt</code>) and read-only PS4 <code>trophy_local.db</code> across local accounts.</small>
          </span>
        </label>
      </article>

      <article className="wrapped-card">
        <div className="theme-card-head">
          <h3>10 Gaming UI Layouts</h3>
          <small className="muted">Syncs live with PS5 TV Home &amp; Library</small>
        </div>
        <div className="layout-wireframe-grid" role="group" aria-label="UI Layout">
          {uiLayouts.map(l => (
            <button
              key={l.id}
              type="button"
              className="layout-wf-btn"
              aria-pressed={uiLayout === l.id}
              onClick={() => onSelectUiLayout(l.id)}
              title={l.subtitle}
            >
              <CssLayoutWireframe id={l.id} />
              <strong>{l.name}</strong>
              <small className="muted">{l.subtitle}</small>
            </button>
          ))}
        </div>
        <div className="polish-toggles">
          <div className="polish-row">
            <div>
              <strong>Playtime Format</strong>
              <small className="muted">Days &amp; Months drops minutes across TV, Web &amp; Wrapped.</small>
            </div>
            <div className="filters mode-toggle-group" role="group" aria-label="Playtime Format">
              <button type="button" aria-pressed={playtimeFormat === "human"} onClick={() => onSelectPlaytimeFormat("human")}>Days &amp; Months</button>
              <button type="button" aria-pressed={playtimeFormat === "exact"} onClick={() => onSelectPlaytimeFormat("exact")}>Exact</button>
            </div>
          </div>
          <div className="polish-row">
            <div>
              <strong>Card Shape</strong>
              <small className="muted">Rounded or sharp borders across cards, badges &amp; buttons.</small>
            </div>
            <div className="filters mode-toggle-group" role="group" aria-label="Card Shape">
              <button type="button" aria-pressed={cardShape === "rounded"} onClick={() => onSelectCardShape("rounded")}>Rounded</button>
              <button type="button" aria-pressed={cardShape === "sharp"} onClick={() => onSelectCardShape("sharp")}>Sharp</button>
            </div>
          </div>
          <div className="polish-row">
            <div>
              <strong>Library Tile Stats</strong>
              <small className="muted">Always show text &amp; bars, or reveal only on hover/focus.</small>
            </div>
            <div className="filters mode-toggle-group" role="group" aria-label="Library Tile Stats">
              <button type="button" aria-pressed={coverStatsMode === "always"} onClick={() => onSelectCoverStatsMode("always")}>Always Show</button>
              <button type="button" aria-pressed={coverStatsMode === "focus"} onClick={() => onSelectCoverStatsMode("focus")}>Focus Only</button>
            </div>
          </div>
        </div>
      </article>

      <article className="wrapped-card">
        <div className="theme-card-head">
          <h3>10 TV-Calibrated Themes</h3>
          <div className="filters mode-toggle-group" role="group" aria-label="Color mode">
            <button type="button" aria-pressed={themeMode === "dark"} onClick={() => onSelectThemeMode("dark")}>Dark</button>
            <button type="button" aria-pressed={themeMode === "light"} onClick={() => onSelectThemeMode("light")}>Light</button>
          </div>
        </div>
        <div className="theme-swatch-grid">
          {themeList.map(t => {
            const sw = getThemePalette(t.id, themeMode);
            return (
              <button
                key={t.id}
                type="button"
                className="theme-swatch"
                aria-pressed={themeId === t.id}
                onClick={() => onSelectTheme(t.id)}
              >
                <span className="swatch-dot" style={{ background: sw.accent, borderColor: sw.bg }} />
                <span>{t.name}</span>
              </button>
            );
          })}
        </div>
      </article>
    </section>
  );
}
