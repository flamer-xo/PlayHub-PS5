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

interface BackupPreview {
  format: number;
  app: string;
  author: string;
  createdAt: string;
  fileSize: number;
  fileCount: number;
  nativeGames: number;
  customGames: number;
  trophySnapshots: number;
  covers: number;
  hasPreferences: boolean;
  hasWrappedProfile: boolean;
}

function formatBytes(bytes: number): string {
  if (bytes >= 1024 * 1024) return `${(bytes / (1024 * 1024)).toFixed(2)} MiB`;
  return `${(bytes / 1024).toFixed(1)} KiB`;
}

async function inspectBackupFile(file: File): Promise<BackupPreview> {
  if (file.size < 48) throw new Error("Backup file is too small or truncated.");
  const headBuf = await file.slice(0, 16).arrayBuffer();
  const head = new Uint8Array(headBuf);
  const magic = String.fromCharCode(...head.slice(0, 8));
  if (magic !== "TROFYBAK") throw new Error("Invalid backup header (expected Play Hub / legacy backup).");
  const view = new DataView(headBuf);
  const ver = view.getUint32(8, true);
  const mlen = view.getUint32(12, true);
  if ((ver !== 1 && ver !== 2) || mlen === 0 || mlen > 1024 * 1024 || 16 + mlen + 32 > file.size) {
    throw new Error(`Unsupported backup format v${ver} or invalid manifest size.`);
  }
  const mBuf = await file.slice(16, 16 + mlen).arrayBuffer();
  const mText = new TextDecoder("utf-8").decode(mBuf);
  let manifest: {
    format?: number;
    app?: string;
    author?: string;
    createdAt?: string;
    summary?: {
      nativeGames?: number;
      customGames?: number;
      trophySnapshots?: number;
      covers?: number;
      hasPreferences?: boolean;
      hasWrappedProfile?: boolean;
    };
    files?: { path?: string; size?: number }[];
  };
  try {
    manifest = JSON.parse(mText);
  } catch {
    throw new Error("Backup manifest JSON could not be parsed.");
  }
  if (!manifest || !Array.isArray(manifest.files)) {
    throw new Error("Backup manifest is missing file list.");
  }
  const paths = manifest.files.map(f => (typeof f?.path === "string" ? f.path : ""));
  const sum = manifest.summary;
  const trophyFiles = paths.filter(p => p.startsWith("portable_trophies/")).length;
  const coverFiles = paths.filter(p => p.startsWith("portable_covers/") || p.startsWith("custom_covers/")).length;
  return {
    format: manifest.format ?? ver,
    app: typeof manifest.app === "string" ? manifest.app : (ver === 2 ? "Play Hub" : "Legacy v1"),
    author: typeof manifest.author === "string" ? manifest.author : "",
    createdAt: typeof manifest.createdAt === "string" ? manifest.createdAt : "Unknown",
    fileSize: file.size,
    fileCount: manifest.files.length,
    nativeGames: typeof sum?.nativeGames === "number" ? sum.nativeGames : (paths.includes("portable_catalog_snapshot.json") ? 1 : 0),
    customGames: typeof sum?.customGames === "number" ? sum.customGames : (paths.includes("custom_games.json") ? 1 : 0),
    trophySnapshots: typeof sum?.trophySnapshots === "number" ? sum.trophySnapshots : trophyFiles,
    covers: typeof sum?.covers === "number" ? sum.covers : coverFiles,
    hasPreferences: typeof sum?.hasPreferences === "boolean"
      ? sum.hasPreferences
      : paths.includes("preferences.json") || paths.includes("profile_preferences.json"),
    hasWrappedProfile: typeof sum?.hasWrappedProfile === "boolean"
      ? sum.hasWrappedProfile
      : paths.includes("wrapped_profile.json") || paths.some(p => p.startsWith("wrapped_avatar.")),
  };
}

const MAX_PROFILE_AVATAR_BYTES = 512 * 1024;
const PROFILE_AVATAR_SIDE = 320;

async function resizeProfileAvatar(file: File): Promise<Blob> {
  const bitmap = await createImageBitmap(file);
  try {
    const size = PROFILE_AVATAR_SIDE;
    const canvas = document.createElement("canvas");
    canvas.width = size;
    canvas.height = size;
    const ctx = canvas.getContext("2d");
    if (!ctx) throw new Error("Canvas unavailable");
    ctx.fillStyle = "#111827";
    ctx.fillRect(0, 0, size, size);
    const scale = Math.max(size / bitmap.width, size / bitmap.height);
    const dw = bitmap.width * scale;
    const dh = bitmap.height * scale;
    ctx.drawImage(bitmap, (size - dw) / 2, (size - dh) / 2, dw, dh);
    let blob = await new Promise<Blob | null>(resolve => canvas.toBlob(resolve, "image/jpeg", 0.92));
    if (!blob || blob.size > MAX_PROFILE_AVATAR_BYTES) {
      blob = await new Promise<Blob | null>(resolve => canvas.toBlob(resolve, "image/jpeg", 0.82));
    }
    if (!blob || blob.size > MAX_PROFILE_AVATAR_BYTES) {
      throw new Error("Processed profile photo exceeds 512 KiB limit.");
    }
    return blob;
  } finally {
    bitmap.close?.();
  }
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
  profileAvatarUrl,
  profileInitial,
  onProfileAvatarChange,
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
  profileAvatarUrl?: string;
  profileInitial?: string;
  onProfileAvatarChange?: (url: string) => void;
  onCatalogRefresh?: () => void;
}) {
  const [busy, setBusy] = useState(false);
  const [avatarBusy, setAvatarBusy] = useState(false);
  const [mode, setMode] = useState<"merge" | "replace">("merge");
  const [file, setFile] = useState<File | null>(null);
  const [preview, setPreview] = useState<BackupPreview | null>(null);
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
      a.download = `playhub-backup-${dateStr}.phbak`;
      document.body.appendChild(a);
      a.click();
      a.remove();
      window.setTimeout(() => URL.revokeObjectURL(url), 1500);
      setStatus(`Exported universal backup (${formatBytes(blob.size)}).`);
    } catch {
      setError("Could not export backup from the PS5.");
    } finally {
      setBusy(false);
    }
  }

  async function pickFile(e: ChangeEvent<HTMLInputElement>) {
    const f = e.target.files?.[0] ?? null;
    setPreview(null);
    setStatus("");
    if (!f) {
      setFile(null);
      setError("");
      return;
    }
    if (f.size > 64 * 1024 * 1024) {
      setFile(null);
      setError("Backup file exceeds 64 MiB limit.");
      e.target.value = "";
      return;
    }
    try {
      const parsed = await inspectBackupFile(f);
      setPreview(parsed);
      setFile(f);
      setError("");
    } catch (err) {
      setFile(null);
      setError(err instanceof Error ? err.message : "Could not inspect backup file.");
      e.target.value = "";
    }
  }

  async function handleImport() {
    if (!live || busy || !file) return;
    if (mode === "replace" && !window.confirm("Full Replace will overwrite /data/playhub/ with this backup (a rolling safety snapshot is saved first). Continue?")) {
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
      setPreview(null);
      onCatalogRefresh?.();
    } catch (err) {
      setError(err instanceof Error ? err.message : "Backup restore failed.");
    } finally {
      setBusy(false);
    }
  }

  async function handleAvatarUpload(e: ChangeEvent<HTMLInputElement>) {
    const picked = e.target.files?.[0];
    e.target.value = "";
    if (!picked) return;
    if (!/^image\/(jpeg|png|webp)$/.test(picked.type)) {
      setError("Please select a JPEG, PNG, or WebP image for your profile picture.");
      return;
    }
    if (!live) {
      setError("Connect to your PS5 over Wi-Fi to save a profile picture.");
      return;
    }
    setAvatarBusy(true);
    setError("");
    setStatus("");
    try {
      const blob = await resizeProfileAvatar(picked);
      const res = await observedFetch("/api/profile-avatar", {
        method: "POST",
        headers: { "Content-Type": blob.type || "image/jpeg" },
        body: blob,
      }, "profile-avatar-upload");
      if (!res.ok) throw new Error(`HTTP ${res.status}`);
      const data: { rev?: string } = await res.json().catch(() => ({}));
      const ver = data.rev ? hashHex8(data.rev) : String(Date.now() & 0xffffffff).slice(0, 8).padStart(8, "0");
      onProfileAvatarChange?.(`/api/profile-avatar?v=${ver}`);
      setStatus("Profile picture saved — updates live on your PS5 TV header.");
    } catch (err) {
      setError(err instanceof Error ? err.message : "Could not upload profile picture.");
    } finally {
      setAvatarBusy(false);
    }
  }

  async function handleAvatarRemove() {
    if (!live || avatarBusy) return;
    setAvatarBusy(true);
    setError("");
    setStatus("");
    try {
      const res = await observedFetch("/api/profile-avatar", { method: "DELETE" }, "profile-avatar-delete");
      if (!res.ok) throw new Error(`HTTP ${res.status}`);
      onProfileAvatarChange?.("");
      setStatus("Profile picture removed — reset to default icon.");
    } catch {
      setError("Could not remove profile picture.");
    } finally {
      setAvatarBusy(false);
    }
  }

  function hashHex8(input: string): string {
    let h = 2166136261;
    for (let i = 0; i < input.length; i++) {
      h ^= input.charCodeAt(i);
      h = Math.imul(h, 16777619);
    }
    return (h >>> 0).toString(16).padStart(8, "0");
  }

  return (
    <section className="backup-panel" aria-label="Backup and Settings">
      <p className="eyebrow">Universal Portable Recovery · /data/playhub/</p>
      <h1>Backup &amp; Settings</h1>
      <p className="muted">
        Export or restore everything inside <code>/data/playhub/</code> in one SHA-256 verified <code>.phbak</code> bundle—backing up both native PS5/PS4 games (playtime, covers, trophy snapshots) and custom slots, themes, layouts, and Wrapped profile (excluding raw <code>/user/av_contents/</code> video/screenshot captures) for transfer to any local user or formatted PS5. Legacy <code>.tbak</code> v1 backups are also supported.
      </p>

      {error && <p className="custom-error" role="alert">{error}</p>}
      {status && <p className="custom-ok" role="status">{status}</p>}

      <article className="wrapped-card" aria-label="Profile Picture">
        <div className="theme-card-head">
          <h3>Profile Picture</h3>
          <small className="muted">Synced live to PS5 TV header · /data/playhub/profile_avatars/</small>
        </div>
        <div className="profile-avatar-row">
          <div className="profile-avatar-preview" aria-label="Current profile avatar">
            {profileAvatarUrl ? (
              <img src={profileAvatarUrl} alt="Profile avatar" />
            ) : (
              <span>{(profileInitial || "P").slice(0, 1).toUpperCase()}</span>
            )}
          </div>
          <div className="profile-avatar-actions">
            <label className="primary" style={{ cursor: live && !avatarBusy ? "pointer" : "not-allowed", opacity: live && !avatarBusy ? 1 : 0.6 }}>
              {avatarBusy ? "Saving…" : profileAvatarUrl ? "Replace Photo" : "Upload Photo"}
              <input
                type="file"
                accept="image/jpeg,image/png,image/webp"
                disabled={!live || avatarBusy}
                style={{ display: "none" }}
                onChange={e => void handleAvatarUpload(e)}
              />
            </label>
            {profileAvatarUrl && (
              <button type="button" disabled={!live || avatarBusy} onClick={() => void handleAvatarRemove()}>
                Remove photo
              </button>
            )}
          </div>
        </div>
        <small className="muted" style={{ display: "block", marginTop: 8 }}>
          Accepts JPEG, PNG, or WebP. Automatically center-cropped and resized to 320×320 JPEG for instant PS5 loading.
        </small>
      </article>

      <div className="backup-grid">
        <article className="wrapped-card">
          <h3>Export Universal Backup</h3>
          <p className="muted">Downloads a single versioned, SHA-256 verified <code>.phbak</code> v2 bundle containing native &amp; custom games, trophy snapshots, compact covers, preferences, and Wrapped profile.</p>
          <button type="button" className="primary" disabled={!live || busy} onClick={() => void handleExport()}>
            {busy ? "Working…" : "Export Backup (.phbak)"}
          </button>
          {!live && <small className="muted">Connect to your PS5 over Wi-Fi to export.</small>}
        </article>

        <article className="wrapped-card">
          <h3>Import &amp; Restore</h3>
          <label className="wrapped-file">
            <span>Select .phbak or legacy .tbak file (max 64 MiB)</span>
            <input type="file" accept=".phbak,.tbak,application/octet-stream" disabled={busy} onChange={e => void pickFile(e)} />
          </label>
          {preview && (
            <div className="backup-preview-card" role="region" aria-label="Backup preview">
              <div className="backup-preview-head">
                <strong>{preview.format === 2 ? "Play Hub v2 (.phbak)" : "Legacy v1 (.tbak)"}</strong>
                <span className="muted">{preview.createdAt}</span>
              </div>
              <dl className="backup-preview-grid">
                <div><dt>File Size</dt><dd>{formatBytes(preview.fileSize)}</dd></div>
                <div><dt>Files</dt><dd>{preview.fileCount}</dd></div>
                <div><dt>Native Games</dt><dd>{preview.nativeGames}</dd></div>
                <div><dt>Custom Games</dt><dd>{preview.customGames}</dd></div>
                <div><dt>Trophy Snapshots</dt><dd>{preview.trophySnapshots}</dd></div>
                <div><dt>Covers</dt><dd>{preview.covers}</dd></div>
              </dl>
              <div className="backup-preview-flags">
                <span className={preview.hasPreferences ? "flag-on" : "flag-off"}>
                  Settings {preview.hasPreferences ? "Included" : "None"}
                </span>
                <span className={preview.hasWrappedProfile ? "flag-on" : "flag-off"}>
                  Wrapped Profile {preview.hasWrappedProfile ? "Included" : "None"}
                </span>
              </div>
            </div>
          )}
          <div className="filters" role="group" aria-label="Restore mode">
            <button type="button" aria-pressed={mode === "merge"} onClick={() => setMode("merge")}>Merge</button>
            <button type="button" aria-pressed={mode === "replace"} onClick={() => setMode("replace")}>Full Replace</button>
          </div>
          <p className="muted">
            {mode === "merge"
              ? "Adds missing games, overrides, and snapshots without deleting existing data."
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
