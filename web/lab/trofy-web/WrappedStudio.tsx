import { useEffect, useMemo, useRef, useState, type ChangeEvent } from "react";
import { observedFetch } from "./diagnostics";
import type { Game, WebTrophy } from "./catalog";
import { getThemePalette, themeList, type ThemeId, type ThemeMode, type ThemePalette } from "../../../trofy/themes";
import { formatPlaytime, type PlaytimeFormat } from "../../../trofy/ui-config";

type FormatId = "story" | "allstory" | "pack" | "tall" | "portrait" | "square" | "wide";

const FORMATS: { id: FormatId; label: string; size: string }[] = [
  { id: "story", label: "9:16 Story", size: "1080×1920" },
  { id: "allstory", label: "9:16 All-Games Story", size: "Single Page" },
  { id: "pack", label: "9:16 All-Games Pack", size: "Multi-slide" },
  { id: "tall", label: "Full Catalog Tall", size: "1080×Auto" },
  { id: "portrait", label: "4:5 Portrait", size: "1080×1350" },
  { id: "square", label: "1:1 Square", size: "1080×1080" },
  { id: "wide", label: "16:9 Widescreen", size: "1920×1080" },
];

const MAX_AVATAR_BYTES = 2 * 1024 * 1024;
const MAX_TALL_HEIGHT = 11800;
const GAMES_PER_SLIDE = 8;

interface WrappedProfile {
  displayName: string;
  avatarFile: string;
  updatedAt?: string;
}

function fmtHours(hours: number, fmt: PlaytimeFormat = "human"): string {
  const mins = Math.max(0, Math.round(hours * 60));
  if (fmt === "human") return formatPlaytime(mins, "human");
  const h = Math.floor(mins / 60);
  const m = mins % 60;
  if (!h && !m) return "0h";
  return m ? `${h}h ${m}m` : `${h}h`;
}

function fmtCompactHours(hours: number): string {
  const mins = Math.max(0, Math.round(hours * 60));
  const h = Math.round(mins / 60);
  return `${h}h`;
}

function fmtMosaicPlaytime(hours: number, fmt: PlaytimeFormat, ultraDense: boolean): string {
  if (ultraDense) return fmtCompactHours(hours);
  const mins = Math.max(0, Math.round(hours * 60));
  if (fmt === "human") {
    return formatPlaytime(mins, "human")
      .replace(" hours)", "h)")
      .replace(" hour)", "h)")
      .replace(" hours", "h")
      .replace(" hour", "h");
  }
  return fmtHours(hours, "exact");
}

function fmtSheetPlaytime(hours: number, fmt: PlaytimeFormat): string {
  const mins = Math.max(0, Math.round(hours * 60));
  return formatPlaytime(mins, fmt);
}

function gamePercent(g: Game): number {
  return g.total > 0 ? Math.round((g.earned / g.total) * 100) : 0;
}

function initials(name: string): string {
  const parts = name.trim().split(/\s+/).filter(Boolean);
  if (!parts.length) return "?";
  if (parts.length === 1) return parts[0].slice(0, 2).toUpperCase();
  return (parts[0][0] + parts[parts.length - 1][0]).toUpperCase();
}

function roundRect(ctx: CanvasRenderingContext2D, x: number, y: number, w: number, h: number, r: number) {
  const rr = Math.min(r, w / 2, h / 2);
  ctx.beginPath();
  ctx.moveTo(x + rr, y);
  ctx.arcTo(x + w, y, x + w, y + h, rr);
  ctx.arcTo(x + w, y + h, x, y + h, rr);
  ctx.arcTo(x, y + h, x, y, rr);
  ctx.arcTo(x, y, x + w, y, rr);
  ctx.closePath();
}

function truncText(ctx: CanvasRenderingContext2D, text: string, maxW: number): string {
  if (ctx.measureText(text).width <= maxW) return text;
  let out = text;
  while (out.length > 1 && ctx.measureText(out + "…").width > maxW) out = out.slice(0, -1);
  return out + "…";
}

function loadSafeImage(url: string, timeoutMs = 4000): Promise<HTMLImageElement | null> {
  if (!url) return Promise.resolve(null);
  return new Promise(resolve => {
    const img = new Image();
    if (/^https?:\/\//.test(url) && typeof location !== "undefined" && !url.startsWith(location.origin)) {
      img.crossOrigin = "anonymous";
    }
    let done = false;
    const finish = (res: HTMLImageElement | null) => {
      if (done) return;
      done = true;
      window.clearTimeout(timer);
      resolve(res);
    };
    const timer = window.setTimeout(() => finish(null), timeoutMs);
    img.onload = () => finish(img.naturalWidth > 0 ? img : null);
    img.onerror = () => finish(null);
    img.src = url;
  });
}

function drawCoverOrMonogram(
  ctx: CanvasRenderingContext2D,
  img: HTMLImageElement | null,
  title: string,
  x: number,
  y: number,
  w: number,
  h: number,
  r: number,
  t: ThemePalette,
) {
  ctx.save();
  roundRect(ctx, x, y, w, h, r);
  ctx.clip();
  ctx.fillStyle = t.soft;
  ctx.fillRect(x, y, w, h);
  if (img) {
    const scale = Math.max(w / img.naturalWidth, h / img.naturalHeight);
    const dw = img.naturalWidth * scale;
    const dh = img.naturalHeight * scale;
    ctx.drawImage(img, x + (w - dw) / 2, y + (h - dh) / 2, dw, dh);
  } else {
    ctx.fillStyle = t.banner;
    ctx.fillRect(x, y, w, h);
    ctx.fillStyle = t.accent;
    ctx.font = `800 ${Math.round(Math.min(w, h) * 0.36)}px Inter, system-ui, sans-serif`;
    ctx.textAlign = "center";
    ctx.textBaseline = "middle";
    ctx.fillText(initials(title), x + w / 2, y + h / 2);
  }
  ctx.restore();
  ctx.strokeStyle = t.line;
  ctx.lineWidth = 2;
  roundRect(ctx, x, y, w, h, r);
  ctx.stroke();
}

function drawBackdrop(ctx: CanvasRenderingContext2D, w: number, h: number, t: ThemePalette) {
  const grad = ctx.createLinearGradient(0, 0, w, h);
  grad.addColorStop(0, t.bg);
  grad.addColorStop(1, t.side);
  ctx.fillStyle = grad;
  ctx.fillRect(0, 0, w, h);

  const glow = ctx.createRadialGradient(w * 0.85, h * 0.12, 20, w * 0.85, h * 0.12, Math.max(w, h) * 0.65);
  glow.addColorStop(0, t.accent + "2E");
  glow.addColorStop(1, "transparent");
  ctx.fillStyle = glow;
  ctx.fillRect(0, 0, w, h);

  if (t.accent2) {
    const g2 = ctx.createRadialGradient(w * 0.1, h * 0.88, 20, w * 0.1, h * 0.88, Math.max(w, h) * 0.55);
    g2.addColorStop(0, t.accent2 + "28");
    g2.addColorStop(1, "transparent");
    ctx.fillStyle = g2;
    ctx.fillRect(0, 0, w, h);
  }
}

function drawStatTile(
  ctx: CanvasRenderingContext2D,
  x: number,
  y: number,
  w: number,
  h: number,
  label: string,
  value: string,
  t: ThemePalette,
  accentColor?: string,
) {
  ctx.fillStyle = t.card;
  roundRect(ctx, x, y, w, h, 24);
  ctx.fill();
  ctx.strokeStyle = t.line;
  ctx.lineWidth = 2;
  roundRect(ctx, x, y, w, h, 24);
  ctx.stroke();

  ctx.textAlign = "left";
  ctx.textBaseline = "top";
  ctx.fillStyle = t.muted;
  ctx.font = "700 22px Inter, system-ui, sans-serif";
  ctx.fillText(label.toUpperCase(), x + 28, y + 26);

  ctx.fillStyle = accentColor || t.ink;
  let fs = h > 160 ? 54 : 44;
  ctx.font = `800 ${fs}px Inter, system-ui, sans-serif`;
  while (fs > 22 && ctx.measureText(value).width > w - 52) {
    fs -= 2;
    ctx.font = `800 ${fs}px Inter, system-ui, sans-serif`;
  }
  ctx.fillText(truncText(ctx, value, w - 52), x + 28, y + (fs < 34 ? 76 : 66));
}

function drawTierRow(
  ctx: CanvasRenderingContext2D,
  x: number,
  y: number,
  w: number,
  tiers: { platinum: number; gold: number; silver: number; bronze: number },
  t: ThemePalette,
) {
  const items: [string, number, string][] = [
    ["PLATINUM", tiers.platinum, "#5AA5FF"],
    ["GOLD", tiers.gold, "#D9A741"],
    ["SILVER", tiers.silver, "#9EB2C4"],
    ["BRONZE", tiers.bronze, "#C68663"],
  ];
  const gap = 16;
  const cw = (w - gap * 3) / 4;
  items.forEach(([label, count, color], idx) => {
    const bx = x + idx * (cw + gap);
    ctx.fillStyle = t.card;
    roundRect(ctx, bx, y, cw, 112, 20);
    ctx.fill();
    ctx.strokeStyle = t.line;
    ctx.lineWidth = 2;
    roundRect(ctx, bx, y, cw, 112, 20);
    ctx.stroke();

    ctx.fillStyle = color;
    ctx.beginPath();
    ctx.arc(bx + 28, y + 40, 9, 0, Math.PI * 2);
    ctx.fill();

    ctx.textAlign = "left";
    ctx.textBaseline = "top";
    ctx.fillStyle = t.muted;
    ctx.font = "700 18px Inter, system-ui, sans-serif";
    ctx.fillText(label, bx + 48, y + 30);

    ctx.fillStyle = t.ink;
    ctx.font = "800 38px Inter, system-ui, sans-serif";
    ctx.fillText(String(count), bx + 22, y + 60);
  });
}

async function resizeAvatarFile(file: File): Promise<Blob> {
  const bitmap = await createImageBitmap(file);
  try {
    const size = 512;
    const canvas = document.createElement("canvas");
    canvas.width = size;
    canvas.height = size;
    const ctx = canvas.getContext("2d");
    if (!ctx) throw new Error("Canvas unavailable");
    const scale = Math.max(size / bitmap.width, size / bitmap.height);
    const dw = bitmap.width * scale;
    const dh = bitmap.height * scale;
    ctx.drawImage(bitmap, (size - dw) / 2, (size - dh) / 2, dw, dh);
    const blob = await new Promise<Blob | null>(resolve => canvas.toBlob(resolve, "image/png", 0.9));
    if (!blob || blob.size > MAX_AVATAR_BYTES) {
      const jpg = await new Promise<Blob | null>(resolve => canvas.toBlob(resolve, "image/jpeg", 0.86));
      if (!jpg || jpg.size > MAX_AVATAR_BYTES) throw new Error("Avatar exceeds 2 MiB");
      return jpg;
    }
    return blob;
  } finally {
    bitmap.close?.();
  }
}

interface StatsSummary {
  totalGames: number;
  totalHours: number;
  totalEarned: number;
  totalPossible: number;
  avgCompletion: number;
  tiers: { platinum: number; gold: number; silver: number; bronze: number };
  sortedByHours: Game[];
}

function computeStats(games: readonly Game[], trophies: readonly WebTrophy[]): StatsSummary {
  const nonDupIds = new Set(games.filter(g => !g.trophyDuplicate).map(g => g.id));
  const totalHours = games.reduce((sum, g) => sum + (g.timeKnown === false ? 0 : Math.max(0, g.hours || 0)), 0);
  const totalEarned = games.reduce((sum, g) => sum + (g.trophyDuplicate ? 0 : g.earned || 0), 0);
  const totalPossible = games.reduce((sum, g) => sum + (g.trophyDuplicate ? 0 : g.total || 0), 0);
  const withTrophies = games.filter(g => !g.trophyDuplicate && g.total > 0);
  const avgCompletion = withTrophies.length
    ? Math.round(withTrophies.reduce((s, g) => s + gamePercent(g), 0) / withTrophies.length)
    : 0;
  const fromList = trophies.filter(tr => nonDupIds.has(tr.gameId) && tr.stateKnown !== false && tr.earned);
  const tierFromList = {
    platinum: fromList.filter(tr => tr.tier === "platinum").length,
    gold: fromList.filter(tr => tr.tier === "gold").length,
    silver: fromList.filter(tr => tr.tier === "silver").length,
    bronze: fromList.filter(tr => tr.tier === "bronze").length,
  };
  const tiers = games.reduce((acc, g) => {
    if (g.trophyDuplicate || !g.trophyCounts) return acc;
    return {
      platinum: acc.platinum + (g.trophyCounts.platinum || 0),
      gold: acc.gold + (g.trophyCounts.gold || 0),
      silver: acc.silver + (g.trophyCounts.silver || 0),
      bronze: acc.bronze + (g.trophyCounts.bronze || 0),
    };
  }, { platinum: 0, gold: 0, silver: 0, bronze: 0 });
  const finalTiers = {
    platinum: Math.max(tierFromList.platinum, tiers.platinum, games.filter(g => !g.trophyDuplicate && g.platinum).length),
    gold: Math.max(tierFromList.gold, tiers.gold),
    silver: Math.max(tierFromList.silver, tiers.silver),
    bronze: Math.max(tierFromList.bronze, tiers.bronze),
  };
  const sortedByHours = [...games].sort((a, b) => (b.timeKnown === false ? -1 : b.hours) - (a.timeKnown === false ? -1 : a.hours));
  return { totalGames: games.length, totalHours, totalEarned, totalPossible, avgCompletion, tiers: finalTiers, sortedByHours };
}

async function loadImagesBatched(urls: readonly string[], batchSize = 14): Promise<(HTMLImageElement | null)[]> {
  const results: (HTMLImageElement | null)[] = new Array(urls.length).fill(null);
  for (let i = 0; i < urls.length; i += batchSize) {
    const slice = urls.slice(i, i + batchSize);
    const loaded = await Promise.all(slice.map(u => loadSafeImage(u, 3200)));
    loaded.forEach((img, offset) => { results[i + offset] = img; });
  }
  return results;
}

export function WrappedStudio({
  games,
  trophies,
  themeId,
  themeMode,
  playtimeFormat = "human",
  onSelectTheme,
  onSelectThemeMode,
  live,
}: {
  games: readonly Game[];
  trophies: readonly WebTrophy[];
  themeId: ThemeId;
  themeMode: ThemeMode;
  playtimeFormat?: PlaytimeFormat;
  onSelectTheme: (id: ThemeId) => void;
  onSelectThemeMode: (mode: ThemeMode) => void;
  live: boolean;
}) {
  const [format, setFormat] = useState<FormatId>("story");
  const [allStoryLayout, setAllStoryLayout] = useState<"mosaic" | "sheet">("mosaic");
  const [slideIdx, setSlideIdx] = useState(0);
  const [profile, setProfile] = useState<WrappedProfile>({ displayName: "Player", avatarFile: "" });
  const [nameDraft, setNameDraft] = useState("Player");
  const [avatarVer, setAvatarVer] = useState(0);
  const [status, setStatus] = useState("");
  const [busy, setBusy] = useState(false);
  const [rendering, setRendering] = useState(false);
  const canvasRef = useRef<HTMLCanvasElement>(null);

  const stats = useMemo(() => computeStats(games, trophies), [games, trophies]);
  const totalPackSlides = 1 + Math.max(1, Math.ceil(stats.sortedByHours.length / GAMES_PER_SLIDE));
  const theme = getThemePalette(themeId, themeMode);

  useEffect(() => {
    if (!live) return;
    let active = true;
    observedFetch("/api/wrapped-profile", { cache: "no-store" }, "wrapped-profile-get")
      .then(res => res.ok ? res.json() : null)
      .then((data: WrappedProfile | null) => {
        if (!active || !data) return;
        const nextName = (data.displayName || "").trim() || "Player";
        setProfile({ displayName: nextName, avatarFile: data.avatarFile || "", updatedAt: data.updatedAt });
        setNameDraft(nextName);
        setAvatarVer(v => v + 1);
      })
      .catch(() => {});
    return () => { active = false; };
  }, [live]);

  async function saveProfileName() {
    const clean = nameDraft.trim() || "Player";
    setProfile(p => ({ ...p, displayName: clean }));
    if (!live) {
      setStatus("Display name updated locally.");
      return;
    }
    setBusy(true);
    setStatus("");
    try {
      const res = await observedFetch("/api/wrapped-profile", {
        method: "POST",
        headers: { "Content-Type": "application/json" },
        body: JSON.stringify({ displayName: clean }),
      }, "wrapped-profile-save");
      if (!res.ok) throw new Error("Save failed");
      setStatus("Wrapped profile saved.");
    } catch {
      setStatus("Could not save Wrapped profile.");
    } finally {
      setBusy(false);
    }
  }

  async function onAvatarPick(e: ChangeEvent<HTMLInputElement>) {
    const file = e.target.files?.[0];
    e.target.value = "";
    if (!file) return;
    if (!/^image\/(png|jpeg|webp)$/.test(file.type)) {
      setStatus("Please select a PNG, JPG, or WebP image.");
      return;
    }
    if (!live) {
      setStatus("Pair with your PS5 to persist a custom avatar.");
      return;
    }
    setBusy(true);
    setStatus("");
    try {
      const blob = await resizeAvatarFile(file);
      const res = await observedFetch("/api/wrapped-avatar", {
        method: "POST",
        headers: { "Content-Type": blob.type || "image/png" },
        body: blob,
      }, "wrapped-avatar-upload");
      if (!res.ok) throw new Error(`HTTP ${res.status}`);
      const data: { avatarFile?: string } = await res.json();
      setProfile(p => ({ ...p, avatarFile: data.avatarFile || "wrapped_avatar.png" }));
      setAvatarVer(v => v + 1);
      setStatus("Avatar saved to /data/playhub/.");
    } catch {
      setStatus("Could not upload avatar.");
    } finally {
      setBusy(false);
    }
  }

  async function renderToCanvas(canvas: HTMLCanvasElement, fmt: FormatId, slide: number) {
    const twoCol = stats.sortedByHours.length > 25;
    let cw = 1080;
    let ch = 1920;
    if (fmt === "portrait") { cw = 1080; ch = 1350; }
    else if (fmt === "square") { cw = 1080; ch = 1080; }
    else if (fmt === "wide") { cw = 1920; ch = 1080; }
    else if (fmt === "tall") {
      cw = 1080;
      const rows = twoCol ? Math.ceil(stats.sortedByHours.length / 2) : stats.sortedByHours.length;
      const rowH = twoCol ? 112 : 118;
      ch = Math.min(MAX_TALL_HEIGHT, Math.max(1200, 620 + rows * rowH + 100));
    }
    canvas.width = cw;
    canvas.height = ch;
    const ctx = canvas.getContext("2d");
    if (!ctx) return;

    drawBackdrop(ctx, cw, ch, theme);

    const avatarUrl = live && profile.avatarFile ? `/api/wrapped-avatar?v=${String(avatarVer).padStart(8, "0")}` : "";
    const avatarImg = await loadSafeImage(avatarUrl);
    const pad = fmt === "wide" ? 72 : 64;
    const contentW = cw - pad * 2;

    const drawHeader = (y: number, compact = false) => {
      const avSize = compact ? 96 : 124;
      ctx.save();
      ctx.beginPath();
      ctx.arc(pad + avSize / 2, y + avSize / 2, avSize / 2, 0, Math.PI * 2);
      ctx.clip();
      if (avatarImg) {
        ctx.drawImage(avatarImg, pad, y, avSize, avSize);
      } else {
        ctx.fillStyle = theme.accent;
        ctx.fillRect(pad, y, avSize, avSize);
        ctx.fillStyle = theme.onAccent;
        ctx.font = `800 ${Math.round(avSize * 0.42)}px Inter, system-ui, sans-serif`;
        ctx.textAlign = "center";
        ctx.textBaseline = "middle";
        ctx.fillText(initials(profile.displayName), pad + avSize / 2, y + avSize / 2);
      }
      ctx.restore();
      ctx.strokeStyle = theme.accent;
      ctx.lineWidth = 4;
      ctx.beginPath();
      ctx.arc(pad + avSize / 2, y + avSize / 2, avSize / 2, 0, Math.PI * 2);
      ctx.stroke();

      ctx.textAlign = "left";
      ctx.textBaseline = "top";
      ctx.fillStyle = theme.accent;
      ctx.font = "800 22px Inter, system-ui, sans-serif";
      ctx.fillText("PLAY HUB WRAPPED", pad + avSize + 28, y + (compact ? 10 : 18));

      ctx.fillStyle = theme.ink;
      ctx.font = `800 ${compact ? 44 : 52}px Inter, system-ui, sans-serif`;
      ctx.fillText(truncText(ctx, profile.displayName || "Player", contentW - avSize - 240), pad + avSize + 28, y + (compact ? 42 : 52));

      ctx.textAlign = "right";
      ctx.fillStyle = theme.muted;
      ctx.font = "700 22px Inter, system-ui, sans-serif";
      ctx.fillText(new Date().getFullYear().toString(), cw - pad, y + 18);
      ctx.textAlign = "left";
      return y + avSize + (compact ? 36 : 48);
    };

    const drawFooter = () => {
      ctx.fillStyle = theme.muted;
      ctx.font = "600 22px Inter, system-ui, sans-serif";
      ctx.textAlign = "center";
      ctx.textBaseline = "bottom";
      ctx.fillText(`Play Hub · ${theme.name} ${themeMode === "dark" ? "Dark" : "Light"} · ${stats.totalGames} Games`, cw / 2, ch - 26);
      ctx.textAlign = "left";
    };

    // 9:16 All-Games Story (Single Page, fits 15 / 50 / 100+ games with zero clipping)
    if (fmt === "allstory") {
      const sp = 36;
      const innerW = cw - sp * 2;
      // Compact top header (~196px content, ends at y=236)
      const avSize = 74;
      const hy = 34;
      ctx.save();
      ctx.beginPath();
      ctx.arc(sp + avSize / 2, hy + avSize / 2, avSize / 2, 0, Math.PI * 2);
      ctx.clip();
      if (avatarImg) {
        ctx.drawImage(avatarImg, sp, hy, avSize, avSize);
      } else {
        ctx.fillStyle = theme.accent;
        ctx.fillRect(sp, hy, avSize, avSize);
        ctx.fillStyle = theme.onAccent;
        ctx.font = "800 30px Inter, system-ui, sans-serif";
        ctx.textAlign = "center";
        ctx.textBaseline = "middle";
        ctx.fillText(initials(profile.displayName), sp + avSize / 2, hy + avSize / 2);
      }
      ctx.restore();
      ctx.strokeStyle = theme.accent;
      ctx.lineWidth = 3;
      ctx.beginPath();
      ctx.arc(sp + avSize / 2, hy + avSize / 2, avSize / 2, 0, Math.PI * 2);
      ctx.stroke();

      ctx.textAlign = "left";
      ctx.textBaseline = "top";
      ctx.fillStyle = theme.accent;
      ctx.font = "800 18px Inter, system-ui, sans-serif";
      ctx.fillText(`PLAY HUB WRAPPED · ALL GAMES (${new Date().getFullYear()})`, sp + avSize + 20, hy + 6);
      ctx.fillStyle = theme.ink;
      ctx.font = "800 36px Inter, system-ui, sans-serif";
      ctx.fillText(truncText(ctx, profile.displayName || "Player", innerW - avSize - 210), sp + avSize + 20, hy + 30);

      ctx.textAlign = "right";
      ctx.fillStyle = theme.muted;
      ctx.font = "700 18px Inter, system-ui, sans-serif";
      ctx.fillText(allStoryLayout === "mosaic" ? "COVER MOSAIC" : "STATS SHEET", cw - sp, hy + 10);
      ctx.fillStyle = theme.ink;
      ctx.font = "800 22px Inter, system-ui, sans-serif";
      ctx.fillText(`${stats.totalGames} Games`, cw - sp, hy + 38);

      // 4 compact headline stat tiles (wider Playtime box + crisp 2-line wrap in Days & Months mode)
      const statY = hy + avSize + 18;
      const statH = playtimeFormat === "human" ? 96 : 88;
      const sGap = 12;
      const availW = innerW - sGap * 3;
      const weights = playtimeFormat === "human" ? [0.18, 0.34, 0.22, 0.26] : [0.20, 0.28, 0.24, 0.28];
      const boxWidths = weights.map(w => Math.floor(availW * w));
      boxWidths[3] = availW - boxWidths[0] - boxWidths[1] - boxWidths[2];
      const totalMins = Math.max(0, Math.round(stats.totalHours * 60));
      const playtimeDisplay = playtimeFormat === "human"
        ? formatPlaytime(totalMins, "human")
        : fmtHours(stats.totalHours, "exact");
      const headline: [string, string, string][] = [
        ["GAMES", String(stats.totalGames), theme.ink],
        ["PLAYTIME", playtimeDisplay, theme.accent],
        ["TROPHIES", String(stats.totalEarned), theme.ink],
        ["PLATS / AVG", `${stats.tiers.platinum} · ${stats.avgCompletion}%`, theme.accent],
      ];
      let curX = sp;
      headline.forEach(([label, val, color], i) => {
        const sx = curX;
        const bw = boxWidths[i];
        curX += bw + sGap;
        ctx.fillStyle = theme.card;
        roundRect(ctx, sx, statY, bw, statH, 16);
        ctx.fill();
        ctx.strokeStyle = theme.line;
        ctx.lineWidth = 1.5;
        roundRect(ctx, sx, statY, bw, statH, 16);
        ctx.stroke();

        ctx.textAlign = "left";
        ctx.textBaseline = "top";
        ctx.fillStyle = theme.muted;
        ctx.font = "700 14px Inter, system-ui, sans-serif";
        ctx.fillText(label, sx + 15, statY + 13);

        const maxValW = bw - 28;
        if (i === 1 && playtimeFormat === "human" && val.includes(" (")) {
          const splitAt = val.indexOf(" (");
          const line1 = val.slice(0, splitAt);
          const line2 = val.slice(splitAt + 1);
          let fs1 = 26;
          ctx.font = `800 ${fs1}px Inter, system-ui, sans-serif`;
          while (fs1 > 16 && ctx.measureText(line1).width > maxValW) {
            fs1 -= 1;
            ctx.font = `800 ${fs1}px Inter, system-ui, sans-serif`;
          }
          ctx.fillStyle = color;
          ctx.fillText(truncText(ctx, line1, maxValW), sx + 15, statY + 34);
          let fs2 = 17;
          ctx.font = `700 ${fs2}px Inter, system-ui, sans-serif`;
          while (fs2 > 12 && ctx.measureText(line2).width > maxValW) {
            fs2 -= 1;
            ctx.font = `700 ${fs2}px Inter, system-ui, sans-serif`;
          }
          ctx.fillStyle = theme.muted;
          ctx.fillText(truncText(ctx, line2, maxValW), sx + 15, statY + 64);
        } else {
          let fs = 30;
          ctx.font = `800 ${fs}px Inter, system-ui, sans-serif`;
          while (fs > 16 && ctx.measureText(val).width > maxValW) {
            fs -= 2;
            ctx.font = `800 ${fs}px Inter, system-ui, sans-serif`;
          }
          ctx.fillStyle = color;
          ctx.fillText(truncText(ctx, val, maxValW), sx + 15, statY + (fs < 24 ? 46 : 40));
        }
      });

      const bodyY = statY + statH + 18;
      const bodyBottom = ch - 54;
      const bodyH = Math.max(400, bodyBottom - bodyY);
      const list = stats.sortedByHours;
      const n = list.length;

      if (n === 0) {
        ctx.textAlign = "center";
        ctx.textBaseline = "middle";
        ctx.fillStyle = theme.muted;
        ctx.font = "700 28px Inter, system-ui, sans-serif";
        ctx.fillText("No games in catalog yet", cw / 2, bodyY + bodyH / 2);
      } else if (allStoryLayout === "mosaic") {
        // Auto-scaling Cover Mosaic Grid: 3-4 cols <=20, 5-6 cols <=50, 7-10 cols 51-120+
        let cols = n <= 9 ? 3 : n <= 20 ? 4 : n <= 30 ? 5 : n <= 50 ? 6 : n <= 63 ? 7 : n <= 80 ? 8 : n <= 99 ? 9 : 10;
        const maxCols = 14;
        let rows = Math.ceil(n / cols);
        let gap = cols >= 8 ? 6 : cols >= 5 ? 8 : 12;
        let cellW = (innerW - gap * (cols - 1)) / cols;
        let cellH = Math.floor((bodyH - gap * (rows - 1)) / rows);
        while (cellH < Math.max(54, cellW * 0.62) && cols < maxCols) {
          cols++;
          rows = Math.ceil(n / cols);
          gap = cols >= 8 ? 6 : 8;
          cellW = (innerW - gap * (cols - 1)) / cols;
          cellH = Math.floor((bodyH - gap * (rows - 1)) / rows);
        }
        const drawH = Math.min(cellH, Math.round(cellW * 1.32));
        const gridH = rows * drawH + (rows - 1) * gap;
        const startY = bodyY + Math.max(0, Math.floor((bodyH - gridH) / 2));
        const imgs = await loadImagesBatched(list.map(g => g.art), 16);
        const radius = cols >= 8 ? 8 : cols >= 5 ? 11 : 14;
        const badgeFs = cols >= 9 ? 11 : cols >= 7 ? 12 : cols >= 5 ? 14 : 17;
        const badgeH = Math.min(Math.round(badgeFs * 1.55), Math.max(16, Math.floor(drawH * 0.28)));
        const scrimH = Math.min(drawH * 0.52, drawH >= 130 ? 58 : badgeH + 14);
        const ultraDense = n > 24;

        list.forEach((g, idx) => {
          const r = Math.floor(idx / cols);
          const c = idx % cols;
          const x = sp + c * (cellW + gap);
          const y = startY + r * (drawH + gap);

          drawCoverOrMonogram(ctx, imgs[idx], g.title, x, y, cellW, drawH, radius, theme);

          // Bottom readability scrim + compact micro-badges
          ctx.save();
          roundRect(ctx, x, y, cellW, drawH, radius);
          ctx.clip();
          const sc = ctx.createLinearGradient(0, y + drawH - scrimH, 0, y + drawH);
          sc.addColorStop(0, "rgba(0,0,0,0)");
          sc.addColorStop(1, "rgba(0,0,0,0.82)");
          ctx.fillStyle = sc;
          ctx.fillRect(x, y + drawH - scrimH, cellW, scrimH);

          const padX = cols >= 8 ? 5 : 8;
          ctx.textBaseline = "bottom";
          if (drawH >= 130 && cellW >= 110) {
            ctx.textAlign = "left";
            ctx.fillStyle = "#FFFFFF";
            ctx.font = `700 ${Math.max(13, badgeFs)}px Inter, system-ui, sans-serif`;
            ctx.fillText(truncText(ctx, g.title, cellW - padX * 2), x + padX, y + drawH - badgeH - 6);
          }
          const hTxt = g.timeKnown === false ? "" : fmtMosaicPlaytime(g.hours, playtimeFormat, ultraDense);
          const pTxt = g.total > 0 ? `${gamePercent(g)}%` : "";
          let tileMetaFs = badgeFs;
          ctx.font = `700 ${tileMetaFs}px Inter, system-ui, sans-serif`;
          if (hTxt && pTxt && cellW >= 82) {
            const pW = ctx.measureText(pTxt).width;
            const maxBoth = cellW - padX * 2 - 6;
            while (tileMetaFs > 10 && ctx.measureText(hTxt).width + pW > maxBoth) {
              tileMetaFs -= 1;
              ctx.font = `700 ${tileMetaFs}px Inter, system-ui, sans-serif`;
            }
            const finalPW = ctx.measureText(pTxt).width;
            ctx.textAlign = "left";
            ctx.fillStyle = "#F0F4F8";
            ctx.fillText(truncText(ctx, hTxt, Math.max(24, cellW - padX * 2 - finalPW - 6)), x + padX, y + drawH - 4);
            ctx.textAlign = "right";
            ctx.fillStyle = g.platinum ? "#7CC4FF" : "#FFFFFF";
            ctx.fillText(pTxt, x + cellW - padX, y + drawH - 4);
          } else {
            ctx.textAlign = "left";
            ctx.fillStyle = "#FFFFFF";
            ctx.fillText(truncText(ctx, [hTxt, pTxt].filter(Boolean).join(" ") || "—", cellW - padX * 2), x + padX, y + drawH - 4);
          }
          ctx.restore();
        });
      } else {
        // Multi-column Compact Stats Sheet: 2-4 cols depending on count
        let cols = n <= 24 ? 1 : n <= 60 ? 2 : n <= 105 ? 3 : 4;
        if (n > 12 && cols < 2) cols = 2;
        let rows = Math.ceil(n / cols);
        let cGap = cols >= 4 ? 8 : 10;
        let rGap = cols >= 3 ? 5 : 7;
        let rowH = Math.floor((bodyH - rGap * (rows - 1)) / Math.max(1, rows));
        while (rowH < 28 && cols < 5) {
          cols++;
          rows = Math.ceil(n / cols);
          cGap = 6;
          rGap = 4;
          rowH = Math.floor((bodyH - rGap * (rows - 1)) / Math.max(1, rows));
        }
        rowH = Math.min(rowH, cols === 1 ? 66 : cols === 2 ? 48 : 38);
        const colW = (innerW - cGap * (cols - 1)) / cols;
        const sheetH = rows * rowH + (rows - 1) * rGap;
        const startY = bodyY + Math.max(0, Math.floor((bodyH - sheetH) / 2));
        const titleFs = rowH >= 48 ? 20 : rowH >= 38 ? 16 : rowH >= 30 ? 14 : 12;
        const metaFs = Math.max(9, titleFs - 2);
        const barH = rowH >= 36 ? 4 : 3;

        list.forEach((g, idx) => {
          const c = Math.floor(idx / rows);
          const r = idx % rows;
          const x = sp + c * (colW + cGap);
          const y = startY + r * (rowH + rGap);
          const pct = gamePercent(g);

          ctx.fillStyle = theme.card;
          roundRect(ctx, x, y, colW, rowH, Math.min(10, Math.floor(rowH * 0.25)));
          ctx.fill();
          ctx.strokeStyle = theme.line;
          ctx.lineWidth = 1;
          roundRect(ctx, x, y, colW, rowH, Math.min(10, Math.floor(rowH * 0.25)));
          ctx.stroke();

          // Bottom progress strip
          ctx.fillStyle = theme.soft;
          ctx.fillRect(x + 8, y + rowH - barH - 2, colW - 16, barH);
          if (pct > 0) {
            ctx.fillStyle = theme.accent;
            ctx.fillRect(x + 8, y + rowH - barH - 2, Math.max(4, ((colW - 16) * pct) / 100), barH);
          }

          const ptStr = g.timeKnown === false ? "—" : fmtSheetPlaytime(g.hours, playtimeFormat);
          const rightStr = g.total > 0
            ? `${ptStr} · ${cols <= 2 ? `${g.earned}/${g.total} ` : ""}${pct}%`
            : ptStr;
          const maxRightW = Math.floor(colW * (cols >= 3 ? 0.52 : 0.48));
          let effMetaFs = metaFs;
          ctx.font = `700 ${effMetaFs}px Inter, system-ui, sans-serif`;
          while (effMetaFs > 8 && ctx.measureText(rightStr).width > maxRightW) {
            effMetaFs -= 1;
            ctx.font = `700 ${effMetaFs}px Inter, system-ui, sans-serif`;
          }
          const rightShown = truncText(ctx, rightStr, maxRightW);
          const rightW = ctx.measureText(rightShown).width + 12;
          const textY = y + Math.floor((rowH - barH) / 2);

          ctx.textBaseline = "middle";
          ctx.textAlign = "right";
          ctx.fillStyle = g.platinum ? theme.accent : theme.muted;
          ctx.fillText(rightShown, x + colW - 10, textY);

          ctx.textAlign = "left";
          ctx.fillStyle = theme.ink;
          ctx.font = `700 ${titleFs}px Inter, system-ui, sans-serif`;
          ctx.fillText(truncText(ctx, g.title, Math.max(40, colW - rightW - 18)), x + 10, textY);
        });
      }

      drawFooter();
      return;
    }

    // Pack slides 2+
    if (fmt === "pack" && slide > 0) {
      let y = drawHeader(pad, true);
      const start = (slide - 1) * GAMES_PER_SLIDE;
      const slice = stats.sortedByHours.slice(start, start + GAMES_PER_SLIDE);
      const images = await Promise.all(slice.map(g => loadSafeImage(g.art)));

      ctx.fillStyle = theme.ink;
      ctx.font = "800 38px Inter, system-ui, sans-serif";
      ctx.fillText(`Catalog Slide ${slide}/${totalPackSlides - 1}`, pad, y);
      ctx.fillStyle = theme.muted;
      ctx.font = "600 24px Inter, system-ui, sans-serif";
      ctx.fillText(`Games ${start + 1}–${start + slice.length} of ${stats.totalGames}`, pad, y + 48);
      y += 108;

      const rowH = 166;
      const gap = 20;
      slice.forEach((g, idx) => {
        const ry = y + idx * (rowH + gap);
        ctx.fillStyle = theme.card;
        roundRect(ctx, pad, ry, contentW, rowH, 24);
        ctx.fill();
        ctx.strokeStyle = theme.line;
        ctx.lineWidth = 2;
        roundRect(ctx, pad, ry, contentW, rowH, 24);
        ctx.stroke();

        drawCoverOrMonogram(ctx, images[idx], g.title, pad + 18, ry + 18, 130, 130, 18, theme);

        ctx.textAlign = "left";
        ctx.textBaseline = "top";
        ctx.fillStyle = theme.ink;
        ctx.font = "800 32px Inter, system-ui, sans-serif";
        ctx.fillText(truncText(ctx, g.title, contentW - 220), pad + 172, ry + 26);

        ctx.fillStyle = theme.muted;
        ctx.font = "600 24px Inter, system-ui, sans-serif";
        const meta = `${g.platform || "PS5"}${g.custom ? " · Custom" : ""} · ${g.timeKnown === false ? "—" : fmtHours(g.hours, playtimeFormat)} · ${g.total ? `${g.earned}/${g.total} trophies` : "No trophies"}`;
        ctx.fillText(truncText(ctx, meta, contentW - 220), pad + 172, ry + 72);

        const pct = gamePercent(g);
        const barW = contentW - 310;
        ctx.fillStyle = theme.soft;
        roundRect(ctx, pad + 172, ry + 118, barW, 16, 8);
        ctx.fill();
        ctx.fillStyle = theme.accent;
        if (pct > 0) {
          roundRect(ctx, pad + 172, ry + 118, Math.max(16, (barW * pct) / 100), 16, 8);
          ctx.fill();
        }
        ctx.textAlign = "right";
        ctx.fillStyle = theme.accent;
        ctx.font = "800 26px Inter, system-ui, sans-serif";
        ctx.fillText(g.total ? `${pct}%` : "—", cw - pad - 24, ry + 109);
      });
      drawFooter();
      return;
    }

    // Tall full catalog poster
    if (fmt === "tall") {
      let y = drawHeader(pad, true);
      const gap = 18;
      const halfW = (contentW - gap) / 2;
      drawStatTile(ctx, pad, y, halfW, 128, "Games", String(stats.totalGames), theme);
      drawStatTile(ctx, pad + halfW + gap, y, halfW, 128, "Total Hours", fmtHours(stats.totalHours, playtimeFormat), theme, theme.accent);
      y += 148;
      drawStatTile(ctx, pad, y, halfW, 128, "Trophies", String(stats.totalEarned), theme);
      drawStatTile(ctx, pad + halfW + gap, y, halfW, 128, "Avg Completion", `${stats.avgCompletion}%`, theme, theme.accent);
      y += 148;
      drawTierRow(ctx, pad, y, contentW, stats.tiers, theme);
      y += 146;

      const list = stats.sortedByHours;
      const maxRows = twoCol
        ? Math.floor((ch - y - 90) / 112) * 2
        : Math.floor((ch - y - 90) / 118);
      const shown = list.slice(0, Math.max(1, maxRows));
      const images = await Promise.all(shown.map(g => loadSafeImage(g.art)));

      if (twoCol) {
        const colW = (contentW - 18) / 2;
        shown.forEach((g, idx) => {
          const col = idx % 2;
          const row = Math.floor(idx / 2);
          const bx = pad + col * (colW + 18);
          const by = y + row * 112;
          ctx.fillStyle = theme.card;
          roundRect(ctx, bx, by, colW, 98, 16);
          ctx.fill();
          ctx.strokeStyle = theme.line;
          ctx.lineWidth = 1.5;
          roundRect(ctx, bx, by, colW, 98, 16);
          ctx.stroke();

          drawCoverOrMonogram(ctx, images[idx], g.title, bx + 12, by + 12, 74, 74, 12, theme);
          ctx.textAlign = "left";
          ctx.textBaseline = "top";
          ctx.fillStyle = theme.ink;
          ctx.font = "700 22px Inter, system-ui, sans-serif";
          ctx.fillText(truncText(ctx, g.title, colW - 114), bx + 100, by + 20);
          ctx.fillStyle = theme.muted;
          ctx.font = "600 18px Inter, system-ui, sans-serif";
          ctx.fillText(truncText(ctx, `${g.timeKnown === false ? "—" : fmtHours(g.hours, playtimeFormat)} · ${g.earned}/${g.total} (${gamePercent(g)}%)`, colW - 114), bx + 100, by + 54);
        });
      } else {
        shown.forEach((g, idx) => {
          const by = y + idx * 118;
          ctx.fillStyle = theme.card;
          roundRect(ctx, pad, by, contentW, 102, 18);
          ctx.fill();
          ctx.strokeStyle = theme.line;
          ctx.lineWidth = 1.5;
          roundRect(ctx, pad, by, contentW, 102, 18);
          ctx.stroke();

          drawCoverOrMonogram(ctx, images[idx], g.title, pad + 14, by + 14, 74, 74, 12, theme);
          ctx.textAlign = "left";
          ctx.textBaseline = "top";
          ctx.fillStyle = theme.ink;
          ctx.font = "700 26px Inter, system-ui, sans-serif";
          ctx.fillText(truncText(ctx, g.title, contentW - 220), pad + 108, by + 22);
          ctx.fillStyle = theme.muted;
          ctx.font = "600 20px Inter, system-ui, sans-serif";
          ctx.fillText(truncText(ctx, `${g.platform || "PS5"} · ${g.timeKnown === false ? "—" : fmtHours(g.hours, playtimeFormat)} · ${g.earned}/${g.total}`, contentW - 220), pad + 108, by + 58);

          ctx.textAlign = "right";
          ctx.fillStyle = theme.accent;
          ctx.font = "800 26px Inter, system-ui, sans-serif";
          ctx.fillText(g.total ? `${gamePercent(g)}%` : "—", cw - pad - 24, by + 38);
        });
      }
      drawFooter();
      return;
    }

    // Standard summary formats (story, pack slide 0, portrait, square, wide)
    let y = drawHeader(pad, fmt === "square" || fmt === "wide");
    const topGames = stats.sortedByHours.slice(0, fmt === "square" ? 3 : fmt === "wide" ? 4 : 5);
    const images = await Promise.all(topGames.map(g => loadSafeImage(g.art)));

    if (fmt === "wide") {
      const leftW = 780;
      const gap = 20;
      const tileW = (leftW - gap) / 2;
      drawStatTile(ctx, pad, y, tileW, 150, "Games", String(stats.totalGames), theme);
      drawStatTile(ctx, pad + tileW + gap, y, tileW, 150, "Hours Played", fmtHours(stats.totalHours, playtimeFormat), theme, theme.accent);
      drawStatTile(ctx, pad, y + 172, tileW, 150, "Trophies", String(stats.totalEarned), theme);
      drawStatTile(ctx, pad + tileW + gap, y + 172, tileW, 150, "Avg Completion", `${stats.avgCompletion}%`, theme, theme.accent);
      drawTierRow(ctx, pad, y + 346, leftW, stats.tiers, theme);

      const rx = pad + leftW + 56;
      const rw = cw - rx - pad;
      ctx.fillStyle = theme.ink;
      ctx.font = "800 30px Inter, system-ui, sans-serif";
      ctx.fillText("TOP PLAYED GAMES", rx, y);
      topGames.forEach((g, idx) => {
        const ry = y + 54 + idx * 144;
        ctx.fillStyle = theme.card;
        roundRect(ctx, rx, ry, rw, 124, 22);
        ctx.fill();
        ctx.strokeStyle = theme.line;
        ctx.lineWidth = 2;
        roundRect(ctx, rx, ry, rw, 124, 22);
        ctx.stroke();

        drawCoverOrMonogram(ctx, images[idx], g.title, rx + 16, ry + 16, 92, 92, 16, theme);
        ctx.textAlign = "left";
        ctx.textBaseline = "top";
        ctx.fillStyle = theme.ink;
        ctx.font = "800 28px Inter, system-ui, sans-serif";
        ctx.fillText(truncText(ctx, `#${idx + 1} ${g.title}`, rw - 140), rx + 128, ry + 26);
        ctx.fillStyle = theme.muted;
        ctx.font = "600 22px Inter, system-ui, sans-serif";
        ctx.fillText(truncText(ctx, `${g.timeKnown === false ? "—" : fmtHours(g.hours, playtimeFormat)} · ${g.earned}/${g.total} (${gamePercent(g)}%)`, rw - 148), rx + 128, ry + 70);
      });
      drawFooter();
      return;
    }

    const gap = 20;
    const halfW = (contentW - gap) / 2;
    const tileH = fmt === "square" ? 132 : 162;
    drawStatTile(ctx, pad, y, halfW, tileH, "Total Games", String(stats.totalGames), theme);
    drawStatTile(ctx, pad + halfW + gap, y, halfW, tileH, "Total Hours", fmtHours(stats.totalHours, playtimeFormat), theme, theme.accent);
    y += tileH + gap;
    drawStatTile(ctx, pad, y, halfW, tileH, "Trophies Earned", String(stats.totalEarned), theme);
    drawStatTile(ctx, pad + halfW + gap, y, halfW, tileH, "Avg Completion", `${stats.avgCompletion}%`, theme, theme.accent);
    y += tileH + gap;

    drawTierRow(ctx, pad, y, contentW, stats.tiers, theme);
    y += 148;

    ctx.fillStyle = theme.ink;
    ctx.font = "800 28px Inter, system-ui, sans-serif";
    ctx.fillText("TOP PLAYED GAMES", pad, y);
    y += 48;

    const availH = ch - y - 92;
    const rowGap = 16;
    const rowH = Math.min(fmt === "square" ? 104 : 158, Math.floor((availH - rowGap * Math.max(0, topGames.length - 1)) / Math.max(1, topGames.length)));
    topGames.forEach((g, idx) => {
      const ry = y + idx * (rowH + rowGap);
      ctx.fillStyle = theme.card;
      roundRect(ctx, pad, ry, contentW, rowH, 22);
      ctx.fill();
      ctx.strokeStyle = theme.line;
      ctx.lineWidth = 2;
      roundRect(ctx, pad, ry, contentW, rowH, 22);
      ctx.stroke();

      const artSz = Math.max(64, rowH - 28);
      drawCoverOrMonogram(ctx, images[idx], g.title, pad + 16, ry + 14, artSz, artSz, 16, theme);
      ctx.textAlign = "left";
      ctx.textBaseline = "top";
      ctx.fillStyle = theme.ink;
      ctx.font = `800 ${rowH >= 130 ? 30 : 25}px Inter, system-ui, sans-serif`;
      ctx.fillText(truncText(ctx, `#${idx + 1} ${g.title}`, contentW - artSz - 160), pad + artSz + 38, ry + Math.max(18, rowH * 0.22));
      ctx.fillStyle = theme.muted;
      ctx.font = `600 ${rowH >= 130 ? 23 : 20}px Inter, system-ui, sans-serif`;
      ctx.fillText(truncText(ctx, `${g.platform || "PS5"} · ${g.timeKnown === false ? "—" : fmtHours(g.hours, playtimeFormat)} · ${g.earned}/${g.total}`, contentW - artSz - 160), pad + artSz + 38, ry + Math.max(54, rowH * 0.56));

      ctx.textAlign = "right";
      ctx.fillStyle = theme.accent;
      ctx.font = `800 ${rowH >= 130 ? 28 : 24}px Inter, system-ui, sans-serif`;
      ctx.fillText(g.total ? `${gamePercent(g)}%` : "—", cw - pad - 26, ry + rowH / 2 - 14);
    });

    drawFooter();
  }

  useEffect(() => {
    const canvas = canvasRef.current;
    if (!canvas) return;
    let cancelled = false;
    setRendering(true);
    void renderToCanvas(canvas, format, format === "pack" ? Math.min(slideIdx, totalPackSlides - 1) : 0)
      .finally(() => { if (!cancelled) setRendering(false); });
    return () => { cancelled = true; };
  }, [format, allStoryLayout, slideIdx, totalPackSlides, themeId, themeMode, playtimeFormat, profile.displayName, profile.avatarFile, avatarVer, games, trophies]);

  function triggerDownload(blob: Blob, filename: string) {
    const url = URL.createObjectURL(blob);
    const a = document.createElement("a");
    a.href = url;
    a.download = filename;
    document.body.appendChild(a);
    a.click();
    a.remove();
    window.setTimeout(() => URL.revokeObjectURL(url), 1500);
  }

  async function downloadCurrent() {
    const canvas = canvasRef.current;
    if (!canvas) return;
    setBusy(true);
    setStatus("");
    try {
      const blob = await new Promise<Blob | null>(resolve => canvas.toBlob(resolve, "image/png"));
      if (!blob) throw new Error("Export failed");
      const suffix = format === "pack" ? `pack-${slideIdx + 1}` : format === "allstory" ? `all-games-${allStoryLayout}` : format;
      triggerDownload(blob, `playhub-wrapped-${suffix}-${themeId}-${themeMode}.png`);
      setStatus("PNG downloaded.");
    } catch {
      setStatus("Could not export PNG.");
    } finally {
      setBusy(false);
    }
  }

  async function downloadAllSlides() {
    setBusy(true);
    setStatus("");
    try {
      const offscreen = document.createElement("canvas");
      for (let i = 0; i < totalPackSlides; i++) {
        await renderToCanvas(offscreen, "pack", i);
        const blob = await new Promise<Blob | null>(resolve => offscreen.toBlob(resolve, "image/png"));
        if (!blob) continue;
        triggerDownload(blob, `playhub-wrapped-slide-${i + 1}of${totalPackSlides}-${themeId}-${themeMode}.png`);
        await new Promise(r => window.setTimeout(r, 250));
      }
      setStatus(`Downloaded all ${totalPackSlides} story slides.`);
    } catch {
      setStatus("Could not export story pack.");
    } finally {
      setBusy(false);
    }
  }

  return (
    <section className="wrapped-panel" aria-label="Play Hub Wrapped Studio">
      <div className="wrapped-head">
        <div>
          <p className="eyebrow">Canvas Poster Studio · 100% Local</p>
          <h1>Wrapped Studio</h1>
          <p className="muted">Generate crisp, shareable PNG summaries combining all real &amp; custom games styled in any of the 10 themes (Dark or Light mode).</p>
        </div>
      </div>

      <div className="wrapped-controls">
        <div className="wrapped-card">
          <h3>Wrapped Profile</h3>
          <div className="wrapped-row">
            <input
              type="text"
              maxLength={48}
              value={nameDraft}
              onChange={e => setNameDraft(e.target.value)}
              placeholder="Display username"
              aria-label="Wrapped display username"
            />
            <button type="button" className="secondary-btn" disabled={busy} onClick={() => void saveProfileName()}>Save Name</button>
          </div>
          <label className="wrapped-file">
            <span>Custom Avatar (auto-resized 512×512)</span>
            <input type="file" accept="image/png,image/jpeg,image/webp" disabled={busy} onChange={e => void onAvatarPick(e)} />
          </label>
        </div>

        <div className="wrapped-card">
          <div className="theme-card-head">
            <h3>Theme</h3>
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
        </div>
      </div>

      <div className="wrapped-formats" role="group" aria-label="Poster format">
        {FORMATS.map(f => (
          <button
            key={f.id}
            type="button"
            className={format === f.id ? "primary" : "secondary-btn"}
            aria-pressed={format === f.id}
            onClick={() => { setFormat(f.id); setSlideIdx(0); }}
          >
            {f.label} <small>({f.size})</small>
          </button>
        ))}
      </div>

      {format === "allstory" && (
        <div className="wrapped-layout-toggle" role="group" aria-label="All-games story layout">
          <span className="muted">Layout:</span>
          <button type="button" aria-pressed={allStoryLayout === "mosaic"} onClick={() => setAllStoryLayout("mosaic")}>Cover Mosaic Grid</button>
          <button type="button" aria-pressed={allStoryLayout === "sheet"} onClick={() => setAllStoryLayout("sheet")}>Compact Stats Sheet</button>
        </div>
      )}

      {format === "pack" && (
        <div className="wrapped-pack-bar">
          <button type="button" className="secondary-btn" disabled={slideIdx <= 0} onClick={() => setSlideIdx(s => Math.max(0, s - 1))}>← Prev</button>
          <span>Slide {slideIdx + 1} / {totalPackSlides}</span>
          <button type="button" className="secondary-btn" disabled={slideIdx >= totalPackSlides - 1} onClick={() => setSlideIdx(s => Math.min(totalPackSlides - 1, s + 1))}>Next →</button>
          <button type="button" className="primary" disabled={busy} onClick={() => void downloadAllSlides()}>Download All ({totalPackSlides})</button>
        </div>
      )}

      <div className="wrapped-actions">
        <button type="button" className="primary" disabled={busy || rendering} onClick={() => void downloadCurrent()}>
          {rendering ? "Rendering…" : "Download PNG"}
        </button>
        {status && <span className="muted" role="status">{status}</span>}
      </div>

      <div className="wrapped-preview-wrap">
        <canvas ref={canvasRef} className="wrapped-canvas" />
      </div>
    </section>
  );
}
