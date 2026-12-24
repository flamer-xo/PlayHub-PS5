import { useEffect, useState, type ChangeEvent, type FormEvent } from "react";
import { observedFetch } from "./diagnostics";
import { formatPlaytime, type PlaytimeFormat } from "../../../trofy/ui-config";
import "./custom-games.css";

export interface CustomGameSlot {
  id: string;
  title: string;
  platform: "PS5" | "PS4";
  genre: string;
  description: string;
  order: number;
  lastPlayed: string;
  coverFile: string;
  backgroundFile: string;
  minutes?: number;
  linked_npwr?: string;
  trophyNpwrId?: string;
  linkedCaptureTitleId?: string;
  updatedAt?: string;
}

interface TrophySetInfo {
  npwrId: string;
  title: string;
  platform: "PS5" | "PS4";
  earned: number;
  total: number;
  unknown: number;
  platinumEarned: boolean;
  status: "unlinked" | "library" | "custom";
  matchedGameId: string;
  formatUnsupported: boolean;
  catalogAvailable?: boolean;
  unlocksAvailable?: boolean;
}

interface CaptureFolderInfo {
  folder: string;
  name: string;
  category: string;
  count: number;
}

interface ConsoleTitleInfo {
  titleId: string;
  title: string;
  platform: "PS5" | "PS4";
  npwrId: string;
  npwrPlatform?: "PS5" | "PS4";
  hasCaptures: boolean;
  hasIcon: boolean;
  hasBackground: boolean;
  inLibrary: boolean;
  earned: number;
  total: number;
  platinum: boolean;
}

interface CustomGameStore {
  schemaVersion: number;
  updatedAt?: string;
  games: CustomGameSlot[];
}

interface Draft {
  originalTitleId: string;
  title: string;
  platform: "PS5" | "PS4";
  genre: string;
  description: string;
  lastPlayed: string;
  hours: string;
  mins: string;
  linkedNpwr: string;
  linkedCaptureTitleId: string;
}

const emptyDraft: Draft = {
  originalTitleId: "",
  title: "",
  platform: "PS5",
  genre: "",
  description: "",
  lastPlayed: "",
  hours: "0",
  mins: "0",
  linkedNpwr: "",
  linkedCaptureTitleId: "",
};

const MAX_UPLOAD_BYTES = 2 * 1024 * 1024;
const NPWR_RE = /^NPWR\d{5}_\d{2}$/;
const TITLE_ID_RE = /^(PPSA|CUSA)\d{5}$/;
const isValidCaptureLink = (v: string) =>
  !v || TITLE_ID_RE.test(v.toUpperCase()) || (v.startsWith("_QkVidEdt/") && v.length > 10 && !v.includes("..") && !v.slice(10).includes("/"));

function formatMinutes(total?: number, fmt: PlaytimeFormat = "human"): string {
  const m = Math.max(0, Math.round(total ?? 0));
  if (!m) return "";
  return formatPlaytime(m, fmt);
}

async function resizeImage(file: File, maxW: number, maxH: number, keepPng: boolean): Promise<Blob> {
  const bitmap = await createImageBitmap(file);
  try {
    let w = bitmap.width;
    let h = bitmap.height;
    if (w > maxW) {
      h = Math.max(1, Math.round((h * maxW) / w));
      w = maxW;
    }
    if (h > maxH) {
      w = Math.max(1, Math.round((w * maxH) / h));
      h = maxH;
    }
    const canvas = document.createElement("canvas");
    canvas.width = w;
    canvas.height = h;
    const ctx = canvas.getContext("2d");
    if (!ctx) throw new Error("Canvas unavailable");
    ctx.drawImage(bitmap, 0, 0, w, h);
    const mime = keepPng && file.type === "image/png" ? "image/png" : "image/jpeg";
    const quality = maxW <= 512 ? 0.85 : 0.82;
    let blob = await new Promise<Blob | null>(resolve => canvas.toBlob(resolve, mime, quality));
    if (blob && blob.size > MAX_UPLOAD_BYTES && mime === "image/png") {
      blob = await new Promise<Blob | null>(resolve => canvas.toBlob(resolve, "image/jpeg", 0.84));
    }
    if (!blob || blob.size === 0 || blob.size > MAX_UPLOAD_BYTES) {
      throw new Error("Image exceeds 2 MiB limit after resize");
    }
    return blob;
  } finally {
    bitmap.close?.();
  }
}

export function CustomGamesManager({ live, onChanged, playtimeFormat = "human" }: { live: boolean; onChanged: () => void; playtimeFormat?: PlaytimeFormat }) {
  const [slots, setSlots] = useState<CustomGameSlot[]>([]);
  const [trophySets, setTrophySets] = useState<TrophySetInfo[]>([]);
  const [consoleTitles, setConsoleTitles] = useState<ConsoleTitleInfo[]>([]);
  const [captureFolders, setCaptureFolders] = useState<CaptureFolderInfo[]>([]);
  const [loading, setLoading] = useState(live);
  const [busy, setBusy] = useState(false);
  const [error, setError] = useState("");
  const [notice, setNotice] = useState("");
  const [editingId, setEditingId] = useState<string | null>(null);
  const [draft, setDraft] = useState<Draft>(emptyDraft);
  const [coverFile, setCoverFile] = useState<File | null>(null);
  const [bgFile, setBgFile] = useState<File | null>(null);
  const [rev, setRev] = useState(0);

  async function refresh() {
    if (!live) {
      setLoading(false);
      return;
    }
    setLoading(true);
    setError("");
    try {
      const [gamesRes, setsRes, titlesRes] = await Promise.all([
        observedFetch("/api/custom-games", { cache: "no-store" }, "custom-games-list"),
        observedFetch("/api/trophy-sets", { cache: "no-store" }, "trophy-sets-list").catch(() => null),
        observedFetch("/api/console-titles", { cache: "no-store" }, "console-titles-list").catch(() => null),
      ]);
      if (!gamesRes.ok) throw new Error(`HTTP ${gamesRes.status}`);
      const data: CustomGameStore = await gamesRes.json();
      setSlots(Array.isArray(data.games) ? data.games : []);
      if (setsRes && setsRes.ok) {
        const sdata: { sets?: TrophySetInfo[] } = await setsRes.json();
        setTrophySets(Array.isArray(sdata.sets) ? sdata.sets : []);
      }
      if (titlesRes && titlesRes.ok) {
        const tdata: { titles?: ConsoleTitleInfo[]; captureFolders?: CaptureFolderInfo[] } = await titlesRes.json();
        setConsoleTitles(Array.isArray(tdata.titles) ? tdata.titles : []);
        setCaptureFolders(Array.isArray(tdata.captureFolders) ? tdata.captureFolders : []);
      }
      setRev(r => r + 1);
    } catch {
      setError("Could not load custom games from the PS5.");
    } finally {
      setLoading(false);
    }
  }

  useEffect(() => {
    void refresh();
  }, [live]);

  function resetForm() {
    setEditingId(null);
    setDraft(emptyDraft);
    setCoverFile(null);
    setBgFile(null);
  }

  function startEdit(slot: CustomGameSlot) {
    const totalM = Math.max(0, Math.round(slot.minutes ?? 0));
    setEditingId(slot.id);
    setDraft({
      originalTitleId: slot.linkedCaptureTitleId || "",
      title: slot.title,
      platform: slot.platform === "PS4" ? "PS4" : "PS5",
      genre: slot.genre ?? "",
      description: slot.description ?? "",
      lastPlayed: slot.lastPlayed ?? "",
      hours: String(Math.floor(totalM / 60)),
      mins: String(totalM % 60),
      linkedNpwr: slot.linked_npwr || slot.trophyNpwrId || "",
      linkedCaptureTitleId: slot.linkedCaptureTitleId || "",
    });
    setCoverFile(null);
    setBgFile(null);
    setError("");
    setNotice("");
  }

  function applyOriginalTitle(titleId: string) {
    const match = consoleTitles.find(item => item.titleId === titleId);
    if (!match) {
      setDraft({ ...draft, originalTitleId: titleId });
      return;
    }
    setDraft({
      ...draft,
      originalTitleId: match.titleId,
      title: draft.title.trim() ? draft.title : (match.title && match.title !== match.titleId ? match.title : draft.title),
      platform: match.platform === "PS4" ? "PS4" : "PS5",
      linkedNpwr: match.npwrId || draft.linkedNpwr,
      linkedCaptureTitleId: match.titleId,
    });
  }

  async function uploadAsset(id: string, kind: "cover" | "background", file: File) {
    const isCover = kind === "cover";
    const resized = await resizeImage(file, isCover ? 512 : 1280, isCover ? 512 : 720, isCover);
    const endpoint = `/api/custom-games/${encodeURIComponent(id)}/upload-${kind}`;
    const response = await observedFetch(endpoint, {
      method: "POST",
      headers: { "Content-Type": resized.type || "application/octet-stream" },
      body: resized,
    }, `custom-upload-${kind}`);
    if (!response.ok) throw new Error(`Upload failed (${response.status})`);
  }

  async function submit(event: FormEvent) {
    event.preventDefault();
    if (!live || busy) return;
    const title = draft.title.trim();
    if (!title) {
      setError("Game title is required.");
      return;
    }
    const npwr = draft.linkedNpwr.trim().toUpperCase();
    if (npwr && !NPWR_RE.test(npwr)) {
      setError("Linked NPWR must match NPWR00000_00 or be empty.");
      return;
    }
    const rawCap = draft.linkedCaptureTitleId.trim();
    const capId = rawCap.startsWith("_QkVidEdt/") ? rawCap : rawCap.toUpperCase();
    if (!isValidCaptureLink(capId)) {
      setError("Linked Capture ID must be PPSA00000, CUSA00000, or _QkVidEdt/<folder>.");
      return;
    }
    const h = Math.max(0, parseInt(draft.hours || "0", 10) || 0);
    const m = Math.max(0, parseInt(draft.mins || "0", 10) || 0);
    const minutes = Math.min(6000000, h * 60 + m);
    setBusy(true);
    setError("");
    setNotice("");
    try {
      const payload = {
        title,
        platform: draft.platform,
        genre: draft.genre.trim(),
        description: draft.description.trim(),
        lastPlayed: draft.lastPlayed.trim(),
        minutes,
        linked_npwr: npwr,
        linkedCaptureTitleId: capId,
      };
      const url = editingId ? `/api/custom-games/${encodeURIComponent(editingId)}` : "/api/custom-games";
      const response = await observedFetch(url, {
        method: "POST",
        headers: { "Content-Type": "application/json" },
        body: JSON.stringify(payload),
      }, editingId ? "custom-games-update" : "custom-games-create");
      if (!response.ok) throw new Error(`Save failed (${response.status})`);
      const saved: CustomGameSlot = await response.json();
      if (coverFile) await uploadAsset(saved.id, "cover", coverFile);
      if (bgFile) await uploadAsset(saved.id, "background", bgFile);
      setNotice(editingId ? `Saved ${saved.title}.` : `Added ${saved.title} (${saved.id}).`);
      resetForm();
      await refresh();
      onChanged();
    } catch (err) {
      setError(err instanceof Error ? err.message : "Could not save custom game.");
    } finally {
      setBusy(false);
    }
  }

  async function quickCreateFromSet(set: TrophySetInfo) {
    if (!live || busy || !set.npwrId) return;
    setBusy(true);
    setError("");
    setNotice("");
    try {
      const matchingTitle = consoleTitles.find(t => t.npwrId === set.npwrId);
      const response = await observedFetch("/api/custom-games", {
        method: "POST",
        headers: { "Content-Type": "application/json" },
        body: JSON.stringify({
          title: set.title && set.title !== set.npwrId ? set.title : set.npwrId,
          platform: set.platform === "PS4" ? "PS4" : "PS5",
          linked_npwr: set.npwrId,
          linkedCaptureTitleId: matchingTitle?.titleId ?? "",
        }),
      }, "custom-games-quick-create");
      if (!response.ok) throw new Error(`Create failed (${response.status})`);
      const saved: CustomGameSlot = await response.json();
      setNotice(`Created ${saved.title} (${saved.id}) linked to ${set.npwrId}.`);
      await refresh();
      onChanged();
    } catch (err) {
      setError(err instanceof Error ? err.message : "Could not create custom slot.");
    } finally {
      setBusy(false);
    }
  }

  async function clearImage(slot: CustomGameSlot, kind: "cover" | "background") {
    if (!live || busy) return;
    setBusy(true);
    setError("");
    try {
      const response = await observedFetch(`/api/custom-games/${encodeURIComponent(slot.id)}`, {
        method: "POST",
        headers: { "Content-Type": "application/json" },
        body: JSON.stringify(kind === "cover" ? { clearCover: true } : { clearBackground: true }),
      }, "custom-games-clear-image");
      if (!response.ok) throw new Error("Failed");
      setNotice(`Removed ${kind} for ${slot.title}.`);
      await refresh();
      onChanged();
    } catch {
      setError(`Could not remove ${kind}.`);
    } finally {
      setBusy(false);
    }
  }

  async function removeSlot(slot: CustomGameSlot) {
    if (!live || busy) return;
    if (!window.confirm(`Delete custom game "${slot.title}" (${slot.id})?`)) return;
    setBusy(true);
    setError("");
    setNotice("");
    try {
      const response = await observedFetch(`/api/custom-games/${encodeURIComponent(slot.id)}/delete`, {
        method: "POST",
        headers: { "Content-Type": "application/json" },
        body: "{}",
      }, "custom-games-delete");
      if (!response.ok) throw new Error("Failed");
      if (editingId === slot.id) resetForm();
      setNotice(`Deleted ${slot.title}.`);
      await refresh();
      onChanged();
    } catch {
      setError("Could not delete custom game.");
    } finally {
      setBusy(false);
    }
  }

  async function moveSlot(index: number, delta: number) {
    const target = index + delta;
    if (!live || busy || target < 0 || target >= slots.length) return;
    const next = [...slots];
    const [moved] = next.splice(index, 1);
    next.splice(target, 0, moved);
    setBusy(true);
    setError("");
    try {
      const response = await observedFetch("/api/custom-games/reorder", {
        method: "POST",
        headers: { "Content-Type": "application/json" },
        body: JSON.stringify({ ids: next.map(item => item.id) }),
      }, "custom-games-reorder");
      if (!response.ok) throw new Error("Failed");
      setSlots(next.map((item, idx) => ({ ...item, order: idx })));
      setNotice("Order updated.");
      onChanged();
    } catch {
      setError("Could not reorder custom games.");
    } finally {
      setBusy(false);
    }
  }

  const pickFile = (setter: (file: File | null) => void) => (event: ChangeEvent<HTMLInputElement>) => {
    const file = event.target.files?.[0] ?? null;
    if (file && !/^image\/(png|jpeg)$/.test(file.type)) {
      setError("Please choose a PNG or JPG image.");
      event.target.value = "";
      return;
    }
    setter(file);
  };

  async function uploadGalleryShot(slot: CustomGameSlot, event: ChangeEvent<HTMLInputElement>) {
    const file = event.target.files?.[0];
    event.target.value = "";
    if (!file || !live || busy) return;
    if (!/^image\/(png|jpeg)$/.test(file.type)) {
      setError("Please choose a PNG or JPG screenshot.");
      return;
    }
    setBusy(true);
    setError("");
    setNotice("");
    try {
      const resized = await resizeImage(file, 1920, 1080, false);
      const res = await observedFetch(`/api/custom-games/${encodeURIComponent(slot.id)}/upload-gallery`, {
        method: "POST",
        headers: { "Content-Type": resized.type || "image/jpeg" },
        body: resized,
      }, "custom-upload-gallery");
      if (!res.ok) throw new Error(`Upload failed (${res.status})`);
      setNotice(`Added screenshot to ${slot.title} gallery.`);
      onChanged();
    } catch (err) {
      setError(err instanceof Error ? err.message : "Could not upload screenshot.");
    } finally {
      setBusy(false);
    }
  }

  const orphanSets = trophySets.filter(s => Boolean(s.npwrId) && s.status === "unlinked");
  const selectedConsoleTitle = consoleTitles.find(item => item.titleId === draft.originalTitleId);

  return (
    <section className="custom-panel" aria-label="Custom Games">
      <div className="custom-toolbar">
        <div>
          <p className="eyebrow">Global storage · /data/playhub/</p>
          <h1>Custom Games</h1>
          <p className="custom-note">
            Stored globally in <code>custom_games.json</code> and <code>custom_covers/</code> (FTP-compatible). Covers resize to 512×512 and backgrounds to 1280×720. User screenshots can also live in <code>custom_gallery/&lt;CUSTID&gt;/</code>.
          </p>
        </div>
        {live && <button type="button" className="secondary-btn" disabled={busy || loading} onClick={() => void refresh()}>Refresh</button>}
      </div>

      {!live && <p className="custom-note">Connect to your PS5 over Wi-Fi to add, edit, reorder, or upload images for custom game slots.</p>}
      {error && <p className="custom-error" role="alert">{error}</p>}
      {notice && <p className="custom-ok" role="status">{notice}</p>}

      {live && (
        <form className="custom-form" onSubmit={submit}>
          <h3>{editingId ? `Edit ${editingId}` : "Add Custom Game"}</h3>
          <div className="custom-form-grid">
            <label className="custom-field">
              Original Title ID (console scan)
              <select value={consoleTitles.some(t => t.titleId === draft.originalTitleId) ? draft.originalTitleId : ""}
                disabled={busy}
                onChange={e => applyOriginalTitle(e.target.value)}>
                <option value="">Select discovered PPSA / CUSA title…</option>
                {consoleTitles.map(item => {
                  const flags = [
                    item.npwrId ? `${item.npwrPlatform || item.platform} ${item.earned}/${item.total}` : "",
                    item.hasCaptures ? "Captures" : "",
                    item.hasIcon || item.hasBackground ? "Art" : "",
                  ].filter(Boolean).join(" · ");
                  const readable = item.title && item.title !== item.titleId ? `${item.title} (${item.titleId})` : item.titleId;
                  return <option key={item.titleId} value={item.titleId}>
                    {readable}{flags ? ` · ${flags}` : ""}
                  </option>;
                })}
              </select>
            </label>
            <label className="custom-field">
              Linked Capture ID or _QkVidEdt Folder (optional)
              <input type="text" list="qk-capture-folders" maxLength={140} value={draft.linkedCaptureTitleId} disabled={busy}
                onChange={e => {
                  const v = e.target.value;
                  setDraft({ ...draft, linkedCaptureTitleId: v.startsWith("_QkVidEdt/") ? v : v.toUpperCase() });
                }} placeholder="PPSA01411 / CUSA00000 / _QkVidEdt/Game" />
              <datalist id="qk-capture-folders">
                {captureFolders.map(cf => <option key={cf.folder} value={cf.folder}>{cf.name} ({cf.count})</option>)}
              </datalist>
            </label>
          </div>
          {captureFolders.length > 0 && (
            <label className="custom-field">
              Discovered _QkVidEdt Clip Folders ({captureFolders.length})
              <select value={captureFolders.some(cf => cf.folder === draft.linkedCaptureTitleId) ? draft.linkedCaptureTitleId : ""}
                disabled={busy}
                onChange={e => {
                  if (e.target.value) setDraft({ ...draft, linkedCaptureTitleId: e.target.value });
                }}>
                <option value="">Bind a _QkVidEdt folder…</option>
                {captureFolders.map(cf => (
                  <option key={cf.folder} value={cf.folder}>
                    {cf.name} ({cf.count} {cf.category}{cf.count === 1 ? "" : "s"})
                  </option>
                ))}
              </select>
            </label>
          )}
          {selectedConsoleTitle && (selectedConsoleTitle.hasIcon || selectedConsoleTitle.hasBackground) && (
            <div className="custom-art-hint" style={{ display: "flex", alignItems: "center", gap: "12px", marginBottom: "10px" }}>
              {selectedConsoleTitle.hasIcon && (
                <img src={`/api/title-art/${encodeURIComponent(selectedConsoleTitle.titleId)}/cover`} alt=""
                  style={{ width: "44px", height: "44px", borderRadius: "8px", objectFit: "cover" }}
                  onError={e => { e.currentTarget.hidden = true; }} />
              )}
              <small className="custom-note" style={{ margin: 0 }}>
                System artwork detected for <code>{selectedConsoleTitle.titleId}</code>
                {selectedConsoleTitle.npwrId ? ` · Trophy set ${selectedConsoleTitle.npwrId}` : ""}
                {selectedConsoleTitle.hasCaptures ? " · Captures found" : ""}
              </small>
            </div>
          )}
          <div className="custom-form-grid">
            <label className="custom-field">
              Title *
              <input type="text" required maxLength={120} value={draft.title} disabled={busy}
                onChange={e => setDraft({ ...draft, title: e.target.value })} placeholder="e.g. Bloodborne" />
            </label>
            <label className="custom-field">
              Platform
              <select value={draft.platform} disabled={busy}
                onChange={e => setDraft({ ...draft, platform: e.target.value === "PS4" ? "PS4" : "PS5" })}>
                <option value="PS5">PS5</option>
                <option value="PS4">PS4</option>
              </select>
            </label>
            <label className="custom-field">
              Genre
              <input type="text" maxLength={60} value={draft.genre} disabled={busy}
                onChange={e => setDraft({ ...draft, genre: e.target.value })} placeholder="Action RPG" />
            </label>
            <label className="custom-field">
              Last Played (YYYY-MM-DD)
              <input type="text" maxLength={40} value={draft.lastPlayed} disabled={busy}
                onChange={e => setDraft({ ...draft, lastPlayed: e.target.value })} placeholder="2024-08-14" />
            </label>
            <label className="custom-field">
              Playtime (Hours)
              <input type="number" min={0} max={99999} value={draft.hours} disabled={busy}
                onChange={e => setDraft({ ...draft, hours: e.target.value })} placeholder="e.g. 188" />
              <small className="muted">
                Preview: {formatPlaytime(
                  Math.max(0, (parseInt(draft.hours || "0", 10) || 0) * 60 + (parseInt(draft.mins || "0", 10) || 0)),
                  playtimeFormat,
                )}
              </small>
            </label>
            <label className="custom-field">
              Minutes (optional)
              <input type="number" min={0} max={59} value={draft.mins} disabled={busy}
                onChange={e => setDraft({ ...draft, mins: e.target.value })} placeholder="0" />
            </label>
          </div>
          <div className="custom-form-grid">
            <label className="custom-field">
              Link Trophy Set (PS5 trophy2 / PS4 TROPHY.TRP &amp; DB)
              <select value={trophySets.some(s => Boolean(s.npwrId) && s.npwrId === draft.linkedNpwr.toUpperCase()) ? draft.linkedNpwr.toUpperCase() : ""}
                disabled={busy}
                onChange={e => {
                  const v = e.target.value;
                  const match = trophySets.find(s => s.npwrId === v);
                  setDraft({
                    ...draft,
                    linkedNpwr: v,
                    platform: match ? (match.platform === "PS4" ? "PS4" : "PS5") : draft.platform,
                    title: !draft.title && match && match.title !== match.npwrId ? match.title : draft.title,
                  });
                }}>
                <option value="">None / View-Only</option>
                {trophySets.map((s, idx) => {
                  const statusTag = s.status === "library" ? `In Library (${s.matchedGameId})`
                    : s.status === "custom" ? `Linked (${s.matchedGameId})`
                    : "Unlinked";
                  const unlockTag = s.unlocksAvailable === false && s.catalogAvailable
                    ? "Catalog ready · sync unlocks"
                    : s.unlocksAvailable === false && !s.total
                    ? "Link to sync manually"
                    : `${s.earned}/${s.total}${s.platinumEarned ? " ★" : ""}`;
                  const hasReadableTitle = s.title && s.title !== s.npwrId && s.title !== "PS4 (encrypted / unavailable)";
                  const titlePart = hasReadableTitle ? `${s.title} (${s.npwrId})` : s.npwrId;
                  const label = `${s.platform} · ${titlePart} · ${unlockTag} · ${statusTag}`;
                  return <option key={`${s.npwrId || "db"}-${idx}`} value={s.npwrId} disabled={!s.npwrId}>{label}</option>;
                })}
              </select>
            </label>
            <label className="custom-field">
              Manual NPWR ID (optional)
              <input type="text" maxLength={12} value={draft.linkedNpwr} disabled={busy}
                onChange={e => setDraft({ ...draft, linkedNpwr: e.target.value.toUpperCase() })} placeholder="NPWR12345_00" />
            </label>
          </div>
          <label className="custom-field">
            Description (optional)
            <textarea maxLength={400} value={draft.description} disabled={busy}
              onChange={e => setDraft({ ...draft, description: e.target.value })} placeholder="Short note shown in the game summary." />
          </label>
          <div className="custom-form-grid">
            <label className="custom-field">
              Cover Image (PNG/JPG, max 512×512)
              <input type="file" accept="image/png,image/jpeg" disabled={busy} onChange={pickFile(setCoverFile)} />
            </label>
            <label className="custom-field">
              Background Image (optional PNG/JPG, max 1280×720)
              <input type="file" accept="image/png,image/jpeg" disabled={busy} onChange={pickFile(setBgFile)} />
            </label>
          </div>
          <div className="custom-actions">
            <button type="submit" className="primary" disabled={busy}>{editingId ? "Save Changes" : "Add Game"}</button>
            {editingId && <button type="button" className="secondary-btn" disabled={busy} onClick={resetForm}>Cancel</button>}
          </div>
        </form>
      )}

      {live && orphanSets.length > 0 && (
        <div className="custom-orphans">
          <h3>Unlinked Trophy Sets ({orphanSets.length})</h3>
          {orphanSets.map(s => (
            <div key={s.npwrId} className="custom-orphan-row">
              <span>
                <strong>{s.title && s.title !== s.npwrId ? s.title : s.npwrId}</strong> ·{" "}
                <small>
                  {s.platform}{s.title && s.title !== s.npwrId ? ` · ${s.npwrId}` : ""} ·{" "}
                  {s.unlocksAvailable === false && s.catalogAvailable
                    ? `${s.total} trophies (sync unlocks)`
                    : `${s.earned}/${s.total}${s.platinumEarned ? " ★" : ""}`}
                </small>
              </span>
              <button type="button" className="secondary-btn" disabled={busy} onClick={() => void quickCreateFromSet(s)}>Create Slot</button>
            </div>
          ))}
        </div>
      )}

      {loading ? <p className="empty">Loading custom games…</p> : !slots.length ? (
        <p className="empty">No custom games yet. Add one above or place entries in /data/playhub/custom_games.json.</p>
      ) : (
        <div className="custom-list">
          {slots.map((slot, index) => {
            const ver = ((Number(slot.id.slice(4)) || 0).toString(16).padStart(5, "0") + (rev & 0xfff).toString(16).padStart(3, "0")).slice(-8);
            const coverSrc = slot.coverFile ? `/api/cover/${encodeURIComponent(slot.id)}?v=${ver}` : "";
            const bgSrc = slot.backgroundFile ? `/api/background/${encodeURIComponent(slot.id)}?v=${ver}` : "";
            const npwr = slot.linked_npwr || slot.trophyNpwrId || "";
            const cap = slot.linkedCaptureTitleId || "";
            const ptime = formatMinutes(slot.minutes, playtimeFormat);
            return (
              <article key={slot.id} className="custom-row">
                <div className="custom-thumb">
                  {coverSrc ? <img src={coverSrc} alt="" onError={e => { e.currentTarget.hidden = true; }} /> : <span>{slot.platform}</span>}
                </div>
                <div className="custom-meta">
                  <strong>{slot.title}</strong>
                  <small>{slot.id} · {slot.platform}{ptime ? ` · ${ptime}` : ""}{npwr ? ` · ${npwr}` : ""}{cap ? ` · Cap:${cap}` : ""}{slot.genre ? ` · ${slot.genre}` : ""}{slot.lastPlayed ? ` · ${slot.lastPlayed}` : ""}</small>
                  {slot.description && <small>{slot.description}</small>}
                  {bgSrc && <img className="custom-bg-preview" src={bgSrc} alt="" onError={e => { e.currentTarget.hidden = true; }} />}
                </div>
                <div className="custom-actions">
                  <button type="button" className="secondary-btn" disabled={busy || index === 0} onClick={() => void moveSlot(index, -1)} aria-label={`Move ${slot.title} up`}>↑</button>
                  <button type="button" className="secondary-btn" disabled={busy || index === slots.length - 1} onClick={() => void moveSlot(index, 1)} aria-label={`Move ${slot.title} down`}>↓</button>
                  <button type="button" className="secondary-btn" disabled={busy} onClick={() => startEdit(slot)}>Edit</button>
                  {live && <label className="secondary-btn" style={{ cursor: busy ? "wait" : "pointer", display: "inline-flex", alignItems: "center" }}>
                    + Shot
                    <input type="file" accept="image/png,image/jpeg" hidden disabled={busy} onChange={e => void uploadGalleryShot(slot, e)} />
                  </label>}
                  {slot.coverFile && <button type="button" className="secondary-btn" disabled={busy} onClick={() => void clearImage(slot, "cover")}>Clear Cover</button>}
                  {slot.backgroundFile && <button type="button" className="secondary-btn" disabled={busy} onClick={() => void clearImage(slot, "background")}>Clear BG</button>}
                  <button type="button" className="secondary-btn custom-danger" disabled={busy} onClick={() => void removeSlot(slot)}>Delete</button>
                </div>
              </article>
            );
          })}
        </div>
      )}
    </section>
  );
}
