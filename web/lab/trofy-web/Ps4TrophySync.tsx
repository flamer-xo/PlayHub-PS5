import { useEffect, useMemo, useState, type ChangeEvent } from "react";
import { observedFetch } from "./diagnostics";
import type { Game, WebTrophy } from "./catalog";

export function Ps4TrophySync({
  game,
  trophies,
  live,
  onSynced,
}: {
  game: Game;
  trophies: readonly WebTrophy[];
  live: boolean;
  onSynced?: () => void;
}) {
  const npwr = (game.linked_npwr || "").trim().toUpperCase();
  const isPs4 = game.platform === "PS4";
  const initialEarned = useMemo(() => {
    const s = new Set<string>();
    for (const t of trophies) {
      if (t.stateKnown !== false && t.earned && t.id.length >= 4) {
        s.add(t.id.slice(-4));
      }
    }
    return s;
  }, [trophies]);
  const [selected, setSelected] = useState<Set<string>>(initialEarned);
  const [busy, setBusy] = useState(false);
  const [status, setStatus] = useState("");
  const [error, setError] = useState("");

  useEffect(() => {
    setSelected(initialEarned);
  }, [game.id, npwr, initialEarned]);

  if (!isPs4 && !npwr) return null;
  if (!npwr) {
    return (
      <details className="ps4-sync-box">
        <summary>PS4 Trophy Sync</summary>
        <p className="custom-note">Link a PS4 <code>NPWRxxxxx_00</code> set in the <strong>Custom</strong> tab to upload <code>trophy_local.db</code> or toggle earned trophies.</p>
      </details>
    );
  }

  const toggleId = (tid: string) => {
    setSelected(prev => {
      const next = new Set(prev);
      if (next.has(tid)) next.delete(tid);
      else next.add(tid);
      return next;
    });
  };

  async function saveManual() {
    if (!live || busy) return;
    setBusy(true);
    setError("");
    setStatus("");
    try {
      const earnedIds = Array.from(selected).sort();
      const res = await observedFetch(`/api/ps4-progress/${encodeURIComponent(npwr)}`, {
        method: "POST",
        headers: { "Content-Type": "application/json" },
        body: JSON.stringify({ source: "manual", earnedIds }),
      }, "ps4-progress-save");
      if (!res.ok) throw new Error(`HTTP ${res.status}`);
      setStatus(`Synced ${earnedIds.length} earned trophy(s) to /data/playhub/ps4_trophy_progress.json.`);
      onSynced?.();
    } catch {
      setError("Could not save PS4 trophy progress.");
    } finally {
      setBusy(false);
    }
  }

  async function resetSync() {
    if (!live || busy) return;
    setBusy(true);
    setError("");
    setStatus("");
    try {
      const res = await observedFetch(`/api/ps4-progress/${encodeURIComponent(npwr)}`, {
        method: "POST",
        headers: { "Content-Type": "application/json" },
        body: JSON.stringify({ reset: true }),
      }, "ps4-progress-reset");
      if (!res.ok) throw new Error(`HTTP ${res.status}`);
      setSelected(new Set());
      setStatus("Cleared manual PS4 trophy sync.");
      onSynced?.();
    } catch {
      setError("Could not reset PS4 trophy sync.");
    } finally {
      setBusy(false);
    }
  }

  async function onUploadDb(e: ChangeEvent<HTMLInputElement>) {
    const file = e.target.files?.[0];
    e.target.value = "";
    if (!file || !live || busy) return;
    if (file.size > 32 * 1024 * 1024) {
      setError("trophy_local.db exceeds 32 MiB limit.");
      return;
    }
    setBusy(true);
    setError("");
    setStatus("");
    try {
      const res = await observedFetch(`/api/ps4-progress/${encodeURIComponent(npwr)}/import-db`, {
        method: "POST",
        headers: { "Content-Type": "application/octet-stream" },
        body: file,
      }, "ps4-progress-import-db");
      const data = await res.json().catch(() => ({} as { earned?: number; total?: number; earnedIds?: string[]; error?: string }));
      if (!res.ok) throw new Error(data.error || `HTTP ${res.status}`);
      if (Array.isArray(data.earnedIds)) setSelected(new Set(data.earnedIds));
      setStatus(`Imported ${data.earned ?? data.earnedIds?.length ?? 0}${data.total ? `/${data.total}` : ""} unlocked trophies from trophy_local.db.`);
      onSynced?.();
    } catch (err) {
      setError(err instanceof Error ? err.message : "Could not import trophy_local.db.");
    } finally {
      setBusy(false);
    }
  }

  const hasUnknown = trophies.some(t => t.stateKnown === false);

  return (
    <details className="ps4-sync-box" open={hasUnknown || (isPs4 && trophies.length > 0 && game.earned === 0)}>
      <summary>PS4 Trophy Sync · <code>{npwr}</code></summary>
      <p className="custom-note">
        Upload a <code>trophy_local.db</code> file or toggle earned trophies from the loaded <code>TROPHY.TRP</code> catalog. Stored safely in <code>/data/playhub/ps4_trophy_progress.json</code> (included in Backup &amp; Restore).
      </p>
      {error && <p className="custom-error" role="alert">{error}</p>}
      {status && <p className="custom-ok" role="status">{status}</p>}
      <div className="ps4-sync-actions">
        <label className="secondary-btn ps4-sync-upload">
          Upload trophy_local.db
          <input type="file" accept=".db,application/octet-stream" hidden disabled={!live || busy} onChange={e => void onUploadDb(e)} />
        </label>
        {trophies.length > 0 && (
          <>
            <button type="button" className="secondary-btn" disabled={!live || busy} onClick={() => setSelected(new Set(trophies.map(t => t.id.slice(-4))))}>Select All</button>
            <button type="button" className="secondary-btn" disabled={!live || busy} onClick={() => setSelected(new Set())}>Clear</button>
            <button type="button" className="primary" disabled={!live || busy} onClick={() => void saveManual()}>
              {busy ? "Saving…" : `Save Sync (${selected.size}/${trophies.length})`}
            </button>
          </>
        )}
        <button type="button" className="secondary-btn" disabled={!live || busy} onClick={() => void resetSync()}>Reset</button>
      </div>
      {trophies.length > 0 && (
        <ul className="ps4-sync-list">
          {trophies.map(t => {
            const tid = t.id.slice(-4);
            const checked = selected.has(tid);
            return (
              <li key={t.id}>
                <label className="ps4-sync-item">
                  <input type="checkbox" checked={checked} disabled={!live || busy} onChange={() => toggleId(tid)} />
                  <span className="tier-tag" data-tier={t.tier}>{t.tier[0].toUpperCase()}</span>
                  <span className="ps4-sync-title">
                    <strong>{t.title}</strong>
                    {t.description && <small className="muted">{t.description}</small>}
                  </span>
                </label>
              </li>
            );
          })}
        </ul>
      )}
    </details>
  );
}
