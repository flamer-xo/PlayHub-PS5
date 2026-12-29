import {imageError,imageLoaded} from "./image-errors";
import {useAlbumMedia} from "./album-media";
import {DiagnosticsPage} from "./DiagnosticsPage";
import {CustomGamesManager} from "./CustomGames";
import {WrappedStudio} from "./WrappedStudio";
import {BackupPanel} from "./BackupPanel";
import {Ps4TrophySync} from "./Ps4TrophySync";
import {MediaPlayer} from "./MediaPlayer";
import {installDiagnostics,observedFetch,recordDiagnostic} from "./diagnostics";
import { WebLocale, WebLanguageSelect, useWebLanguage, useWebLocale, type WebLanguage, type Translate } from "./web-language";
import { TrophyBrowser, TrophyDetail, gameTrophiesLink, trophyLink } from "./TrophyPages";
import { useEffect, useLayoutEffect, useRef, useState, type FormEvent } from "react";
import { ControllerRepeater, sampleController } from "../../controller";
import { PlayHubMark } from "./PlayHubMark";
import type { Capture, Game, WebTrophy } from "./catalog";
import { getThemePalette, normalizeThemeId, normalizeThemeMode, tvThemes, type ThemeId, type ThemeMode } from "../../../trofy/themes";
import {
  formatPlaytime,
  normalizeCardShape,
  normalizeCoverStatsMode,
  normalizePlaytimeFormat,
  normalizeUiLayout,
  type CardShape,
  type CoverStatsMode,
  type PlaytimeFormat,
  type UiLayoutId,
} from "../../../trofy/ui-config";
import "./styles.css";

const icons = {
  network: "M3 4h18v15H3m0-5a5 5 0 0 1 5 5m-5-9a9 9 0 0 1 9 9M3 19h.01",
  home: "M3 10.5 12 3l9 7.5V21h-6v-7H9v7H3z",
  library: "M4 5h5v14H4z M12 5h3v14h-3z M18 6l3-1 3 13-3 1z",
  gallery: "M3 5h18v14H3z M3 16l5-5 4 4 3-3 6 5 M15.5 8.5h.01",
  arrow: "M4 12h15m-6-6 6 6-6 6",
  trophy: "M8 3h8v7a4 4 0 0 1-8 0z M8 5H4v2a4 4 0 0 0 4 4m8-6h4v2a4 4 0 0 1-4 4m-4 3v6m-4 1h8",
  check: "m5 12 4 4L19 6",
  back: "M20 12H5m6-6-6 6 6 6",
  person: "M16 8a4 4 0 1 1-8 0 4 4 0 0 1 8 0z M4 21v-1a6 6 0 0 1 6-6h4a6 6 0 0 1 6 6v1z",
  clock: "M12 22a10 10 0 1 0 0-20 10 10 0 0 0 0 20z M12 6v6l4 2",
  play: "m8 5 12 7-12 7z",
  download: "M12 3v12m-5-5 5 5 5-5M4 17v4h16v-4",
  close: "m6 6 12 12M18 6 6 18",
  search: "M10 17a7 7 0 1 0 0-14 7 7 0 0 0 0 14zm5-2 5 5",
  sun: "M12 8a4 4 0 1 0 0 8 4 4 0 0 0 0-8z M12 2v2m0 16v2M2 12h2m16 0h2M5 5l1.5 1.5m11 11L19 19M5 19l1.5-1.5m11-11L19 5",
  moon: "M20.9 13.35A9 9 0 0 1 10.65 3.1 9 9 0 1 0 20.9 13.35z",
  pencil: "M16.5 3.5a2.1 2.1 0 0 1 3 3L7 19l-4 1 1-4Z",
  plus: "M12 5v14M5 12h14",
  sparkle: "M12 3l2.2 5.8L20 11l-5.8 2.2L12 19l-2.2-5.8L4 11l5.8-2.2L12 3z",
  backup: "M12 3v11m0 0-4-4m4 4 4-4M4 17v2a2 2 0 0 0 2 2h12a2 2 0 0 0 2-2v-2",
};

export function Icon({ name }: { name: keyof typeof icons }) {
  return <svg aria-hidden="true" viewBox="0 0 24 24" fill="none" stroke="currentColor" strokeWidth="1.65" strokeLinecap="round" strokeLinejoin="round"><path d={icons[name]} /></svg>;
}

export function WebWordmark() {
  return <span className="web-wordmark">Play Hub<span className="web-edition"><span>Web</span></span></span>;
}

const pages = [
  { id: "inicio", label: "Início", shortLabel: "Home", icon: "home" },
  { id: "biblioteca", label: "Biblioteca", shortLabel: "Library", icon: "library" },
  { id: "custom", label: "Custom", shortLabel: "Custom", icon: "plus" },
  { id: "trofeus", label: "Troféus", shortLabel: "Trophies", icon: "trophy" },
  { id: "galeria", label: "Galeria", shortLabel: "Gallery", icon: "gallery" },
  { id: "wrapped", label: "Wrapped", shortLabel: "Wrapped", icon: "sparkle" },
  { id: "backup", label: "Backup", shortLabel: "Backup", icon: "backup" },
] as const;
type Page = typeof pages[number]["id"] | "trofeu" | "jogo" | "diagnostico";
type MediaFilter = "all" | Capture["kind"];
type Selection = { game: Game } | { capture: Capture };

function currentRoute(): {page: Page; game: string; id: string} {
  const [slug,query] = location.hash.slice(1).split("?",2);
  const page = slug === "trofeu" || slug === "jogo" || slug === "diagnostico" ? slug : pages.find(item => item.id === slug)?.id ?? "inicio";
  const params = new URLSearchParams(query);
  return {page,game:params.get("jogo") || "all",id:params.get("id") ?? ""};
}

function goToGallery(game: string) {
  location.hash = game === "all" ? "galeria" : `galeria?jogo=${encodeURIComponent(game)}`;
}

function useController() {
  useEffect(() => {
    const repeater = new ControllerRepeater();
    let frame = 0;
    function tick(now: number) {
      const pad = document.hasFocus() && Array.from(navigator.getGamepads?.() ?? []).find(Boolean);
      if (pad) {
        for (const key of repeater.step(sampleController(pad), now)) {
          const dialog = document.querySelector<HTMLDialogElement>("dialog[open]");
          const focused = document.activeElement;
          if (key === "Escape") dialog?.close();
          if (key === "Enter" && focused instanceof HTMLElement && focused.matches("button, a")) focused.click();
          if (key.startsWith("Arrow")) {
            const controls = Array.from((dialog ?? document).querySelectorAll<HTMLElement>("a[href], button, input, select, video[controls]"))
              .filter(element => element.getClientRects().length > 0);
            const index = controls.findIndex(element => element === focused);
            const step = key === "ArrowLeft" || key === "ArrowUp" ? -1 : 1;
            controls[index < 0 ? 0 : (index + step + controls.length) % controls.length]?.focus();
          }
        }
      } else repeater.reset();
      frame = requestAnimationFrame(tick);
    }
    frame = requestAnimationFrame(tick);
    return () => cancelAnimationFrame(frame);
  }, []);
}

function Progress({ game, percent = false }: { game: Game; percent?: boolean }) {
  const { t, language } = useWebLocale();
  if (!game.total) return <p className="muted">{t("Troféus indisponíveis")}</p>;
  const completion = Math.round(game.earned / game.total * 100);
  return <div className="progress">
    <span className="stitch-progress-label"><strong>{t("{count}% concluído", { count: completion })}</strong><span>{t("{earned}/{total} troféus", game)}</span></span>
    <progress max={game.total} value={game.earned} aria-label={t("Troféus de {game}", { game: game.title })} /><span className="progress-count">{percent ? `${completion}%` : `${game.earned}/${game.total}`}</span>
  </div>;
}

const formatHours = (hours: number, language: WebLanguage, fmt: PlaytimeFormat = "human") => {
  const totalMin = Math.round(Math.max(0, hours) * 60);
  if (fmt === "human") return formatPlaytime(totalMin, "human");
  const h = Math.floor(totalMin / 60);
  const m = totalMin % 60;
  if (!m) return `${new Intl.NumberFormat(language).format(h)} h`;
  return h ? `${new Intl.NumberFormat(language).format(h)} h ${m} min` : `${m} min`;
};
const hoursLabel = (game: Game, language: WebLanguage, t: Translate, fmt: PlaytimeFormat = "human") => game.timeKnown === false ? t("Tempo indisponível") : t("{time} jogadas", { time: formatHours(game.hours, language, fmt) });

function GameCard({ game, open, playtimeFormat = "human" }: { game: Game; open: () => void; playtimeFormat?: PlaytimeFormat }) {
  const { t, language } = useWebLocale();
  return <button className="game-card" onClick={open}>
    <div className="game-art"><img src={game.art} alt="" loading="lazy" onLoad={imageLoaded} onError={imageError} />{game.platinum && <span className="platinum"><Icon name="trophy" /> {t("Platina")}</span>}</div>
    <div className="card-body">
      <span className="eyebrow">{t(game.genre)}</span>
      <span className="card-title"><span className="truncate">{game.title}</span><Icon name="arrow" /></span>
      <span className="game-time"><Icon name="clock" /> {hoursLabel(game, language, t, playtimeFormat)}</span>
      <Progress game={game} />
    </div>
  </button>;
}

function isHdrCapture(capture: Capture): boolean {
  return Boolean(capture.hdr || capture.format === "jxr" || /\.jxr$/i.test(capture.fileName));
}

function CaptureImage({ capture, className, alt = "" }: { capture: Capture; className?: string; alt?: string }) {
  const [failed, setFailed] = useState(false);
  const hdr = isHdrCapture(capture);
  useEffect(() => { setFailed(false); }, [capture.id, capture.preview]);
  if (hdr || failed) {
    return <div className={className ? `${className} hdr-fallback` : "hdr-fallback"} style={{ display: "flex", flexDirection: "column", alignItems: "center", justifyContent: "center", gap: "6px", width: "100%", height: "100%", minHeight: "140px", padding: "12px", textAlign: "center", background: "var(--art)", color: "var(--ink)", opacity: 0.94 }}>
      <Icon name="gallery" />
      <strong>{hdr ? "HDR · .jxr" : capture.kind === "video" ? "Video Clip" : "Preview unavailable"}</strong>
      <small>{hdr ? "Download to view full HDR" : capture.fileName}</small>
    </div>;
  }
  return <img className={className} src={capture.preview} alt={alt} loading="lazy"
    onLoad={imageLoaded}
    onError={() => setFailed(true)} />;
}

function CaptureCard({ capture, gameTitle, open, redesign }: { capture: Capture; gameTitle?: string; open: () => void; redesign: boolean }) {
  const { t, language } = useWebLocale();
  const hdr = isHdrCapture(capture);
  return <button className="capture-card" onClick={open}>
    <div className="capture-art">
      <CaptureImage capture={capture} />
      <span className="media-tag"><Icon name={capture.kind === "video" ? "play" : "gallery"} />{capture.kind === "video" ? capture.duration ?? t("Clipe") : hdr ? "HDR .jxr" : t("Foto")}</span>
    </div>
    <div className="card-body"><span className="card-title truncate">{t(capture.title)}</span>{redesign ? <>
      {gameTitle && <span className="muted truncate">{gameTitle}</span>}
      <span className="game-time"><Icon name="clock" /> {dateLabel(capture.date, language)}</span>
    </> : <span className="muted truncate">{gameTitle ? `${gameTitle} · ` : ""}{dateLabel(capture.date, language)}</span>}</div>
  </button>;
}

const trophyTiers = [
  ["platinum", "Platina"], ["gold", "Ouro"], ["silver", "Prata"], ["bronze", "Bronze"],
] as const;
const tierLabels = Object.fromEntries(trophyTiers);
const unlocked = (trophy: WebTrophy) => trophy.stateKnown !== false && trophy.earned;
const pending = (trophy: WebTrophy) => trophy.stateKnown !== false && !trophy.earned;
const dateLabel = (date: string, language: WebLanguage) => Number.isFinite(Date.parse(date)) ? new Intl.DateTimeFormat(language, { dateStyle: "medium", timeZone: "UTC" }).format(new Date(date)) : date;

function TrophyBreakdown({ trophies, counts }: { trophies: readonly WebTrophy[]; counts?: Game["trophyCounts"] }) {
  const { t } = useWebLocale();
  const earned = trophies.filter(unlocked);
  const useCounts = earned.length === 0 && counts;
  return <div className="trophy-tiers" aria-label={t("Troféus conquistados por categoria")}>
    {trophyTiers.map(([tier, label]) => <div className="tier-tile" data-tier={tier} key={tier}>
      <Icon name="trophy" /><strong>{useCounts ? (counts?.[tier] ?? 0) : earned.filter(trophy => trophy.tier === tier).length}</strong><span>{t(label)}</span>
    </div>)}
  </div>;
}

function TrophyList({ trophies }: { trophies: readonly WebTrophy[] }) {
  const { t, language } = useWebLocale();
  const [filter, setFilter] = useState<"earned" | "pending" | "hidden" | "all">("earned");
  const earned = trophies.filter(unlocked).sort((a, b) => (b.earnedAt ?? "").localeCompare(a.earnedAt ?? ""));
  const waiting = trophies.filter(pending);
  const hiddenList = trophies.filter(trophy => Boolean(trophy.hidden));
  const unknownList = trophies.filter(trophy => trophy.stateKnown === false);
  const rows = filter === "all" ? [...earned, ...waiting, ...unknownList]
    : filter === "earned" ? earned
    : filter === "hidden" ? hiddenList
    : waiting;
  return <section className="trophy-list" aria-labelledby="trophy-list-heading">
    <div className="trophy-list-header">
      <h3 id="trophy-list-heading">{t("Relação de troféus")}</h3>
      <div className="filters" role="group" aria-label={t("Filtrar troféus")}>
        <button aria-pressed={filter === "earned"} onClick={() => setFilter("earned")}>{t("Conquistados")} ({earned.length})</button>
        <button aria-pressed={filter === "pending"} onClick={() => setFilter("pending")}>{t("Pendentes")} ({waiting.length})</button>
        {hiddenList.length > 0 && <button aria-pressed={filter === "hidden"} onClick={() => setFilter("hidden")}>Hidden ({hiddenList.length})</button>}
        <button aria-pressed={filter === "all"} onClick={() => setFilter("all")}>{t("Todas")} ({trophies.length})</button>
      </div>
    </div>
    {unknownList.length > 0 && <p className="muted">{unknownList.length} trophy state(s) could not be verified from TRPTITLE.DAT.</p>}
    {rows.length ? <ul>{rows.map(trophy => <li key={trophy.id}>
      <span className="tier-tile" data-tier={trophy.tier}>{trophy.icon ? <img src={trophy.icon} alt="" loading="lazy" onLoad={imageLoaded} onError={imageError} /> : <Icon name="trophy" />}</span>
      <div><a className="trophy-title-link" href={trophyLink(trophy.id)}><strong>{trophy.title}</strong></a><span className="tier-tag" data-tier={trophy.tier}>{t(tierLabels[trophy.tier])}</span>{trophy.hidden && <span className="tier-tag">Hidden</span>}
        {trophy.description && <p>{trophy.description}</p>}
        <small>{trophy.stateKnown === false ? t("Estado indisponível") : trophy.earned
          ? trophy.earnedAt ? t("Conquistado em {date}", { date: dateLabel(trophy.earnedAt, language) }) : t("Conquistado") : t("A conquistar")}</small>
      </div>
      {unlocked(trophy) && <Icon name="check" />}
    </li>)}</ul> : <p className="empty">{t("Nenhum troféu neste filtro.")}</p>}
  </section>;
}

export function MediaDownload({ capture, live, original = false }: {
  capture: Capture; live: boolean; original?: boolean;
}) {
  const {t}=useWebLocale();
  const label=original?t("Baixar original"):capture.kind==="video"?t("Baixar clipe"):t("Baixar foto");
  const href=live?`/api/download/${encodeURIComponent(capture.id)}`:capture.downloadSource??capture.source;
  return <a className="primary" href={href} download={capture.fileName}
    onClick={live ? () => recordDiagnostic("DOWNLOAD_REQUESTED", "download") : undefined}>
    <Icon name="download"/>{label}
  </a>;
}

function EditableGameTitle({ game, heading, id, live, onRenamed }: {
  game: Game; heading: "h1" | "h2"; id?: string; live: boolean; onRenamed?: (gameId: string, title: string) => void;
}) {
  const { t } = useWebLocale();
  const [editing, setEditing] = useState(false);
  const [draft, setDraft] = useState("");
  const [saving, setSaving] = useState(false);
  const [error, setError] = useState("");
  const canEdit = live && Boolean(game.titleEditable) && Boolean(onRenamed);
  useEffect(() => { setEditing(false); setError(""); }, [game.id]);

  function startEdit() {
    setDraft(game.title === game.id ? "" : game.title);
    setError("");
    setEditing(true);
  }

  async function submit(event: FormEvent) {
    event.preventDefault();
    if (saving) return;
    setSaving(true);
    setError("");
    try {
      const response = await observedFetch(
        `/api/game-title/${encodeURIComponent(game.id)}`,
        {
          method: "POST",
          headers: { "Content-Type": "application/json" },
          body: JSON.stringify({ title: draft.trim() }),
        },
        "rename-game",
      );
      if (!response.ok) throw new Error("Rename failed");
      const data: { title?: string } = await response.json();
      const nextTitle = typeof data.title === "string" && data.title.trim() ? data.title.trim() : game.id;
      onRenamed?.(game.id, nextTitle);
      setEditing(false);
    } catch {
      setError(t("Não foi possível salvar o nome."));
    } finally {
      setSaving(false);
    }
  }

  if (editing) {
    return <form className="game-title-editor" onSubmit={submit}>
      <input
        type="text"
        value={draft}
        onChange={event => setDraft(event.target.value)}
        placeholder={t("Nome do jogo")}
        maxLength={120}
        disabled={saving}
        autoFocus
        onKeyDown={event => { if (event.key === "Escape") { event.stopPropagation(); setEditing(false); } }}
        aria-label={t("Nome do jogo")}
      />
      <div className="game-title-editor-actions">
        <button type="submit" className="primary" disabled={saving}>{t("Salvar")}</button>
        <button type="button" className="secondary-btn" disabled={saving} onClick={() => setEditing(false)}>{t("Cancelar")}</button>
      </div>
      {error && <p className="game-title-error" role="alert">{error}</p>}
    </form>;
  }

  return <div className="game-title-row">
    {heading === "h1" ? <h1 id={id}>{game.title}</h1> : <h2 id={id}>{game.title}</h2>}
    {canEdit && <button type="button" className="title-edit-btn" onClick={startEdit} aria-label={t("Editar nome do jogo")} title={t("Editar nome do jogo")}>
      <Icon name="pencil" />
    </button>}
  </div>;
}

function PlaytimeEditor({ game, live, playtimeFormat = "human", onSaved }: { game: Game; live: boolean; playtimeFormat?: PlaytimeFormat; onSaved?: () => void }) {
  const curMin = game.timeKnown === false ? 0 : Math.round(Math.max(0, game.hours) * 60);
  const [hours, setHours] = useState(String(Math.floor(curMin / 60)));
  const [mins, setMins] = useState(String(curMin % 60));
  const [busy, setBusy] = useState(false);
  const [msg, setMsg] = useState("");
  useEffect(() => {
    const nextMin = game.timeKnown === false ? 0 : Math.round(Math.max(0, game.hours) * 60);
    setHours(String(Math.floor(nextMin / 60)));
    setMins(String(nextMin % 60));
    setMsg("");
  }, [game.id, game.hours, game.timeKnown]);
  if (!live) return null;
  async function save(reset: boolean) {
    setBusy(true);
    setMsg("");
    const total = Math.min(6000000, Math.max(0, (parseInt(hours || "0", 10) || 0) * 60 + (parseInt(mins || "0", 10) || 0)));
    try {
      const res = await observedFetch(`/api/playtime/${encodeURIComponent(game.id)}`, {
        method: "POST",
        headers: { "Content-Type": "application/json" },
        body: JSON.stringify(reset ? { reset: true } : { minutes: total }),
      }, reset ? "playtime-reset" : "playtime-save");
      if (!res.ok) throw new Error(`HTTP ${res.status}`);
      setMsg(reset ? "Reset to system playtime." : "Playtime saved.");
      onSaved?.();
    } catch {
      setMsg("Could not save playtime.");
    } finally {
      setBusy(false);
    }
  }
  const previewMinutes = Math.max(0, (parseInt(hours || "0", 10) || 0) * 60 + (parseInt(mins || "0", 10) || 0));
  return <div className="playtime-inline">
    <label>Playtime (Hours) <input type="number" min={0} max={99999} value={hours} placeholder="e.g. 188" disabled={busy} onChange={e => setHours(e.target.value)} /></label>
    <label>Min (optional) <input type="number" min={0} max={59} value={mins} placeholder="0" disabled={busy} onChange={e => setMins(e.target.value)} /></label>
    <button type="button" className="secondary-btn" disabled={busy} onClick={() => void save(false)}>Save</button>
    {!game.custom && <button type="button" className="secondary-btn" disabled={busy} onClick={() => void save(true)}>Reset to System Playtime</button>}
    <small className="muted playtime-preview">Preview: {formatPlaytime(previewMinutes, playtimeFormat)}</small>
    {msg && <small>{msg}</small>}
  </div>;
}

function Details({ selection, captureGameTitle, trophies, mediaCount, close, showGallery, redesign, live, playtimeFormat = "human", onGameTitleChange, onCatalogRefresh }: {
  selection: Selection; captureGameTitle?: string; trophies: readonly WebTrophy[]; mediaCount: number;
  close: () => void; showGallery: (id: string) => void; redesign: boolean; live: boolean; playtimeFormat?: PlaytimeFormat;
  onGameTitleChange?: (gameId: string, title: string) => void; onCatalogRefresh?: () => void;
}) {
  const { t, language } = useWebLocale();
  const ref = useRef<HTMLDialogElement>(null);
  useEffect(() => { ref.current?.showModal(); }, []);
  return <dialog ref={ref} onClose={close} aria-labelledby="detail-title" className={"capture" in selection ? "media-viewer" : "game-viewer"}>
    <button className="close" onClick={() => ref.current?.close()} aria-label={t("Fechar")} autoFocus><Icon name={redesign ? "back" : "close"} /></button>
    {redesign && <p className="viewer-label">{"capture" in selection ? selection.capture.kind === "video" ? t("Clipe de vídeo") : t("Captura de tela") : t("Detalhes do jogo")}</p>}
    {"capture" in selection ? <>
      {selection.capture.kind === "video"
        ? <MediaPlayer capture={selection.capture}/>
        : <CaptureImage className="dialog-photo" capture={selection.capture} alt={t(selection.capture.title)} />}
      <div className="dialog-body">
        <div><p className="eyebrow">{captureGameTitle}</p><h2 id="detail-title">{t(selection.capture.title)}</h2><p className="muted">{dateLabel(selection.capture.date, language)}</p>
          {trophies.map(trophy => <a className="linked-trophy" key={trophy.id} href={trophyLink(trophy.id)}><span className="tier-tile" data-tier={trophy.tier}><Icon name="trophy" /></span><div><small>{t("Troféu vinculado")}</small><strong>{trophy.title} · {t(tierLabels[trophy.tier])}</strong></div></a>)}
        </div>
        <MediaDownload key={selection.capture.id} capture={selection.capture} live={live} original={redesign} />
      </div>
    </> : <>
      <div className="game-hero-banner">
        {(selection.game.background || selection.game.art) && <img className="game-hero-bg" src={selection.game.background || selection.game.art} alt="" onLoad={imageLoaded} onError={imageError} />}
      </div>
      <div className="dialog-body game-details game-details-hero">
        <div className="game-detail-heading">
          <div className="game-detail-art"><img src={selection.game.art} alt="" onLoad={imageLoaded} onError={imageError} /></div>
          <div><p className="eyebrow">{[t(selection.game.genre), selection.game.platform, selection.game.custom ? "Custom" : ""].filter(Boolean).join(" · ")}</p>
            <EditableGameTitle game={selection.game} heading="h2" id="detail-title" live={live} onRenamed={onGameTitleChange} />
            {(!selection.game.platform || selection.game.custom) && selection.game.description && <p className="muted">{t(selection.game.description)}</p>}</div>
        </div>
        <div className="game-stat-panel">
          {redesign && <h3>{t("Estatísticas gerais")}</h3>}
          <div className="game-metrics"><span><Icon name="clock" /> {hoursLabel(selection.game, language, t, playtimeFormat)}{selection.game.playtimeOverridden ? " (edited)" : ""}</span>{selection.game.total>0&&<span><Icon name="trophy" /> {t("{earned} de {total} troféus", selection.game)}</span>}</div>
          <PlaytimeEditor game={selection.game} live={live} playtimeFormat={playtimeFormat} onSaved={onCatalogRefresh} />
          <Progress game={selection.game} percent />
          {(trophies.length > 0 || selection.game.trophyCounts) && <TrophyBreakdown trophies={trophies} counts={selection.game.trophyCounts} />}
        </div>
        {(!selection.game.custom || selection.game.total > 0 || selection.game.linkedCaptureTitleId || mediaCount > 0) && <div className="game-detail-actions">
          {(!selection.game.custom || Boolean(selection.game.linkedCaptureTitleId) || mediaCount > 0) && <button className={redesign ? "detail-gallery" : "primary"} onClick={() => showGallery(selection.game.id)}><Icon name="gallery" /> {t("Ver mídias do jogo")}{redesign && <span>{mediaCount} {mediaCount === 1 ? t("captura") : t("capturas")}</span>}</button>}
          {(!selection.game.custom || selection.game.total > 0) && <a className="secondary-btn" href={gameTrophiesLink(selection.game.id)}><Icon name="trophy" /> {t("Ver todos os troféus")}</a>}
        </div>}
        {trophies.length ? <TrophyList trophies={trophies} /> : selection.game.custom ? <p className="empty">{selection.game.linked_npwr ? "No trophy progress found for linked NPWR ID." : "Custom game slot (view-only)."}</p> : redesign && <p className="empty">{t("Lista de troféus indisponível para este jogo.")}</p>}
        <Ps4TrophySync game={selection.game} trophies={trophies} live={live} onSynced={onCatalogRefresh} />
      </div>
    </>}
  </dialog>;
}

export interface WebCatalog {
  games: readonly Game[];
  captures: readonly Capture[];
  trophies?: readonly WebTrophy[];
  heroSrcSet?: string;
  demo?: boolean;
}

type CapturePage = { captures: Capture[]; next: string };
type CaptureState = { game: string; captures: Capture[]; next: string; status: "loading" | "ready" | "error" };

type AppProps = { catalog: WebCatalog; redesign?: boolean; live?: boolean; onGameTitleChange?: (gameId: string, title: string) => void; onCatalogRefresh?: () => void };

export function App(props: AppProps) {
  useEffect(installDiagnostics,[]);
  const locale = useWebLanguage();
  return <LocalizedApp {...props} locale={locale} />;
}

export function LocalizedApp({ catalog, redesign = false, live = false, locale, onGameTitleChange, onCatalogRefresh }: AppProps & {
  locale: ReturnType<typeof useWebLanguage>;
}) {
  const { t, language, setLanguage } = locale;
  const { games, captures, heroSrcSet, demo } = catalog;
  const [route, setRoute] = useState(currentRoute);
  const {page,game:gameFilter}=route;
  const routeKey = `${page}:${route.id}:${gameFilter}`;
  const activeNav = page === "trofeu" ? "trofeus" : page === "jogo" ? "biblioteca" : page;
  const [visited, setVisited] = useState(() => new Set([page]));
  const [themeId, setThemeId] = useState<ThemeId>(() => {
    try {
      const saved = localStorage.getItem("trofy-tv-theme");
      if (saved) return normalizeThemeId(saved);
    } catch {}
    return document.documentElement.dataset.theme === "light" ? "frost" : "blue";
  });
  const [themeMode, setThemeMode] = useState<ThemeMode>(() => {
    try {
      const savedMode = localStorage.getItem("trofy-theme-mode");
      if (savedMode === "dark" || savedMode === "light") return savedMode;
    } catch {}
    return tvThemes[themeId]?.isLight ? "light" : "dark";
  });
  const [uiLayout, setUiLayout] = useState<UiLayoutId>(() => {
    try { return normalizeUiLayout(localStorage.getItem("trofy-ui-layout")); } catch { return "classic"; }
  });
  const [playtimeFormat, setPlaytimeFormat] = useState<PlaytimeFormat>(() => {
    try { return normalizePlaytimeFormat(localStorage.getItem("trofy-playtime-format")); } catch { return "human"; }
  });
  const [cardShape, setCardShape] = useState<CardShape>(() => {
    try { return normalizeCardShape(localStorage.getItem("trofy-card-shape")); } catch { return "rounded"; }
  });
  const [coverStatsMode, setCoverStatsMode] = useState<CoverStatsMode>(() => {
    try { return normalizeCoverStatsMode(localStorage.getItem("trofy-cover-stats")); } catch { return "always"; }
  });
  const [includeAllProfiles, setIncludeAllProfiles] = useState(true);
  const themePalette = getThemePalette(themeId, themeMode);
  const theme: "light" | "dark" = themeMode;
  const [query, setQuery] = useState("");
  const [sort, setSort] = useState<"recent" | "hours" | "title" | "trophies">("recent");
  const [media, setMedia] = useState<MediaFilter>("all");
  const [selection, setSelection] = useState<Selection | null>(null);
  const [profileAvatarUrl, setProfileAvatarUrl] = useState("");
  const content = useRef<HTMLElement>(null);
  const scroll = useRef<Record<string, number>>({});
  const trophyReturn = useRef("#trofeus");
  const gameReturn = useRef("#biblioteca");
  const trophyGameFilter = useRef(page === "trofeus" ? gameFilter : "all");
  if (page === "trofeus") trophyGameFilter.current = gameFilter;
  const isUnlinked = gameFilter === "_unlinked";
  const requestedGame = live && page === "galeria"
    ? (isUnlinked ? "_unlinked" : gameFilter !== "all" && games.some(game => game.id === gameFilter) ? gameFilter : "")
    : "";
  const album=useAlbumMedia(requestedGame,isUnlinked?[]:captures,!!requestedGame,media==="video");
  const activeCaptures=requestedGame?album:undefined;
  useController();
  useEffect(() => {
    if (!live || demo) return;
    let active = true;
    const syncPrefs = () => {
      observedFetch("/api/preferences", { cache: "no-store" }, "prefs-get")
        .then(res => res.ok ? res.json() : null)
        .then((data: { theme?: string; themeMode?: string; uiLayout?: string; playtimeFormat?: string; cardShape?: string; coverStatsMode?: string; includeAllProfiles?: boolean } | null) => {
          if (!active || !data) return;
          const nextTheme = typeof data.theme === "string" ? normalizeThemeId(data.theme) : undefined;
          if (nextTheme) {
            setThemeId(nextTheme);
            try { localStorage.setItem("trofy-tv-theme", nextTheme); } catch {}
          }
          if (data.themeMode === "dark" || data.themeMode === "light") {
            const nextMode = normalizeThemeMode(data.themeMode, nextTheme ?? themeId);
            setThemeMode(nextMode);
            try {
              localStorage.setItem("trofy-theme-mode", nextMode);
              localStorage.setItem(redesign ? "trofy-web-stitch-theme" : "trofy-web-theme", nextMode);
            } catch {}
          }
          if (typeof data.uiLayout === "string") {
            const nextLayout = normalizeUiLayout(data.uiLayout);
            setUiLayout(nextLayout);
            try { localStorage.setItem("trofy-ui-layout", nextLayout); } catch {}
          }
          if (typeof data.playtimeFormat === "string") {
            const nextFmt = normalizePlaytimeFormat(data.playtimeFormat);
            setPlaytimeFormat(nextFmt);
            try { localStorage.setItem("trofy-playtime-format", nextFmt); } catch {}
          }
          if (typeof data.cardShape === "string") {
            const nextShape = normalizeCardShape(data.cardShape);
            setCardShape(nextShape);
            try { localStorage.setItem("trofy-card-shape", nextShape); } catch {}
          }
          if (typeof data.coverStatsMode === "string") {
            const nextStats = normalizeCoverStatsMode(data.coverStatsMode);
            setCoverStatsMode(nextStats);
            try { localStorage.setItem("trofy-cover-stats", nextStats); } catch {}
          }
          if (typeof data.includeAllProfiles === "boolean") {
            setIncludeAllProfiles(data.includeAllProfiles);
          }
        })
        .catch(() => {});
      observedFetch("/api/profile-avatar/meta", { cache: "no-store" }, "profile-avatar-meta")
        .then(res => res.ok ? res.json() : null)
        .then((meta: { hasAvatar?: boolean; rev?: string } | null) => {
          if (!active || !meta) return;
          if (!meta.hasAvatar) { setProfileAvatarUrl(""); return; }
          let h = 2166136261;
          const rev = typeof meta.rev === "string" ? meta.rev : "";
          for (let i = 0; i < rev.length; i++) { h ^= rev.charCodeAt(i); h = Math.imul(h, 16777619); }
          const v = (h >>> 0).toString(16).padStart(8, "0");
          setProfileAvatarUrl(`/api/profile-avatar?v=${v}`);
        })
        .catch(() => {});
    };
    syncPrefs();
    const onVisible = () => { if (document.visibilityState === "visible") syncPrefs(); };
    window.addEventListener("focus", syncPrefs);
    document.addEventListener("visibilitychange", onVisible);
    return () => {
      active = false;
      window.removeEventListener("focus", syncPrefs);
      document.removeEventListener("visibilitychange", onVisible);
    };
  }, [live, demo, redesign]);
  useLayoutEffect(() => {
    const main = content.current;
    const scroller = main && getComputedStyle(main).overflowY === "auto" ? main : document.scrollingElement;
    scroller?.scrollTo(0, scroll.current[routeKey] ?? 0);
  }, [routeKey]);
  useLayoutEffect(() => {
    const el = document.documentElement;
    el.dataset.theme = theme;
    el.dataset.tvTheme = themeId;
    el.dataset.uiLayout = uiLayout;
    el.dataset.cardShape = cardShape;
    el.dataset.coverStats = coverStatsMode;
    el.style.setProperty("--bg", themePalette.bg);
    el.style.setProperty("--header", themePalette.card);
    el.style.setProperty("--panel", themePalette.card);
    el.style.setProperty("--ink", themePalette.ink);
    el.style.setProperty("--muted", themePalette.muted);
    el.style.setProperty("--line", themePalette.line);
    el.style.setProperty("--accent", themePalette.accent);
    el.style.setProperty("--active", themePalette.banner);
    el.style.setProperty("--art", themePalette.soft);
    el.style.setProperty("--action", themePalette.accent);
    el.style.setProperty("--on-accent", themePalette.onAccent);
    el.style.setProperty("--side", themePalette.side);
    el.style.setProperty("--soft", themePalette.soft);
    document.querySelector('meta[name="theme-color"]')?.setAttribute("content", themePalette.bg);
  }, [theme, themeId, themePalette, uiLayout, cardShape, coverStatsMode]);
  useEffect(() => {
    function update() {
      const next = currentRoute();
      const main = content.current;
      const scroller = main && getComputedStyle(main).overflowY === "auto" ? main : document.scrollingElement;
      scroll.current[routeKey] = scroller?.scrollTop ?? 0;
      if (next.page === "trofeu" && page === "trofeus") trophyReturn.current = gameFilter === "all" ? "#trofeus" : gameTrophiesLink(gameFilter);
      if (next.page === "jogo") gameReturn.current = page === "trofeu" ? trophyLink(route.id) : "#biblioteca";
      if (next.page !== page || next.id !== route.id || next.game !== gameFilter) setSelection(null);
      setVisited(previous => previous.has(next.page) ? previous : new Set([...previous, next.page]));
      setRoute(next);
    }
    window.addEventListener("hashchange", update);
    return () => window.removeEventListener("hashchange", update);
  }, [page, gameFilter, route.id, routeKey]);
  function persistPref(body: Record<string, unknown>, label: string) {
    if (live && !demo) {
      void observedFetch("/api/preferences", {
        method: "POST",
        headers: { "Content-Type": "application/json" },
        body: JSON.stringify(body),
      }, label).catch(() => {});
    }
  }
  function selectTheme(next: ThemeId) {
    setThemeId(next);
    try { localStorage.setItem("trofy-tv-theme", next); } catch {}
    persistPref({ theme: next }, "prefs-theme");
  }
  function selectThemeMode(next: ThemeMode) {
    setThemeMode(next);
    try {
      localStorage.setItem("trofy-theme-mode", next);
      localStorage.setItem(redesign ? "trofy-web-stitch-theme" : "trofy-web-theme", next);
    } catch {}
    persistPref({ themeMode: next }, "prefs-theme-mode");
  }
  function selectUiLayout(next: UiLayoutId) {
    setUiLayout(next);
    try { localStorage.setItem("trofy-ui-layout", next); } catch {}
    persistPref({ uiLayout: next }, "prefs-ui-layout");
  }
  function selectPlaytimeFormat(next: PlaytimeFormat) {
    setPlaytimeFormat(next);
    try { localStorage.setItem("trofy-playtime-format", next); } catch {}
    persistPref({ playtimeFormat: next }, "prefs-playtime-format");
  }
  function selectCardShape(next: CardShape) {
    setCardShape(next);
    try { localStorage.setItem("trofy-card-shape", next); } catch {}
    persistPref({ cardShape: next }, "prefs-card-shape");
  }
  function selectCoverStatsMode(next: CoverStatsMode) {
    setCoverStatsMode(next);
    try { localStorage.setItem("trofy-cover-stats", next); } catch {}
    persistPref({ coverStatsMode: next }, "prefs-cover-stats");
  }
  function toggleAllProfiles(next: boolean) {
    setIncludeAllProfiles(next);
    if (live && !demo) {
      void observedFetch("/api/preferences", {
        method: "POST",
        headers: { "Content-Type": "application/json" },
        body: JSON.stringify({ includeAllProfiles: next }),
      }, "prefs-profiles").then(() => onCatalogRefresh?.()).catch(() => {});
    }
  }
  function toggleTheme() {
    selectThemeMode(themeMode === "dark" ? "light" : "dark");
  }
  const lastPlayed = games.filter(game => /^\d{4}-\d{2}-\d{2}/.test(game.lastPlayed ?? ""))
    .sort((a, b) => (b.lastPlayed ?? "").localeCompare(a.lastPlayed ?? ""))[0];
  const featured = lastPlayed ?? games[0];
  const heroTitle = lastPlayed || demo ? t("Último jogo") : t("Jogo em destaque");
  const visibleGames = games.filter(game => game.title.toLocaleLowerCase(language).includes(query.trim().toLocaleLowerCase(language)));
  if (sort === "recent") visibleGames.sort((a, b) => {
    const ad = /^\d{4}-\d{2}-\d{2}/.test(a.lastPlayed ?? "") ? a.lastPlayed! : "";
    const bd = /^\d{4}-\d{2}-\d{2}/.test(b.lastPlayed ?? "") ? b.lastPlayed! : "";
    if (ad !== bd) return bd.localeCompare(ad);
    if (a.custom && b.custom) return (a.order ?? 0) - (b.order ?? 0);
    return 0;
  });
  if (sort === "hours") visibleGames.sort((a, b) => (b.timeKnown === false ? -1 : b.hours) - (a.timeKnown === false ? -1 : a.hours));
  if (sort === "title") visibleGames.sort((a, b) => a.title.localeCompare(b.title, language));
  if (sort === "trophies") visibleGames.sort((a, b) => b.earned - a.earned);
  const capturesForGame = requestedGame ? activeCaptures?.captures ?? [] : isUnlinked ? [] : captures.filter(capture => gameFilter === "all" || gameFilter === capture.gameId);
  const visibleCaptures = capturesForGame.filter(capture => media === "all" || media === capture.kind);
  const knownTimes = games.filter(game => game.timeKnown !== false && Number.isFinite(game.hours));
  const totalHours = knownTimes.length ? formatHours(knownTimes.reduce((total, game) => total + game.hours, 0), language, playtimeFormat) : "—";
  const totalTrophies = games.reduce((total, game) => total + (game.trophyDuplicate ? 0 : game.earned), 0);
  const gameTitles = new Map(games.map(game => [game.id, game.title]));
  const captureLabel = (gameId: string) => gameId === "_unlinked" ? t("Fora de jogos") : gameTitles.get(gameId);
  const renderCapture = (capture: Capture) => <CaptureCard key={capture.id} capture={capture} redesign={redesign} gameTitle={captureLabel(capture.gameId)} open={() => setSelection({ capture })} />;
  const trophies = catalog.trophies ?? [];
  const openedTrophy = trophies.find(trophy => trophy.id === route.id);
  const openedGame = games.find(game => game.id === (page === "trofeu" ? openedTrophy?.gameId : route.id));
  const featuredTrophy = trophies.filter(trophy => trophy.gameId === featured?.id && unlocked(trophy) && trophy.earnedAt)
    .sort((a, b) => (b.earnedAt ?? "").localeCompare(a.earnedAt ?? ""))[0];
  const latest = captures.slice(0, 3);
  const selectionTrophies = selection
    ? "game" in selection ? trophies.filter(trophy => trophy.gameId === selection.game.id)
      : trophies.filter(trophy => trophy.gameId === selection.capture.gameId && selection.capture.trophyIds?.includes(trophy.id))
    : [];

  return <WebLocale.Provider value={{t, language}}>
    <header className={redesign ? "site-header" : "site-header app-header"}><div className="header-inner">
      <a className="brand" href="#inicio" aria-label={t("Play Hub Web · Início")}><PlayHubMark size={38} />{redesign
        ? <span className="section-brand"><small>{demo ? t("Play Hub Web · Demonstração") : "Play Hub Web"}</small>{t(pages.find(item => item.id === page)?.label ?? "")}</span>
        : <WebWordmark />}</a>
      <nav className="navigation" aria-label={t("Navegação principal")}>
        {pages.map(item => <a key={item.id} href={`#${item.id}`} aria-current={activeNav === item.id ? "page" : undefined} title={t(item.label)}><Icon name={item.icon} /><span className="nav-label-full">{t(item.label)}</span><span className="nav-label-short">{item.shortLabel}</span></a>)}
      </nav>
      <div className="header-tools">
        <WebLanguageSelect language={language} setLanguage={setLanguage} t={t} />
        {demo && !redesign && <span className="demo"><i /> {t("Demonstração")}</span>}
        <button className="theme-toggle" onClick={toggleTheme} title={`${themePalette.name} · ${themeMode === "dark" ? "Dark" : "Light"} mode`} aria-label={`Switch to ${themeMode === "dark" ? "light" : "dark"} mode (current: ${themePalette.name} ${themeMode})`}>
          <Icon name={theme === "dark" ? "sun" : "moon"} />
        </button>
        {redesign && <span className="profile-symbol" title={t("Coleção do perfil")}>{profileAvatarUrl ? <img src={profileAvatarUrl} alt="" /> : <Icon name="person" />}</span>}
      </div>
    </div></header>
    <main className={redesign ? "layout" : "layout app-layout"} ref={content}>
      {page==="diagnostico"&&<DiagnosticsPage/>}
      {page==="custom"&&<CustomGamesManager live={live && !demo} playtimeFormat={playtimeFormat} onChanged={() => onCatalogRefresh?.()} />}
      {page==="wrapped"&&<WrappedStudio games={games} trophies={trophies} themeId={themeId} themeMode={themeMode} playtimeFormat={playtimeFormat} onSelectTheme={selectTheme} onSelectThemeMode={selectThemeMode} live={live && !demo} />}
      {page==="backup"&&<BackupPanel live={live && !demo} themeId={themeId} themeMode={themeMode} onSelectTheme={selectTheme} onSelectThemeMode={selectThemeMode} uiLayout={uiLayout} onSelectUiLayout={selectUiLayout} playtimeFormat={playtimeFormat} onSelectPlaytimeFormat={selectPlaytimeFormat} cardShape={cardShape} onSelectCardShape={selectCardShape} coverStatsMode={coverStatsMode} onSelectCoverStatsMode={selectCoverStatsMode} includeAllProfiles={includeAllProfiles} onToggleAllProfiles={toggleAllProfiles} profileAvatarUrl={profileAvatarUrl} profileInitial="P" onProfileAvatarChange={setProfileAvatarUrl} onCatalogRefresh={onCatalogRefresh} />}
      {visited.has("trofeus") && <div hidden={page !== "trofeus"}>
        <TrophyBrowser catalog={catalog} gameFilter={trophyGameFilter.current} />
      </div>}
      {page === "trofeu" && (openedTrophy && openedGame
        ? <TrophyDetail key={openedTrophy.id} trophy={openedTrophy} game={openedGame} catalog={catalog}
          live={live && !demo} onPhoto={capture => setSelection({capture})} back={trophyReturn.current} />
        : <p className="empty">{t("Troféus indisponíveis")}</p>)}
      {page === "jogo" && (openedGame ? <article className="game-page">
        <a href={gameReturn.current} className="trophy-back"><Icon name="back" />{t("Voltar")}</a>
        <div className="game-detail-heading">
          <div className="game-detail-art"><img src={openedGame.art} alt="" onLoad={imageLoaded} onError={imageError} /></div>
          <div><p className="eyebrow">{[openedGame.platform, openedGame.custom ? "Custom" : ""].filter(Boolean).join(" · ")}</p><EditableGameTitle game={openedGame} heading="h1" live={live && !demo} onRenamed={onGameTitleChange} /></div>
        </div>
        {openedGame.description && <p className="trophy-description">{t(openedGame.description)}</p>}
        <p className="game-time"><Icon name="clock" />{hoursLabel(openedGame, language, t, playtimeFormat)}{openedGame.playtimeOverridden ? " (edited)" : ""}</p>
        <PlaytimeEditor game={openedGame} live={live && !demo} playtimeFormat={playtimeFormat} onSaved={onCatalogRefresh} />
        <Progress game={openedGame} percent />
        {(!openedGame.custom || openedGame.total > 0 || openedGame.linkedCaptureTitleId) && <div className="game-page-actions">
          {(!openedGame.custom || openedGame.total > 0) && <a className="primary" href={gameTrophiesLink(openedGame.id)}><Icon name="trophy" />{t("Ver todos os troféus")}</a>}
          {(!openedGame.custom || Boolean(openedGame.linkedCaptureTitleId)) && <a className="trophy-back" href={`#galeria?jogo=${encodeURIComponent(openedGame.id)}`}><Icon name="gallery" />{t("Ver mídias do jogo")}</a>}
        </div>}
        {openedGame.custom && !(openedGame.total > 0) && !openedGame.trophyCounts
          ? <p className="empty">{openedGame.linked_npwr ? "No trophy progress found for linked NPWR ID." : "Custom game slot (view-only)."}</p>
          : <TrophyBreakdown trophies={trophies.filter(trophy => trophy.gameId === openedGame.id)} counts={openedGame.trophyCounts} />}
        <Ps4TrophySync game={openedGame} trophies={trophies.filter(trophy => trophy.gameId === openedGame.id)} live={live && !demo} onSynced={onCatalogRefresh} />
      </article> : <p className="empty">{t("Nenhum jogo encontrado. Tente outro nome.")}</p>)}
      {visited.has("inicio") && <div hidden={page !== "inicio"}>
        {redesign
          ? <h1 className="stitch-sr-only">{t("Minha coleção")}</h1>
          : <div className="intro"><p className="eyebrow">{t("Seu espaço de jogo")}</p><h1>{t("Minha coleção")}</h1><p className="muted">{t("Jogos, conquistas e os momentos que ficaram.")}</p></div>}
        <div className="home-overview">
        {featured ? <section className="hero" aria-label={heroTitle}>
          <img src={featured.art} srcSet={heroSrcSet} sizes="(max-width: 650px) calc(100vw - 32px), (max-width: 1280px) calc(100vw - 72px), 1208px" alt="" fetchPriority="high" onLoad={imageLoaded} onError={imageError} />
          <div className="hero-content"><span className="hero-label"><i /> {heroTitle}</span><h2>{featured.title}</h2>{redesign
            ? <p className="hero-time"><Icon name="clock" /> {hoursLabel(featured, language, t, playtimeFormat)}</p> : <p>{demo && featured.description ? featured.description : hoursLabel(featured, language, t, playtimeFormat)}</p>}
            {redesign && featuredTrophy && <div className="hero-trophy">
              <span className="tier-tile" data-tier={featuredTrophy.tier}><Icon name="trophy" /></span>
              <div><small>{t("Último troféu do jogo")}</small><strong>{featuredTrophy.title}</strong></div>
              <span className="tier-tag" data-tier={featuredTrophy.tier}>{t(tierLabels[featuredTrophy.tier])}</span>
            </div>}
            <button className="primary" onClick={() => setSelection({ game: featured })}>{t("Ver jogo")} <Icon name="arrow" /></button></div>
        </section> : <p className="empty">{t("Nenhum jogo disponível nesta coleção.")}</p>}
        {redesign && <h2 className="collection-heading">{t("Resumo da coleção")}</h2>}
        {redesign ? <div className="collection-grid">
          <a href="#biblioteca" className="collection-card"><Icon name="library" /><span>{t("Biblioteca")}</span><strong>{games.length}</strong><small>{t("Jogos na coleção")}</small></a>
          <div className="collection-card"><Icon name="clock" /><span>{t("Tempo total")}</span><strong>{totalHours}</strong><small>{t("Jogadas")}</small></div>
          <div className="collection-card collection-trophies"><span>{t("Conquistas")}</span><p><strong>{totalTrophies}</strong> {t("troféus desbloqueados")}</p>
            {trophies.length > 0 && <TrophyBreakdown trophies={trophies} />}
          </div>
          <a href="#galeria" className="collection-card collection-media"><Icon name="gallery" /><div><strong>{t("{count} mídias", {count: captures.length})}</strong><small>{t("{photos} fotos · {clips} clipes", { photos: captures.filter(capture => capture.kind === "photo").length, clips: captures.filter(capture => capture.kind === "video").length })}</small></div><Icon name="arrow" /></a>
        </div> : <div className="stats" aria-label={t("Resumo da coleção")}>
          <div><Icon name="library" /><span><strong>{games.length}</strong> {t("Jogos")}</span></div>
          <div><Icon name="clock" /><span><strong>{totalHours}</strong> {t("Jogadas")}</span></div>
          <div><Icon name="trophy" /><span><strong>{totalTrophies}</strong> {t("Troféus")}</span></div>
          <div><Icon name="gallery" /><span><strong>{captures.length}</strong> {t("Mídias")}</span></div>
        </div>}
        </div>
        <section className="section" aria-labelledby="recent-heading"><div className="section-heading"><h2 id="recent-heading">{t("Mídias recentes")}</h2><a href="#galeria">{t("Ver galeria")} <Icon name="arrow" /></a></div>{latest.length ? <div className="card-grid">{latest.map(renderCapture)}</div> : <p className="empty">{t("Nenhuma mídia disponível nesta coleção.")}</p>}</section>
        {redesign && games.length > 0 && <section className="section">
          <div className="section-heading"><h2>{t("Acesso rápido da coleção")}</h2><a href="#biblioteca">{t("Ver biblioteca")} <Icon name="arrow" /></a></div>
          <div className="quick-games">{games.slice(0, 6).map(game => <button key={game.id} onClick={() => setSelection({ game })}><img src={game.art} alt="" loading="lazy" /><span className="truncate">{game.title}</span></button>)}</div>
        </section>}
      </div>}
      {visited.has("biblioteca") && <div hidden={page !== "biblioteca"}>
        {redesign ? <h1 className="stitch-sr-only">{t("Biblioteca")}</h1> : <div className="intro"><p className="eyebrow">{t("Coleção do perfil")}</p><h1>{t("Biblioteca")}</h1><p className="muted">{t("Acompanhe seu tempo de jogo e seus troféus.")}</p></div>}
        <div className="toolbar"><label className="search"><Icon name="search" /><input value={query} onChange={event => setQuery(event.target.value)} type="search" placeholder={redesign ? t("Buscar na coleção ({count})", {count: games.length}) : t("Buscar jogo")} aria-label={t("Buscar jogo")} /></label>{!redesign && <span className="muted" aria-live="polite">{t(visibleGames.length === 1 ? "{count} jogo" : "{count} jogos", { count: visibleGames.length })}</span>}</div>
        {redesign && <div className="filters library-sort" role="group" aria-label="Ordenar jogos">
          {([{ id: "recent", label: "Recentes" }, { id: "hours", label: "Mais jogados" }, { id: "title", label: "A–Z" }, { id: "trophies", label: "Troféus" }] as const).map(item => <button key={item.id} aria-pressed={sort === item.id} onClick={() => setSort(item.id)}>{t(item.label)}</button>)}
        </div>}
        {redesign && <h2 className="library-heading">{t("Jogos da coleção")} <span aria-live="polite">{visibleGames.length} {visibleGames.length === 1 ? t("título") : t("títulos")}</span></h2>}
        {visibleGames.length ? <div className={redesign ? "card-grid game-list" : "card-grid library-grid"}>{visibleGames.map(game => <GameCard key={game.id} game={game} playtimeFormat={playtimeFormat} open={() => setSelection({ game })} />)}</div> : <p className="empty">{t("Nenhum jogo encontrado. Tente outro nome.")}</p>}
      </div>}
      {visited.has("galeria") && <div hidden={page !== "galeria"}>
        {redesign ? <h1 className="stitch-sr-only">{t("Galeria")}</h1> : <div className="intro"><p className="eyebrow">{t("Momentos da coleção")}</p><h1>{t("Galeria")}</h1><p className="muted">{t("Veja suas capturas e salve as que quiser guardar.")}</p></div>}
        <div className="toolbar gallery-toolbar">
          <div className="filters" role="group" aria-label={t("Tipo de mídia")}>{([{ id: "all", label: "Todas" }, { id: "photo", label: "Fotos" }, { id: "video", label: "Clipes" }] as const).map(filter => <button key={filter.id} aria-pressed={media === filter.id} onClick={() => setMedia(filter.id)}>{t(filter.label)}{redesign && <span className="filter-count">{filter.id === "all" ? capturesForGame.length : capturesForGame.filter(capture => capture.kind === filter.id).length}</span>}</button>)}</div>
          <select value={gameFilter} onChange={event => goToGallery(event.target.value)} aria-label={t("Filtrar mídias por jogo")}><option value="all">{t("Todos os jogos")}</option><option value="_unlinked">{t("Fora de jogos")}</option>{games.map(game => <option key={game.id} value={game.id}>{game.title}</option>)}</select>
        </div>
        {(!requestedGame || activeCaptures?.status === "ready" || visibleCaptures.length > 0) &&
          <p className="results muted" aria-live="polite">{t(live && gameFilter === "all"
            ? (visibleCaptures.length === 1 ? "{count} mídia recente" : "{count} mídias recentes")
            : (visibleCaptures.length === 1 ? "{count} mídia" : "{count} mídias"), { count: visibleCaptures.length })}</p>}
        {visibleCaptures.length > 0 && <div className="card-grid">{visibleCaptures.map(renderCapture)}</div>}
        {requestedGame && (!activeCaptures || activeCaptures.status === "loading") ? <p className="empty" role="status">{t("Buscando mídias do jogo…")}</p>
          : requestedGame && activeCaptures?.status === "error" ? <p className="empty" role="status">{t("Não foi possível consultar as mídias deste jogo.")}</p>
          : !visibleCaptures.length && !activeCaptures?.next ? <p className="empty">{t("Nenhuma mídia para esses filtros.")}</p> : null}
        {requestedGame && activeCaptures && (activeCaptures.status === "error" || (activeCaptures.next && activeCaptures.status === "ready"))
          && <button className="primary gallery-more" onClick={activeCaptures.loadMore}>{activeCaptures.status === "error" ? t("Tentar novamente") : t("Carregar mais mídias")}</button>}
      </div>}
      <footer className="web-footer"><p>Play Hub v0.1 · Made with ❤️ by <a href="https://github.com/flamer-xo/PlayHub-PS5" target="_blank" rel="noopener noreferrer">flamer</a></p><p><a href="#diagnostico">{t("Diagnóstico web")}</a></p>
        {demo && <p>{t("Coleção e mídias fictícias para demonstração")}</p>}
      </footer>
    </main>
    {selection && (() => {
      const liveSelection: Selection = "game" in selection
        ? { game: games.find(g => g.id === selection.game.id) ?? selection.game }
        : selection;
      return <Details key={"game" in liveSelection ? "game:"+liveSelection.game.id : "capture:"+liveSelection.capture.id} selection={liveSelection} redesign={redesign} live={live && !demo} playtimeFormat={playtimeFormat} trophies={selectionTrophies}
        mediaCount={"game" in liveSelection ? captures.filter(capture => capture.gameId === liveSelection.game.id).length : 0}
        captureGameTitle={"capture" in liveSelection ? captureLabel(liveSelection.capture.gameId) : undefined}
        onGameTitleChange={onGameTitleChange}
        onCatalogRefresh={onCatalogRefresh}
        close={() => setSelection(current => current === selection ? null : current)} showGallery={id => {
        setSelection(current => current === selection ? null : current);
        setMedia("all");
        goToGallery(id);
      }} />;
    })()}
  </WebLocale.Provider>;
}
