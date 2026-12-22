import { useEffect, useMemo, useRef, useState, type ChangeEvent } from "react";
import { observedFetch } from "./diagnostics";
import type { Game, WebTrophy } from "./catalog";
import { themeList, tvThemes, type ThemeId, type ThemePalette } from "../../../trofy/themes";

type FormatId = "story" | "pack" | "tall" | "portrait" | "square" | "wide";

const FORMATS: { id: FormatId; label: string; size: string }[] = [
  { id: "story", label: "9:16 Story", size: "1080×1920" },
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

function fmtHours(hours: number): string {
  const mins = Math.max(0, Math.round(hours * 60));
  const h = Math.floor(mins / 60);
  const m = mins % 60;
  if (!h && !m) return "0h";
  return m ? `${h}h ${m}m` : `${h}h`;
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
    img.crossOrigin = "same-origin";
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
  ctx.font = `800 ${h > 160 ? 54 : 44}px Inter, system-ui, sans-serif`;
  ctx.fillText(truncText(ctx, value, w - 52), x + 28, y + 66);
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

export function WrappedStudio({
  games,
  trophies,
  themeId,
  onSelectTheme,
  live,
}: {
  games: readonly Game[];
  trophies: readonly WebTrophy[];
  themeId: ThemeId;
  onSelectTheme: (id: ThemeId) => void;
  live: boolean;
}) {
  const [format, setFormat] = useState<FormatId>("story");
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
  const theme = tvThemes[themeId] || tvThemes.blue;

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
      setStatus("Avatar saved to /data/trofy/.");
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
      ctx.fillText("TROFY WRAPPED", pad + avSize + 28, y + (compact ? 10 : 18));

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
      ctx.fillText(`Trofy · ${theme.name} · ${stats.totalGames} Games`, cw / 2, ch - 34);
      ctx.textAlign = "left";
    };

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
        const meta = `${g.platform || "PS5"}${g.custom ? " · Custom" : ""} · ${g.timeKnown === false ? "—" : fmtHours(g.hours)} · ${g.total ? `${g.earned}/${g.total} trophies` : "No trophies"}`;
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
      drawStatTile(ctx, pad + halfW + gap, y, halfW, 128, "Total Hours", fmtHours(stats.totalHours), theme, theme.accent);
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
          ctx.fillText(truncText(ctx, `${g.timeKnown === false ? "—" : fmtHours(g.hours)} · ${g.earned}/${g.total} (${gamePercent(g)}%)`, colW - 114), bx + 100, by + 54);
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
          ctx.fillText(`${g.platform || "PS5"} · ${g.timeKnown === false ? "—" : fmtHours(g.hours)} · ${g.earned}/${g.total}`, pad + 108, by + 58);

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
      drawStatTile(ctx, pad + tileW + gap, y, tileW, 150, "Hours Played", fmtHours(stats.totalHours), theme, theme.accent);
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
        ctx.fillText(`${g.timeKnown === false ? "—" : fmtHours(g.hours)} · ${g.earned}/${g.total} (${gamePercent(g)}%)`, rx + 128, ry + 70);
      });
      drawFooter();
      return;
    }

    const gap = 20;
    const halfW = (contentW - gap) / 2;
    const tileH = fmt === "square" ? 132 : 162;
    drawStatTile(ctx, pad, y, halfW, tileH, "Total Games", String(stats.totalGames), theme);
    drawStatTile(ctx, pad + halfW + gap, y, halfW, tileH, "Total Hours", fmtHours(stats.totalHours), theme, theme.accent);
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
      ctx.fillText(`${g.platform || "PS5"} · ${g.timeKnown === false ? "—" : fmtHours(g.hours)} · ${g.earned}/${g.total}`, pad + artSz + 38, ry + Math.max(54, rowH * 0.56));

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
  }, [format, slideIdx, totalPackSlides, themeId, profile.displayName, profile.avatarFile, avatarVer, games, trophies]);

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
      const suffix = format === "pack" ? `pack-${slideIdx + 1}` : format;
      triggerDownload(blob, `trofy-wrapped-${suffix}-${themeId}.png`);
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
        triggerDownload(blob, `trofy-wrapped-slide-${i + 1}of${totalPackSlides}-${themeId}.png`);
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
    <section className="wrapped-panel" aria-label="Trofy Wrapped Studio">
      <div className="wrapped-head">
        <div>
          <p className="eyebrow">Canvas Poster Studio · 100% Local</p>
          <h1>Wrapped Studio</h1>
          <p className="muted">Generate crisp, shareable PNG summaries combining all real &amp; custom games styled in any of the 10 themes.</p>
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
          <h3>Theme</h3>
          <div className="theme-swatch-grid">
            {themeList.map(t => (
              <button
                key={t.id}
                type="button"
                className="theme-swatch"
                aria-pressed={themeId === t.id}
                onClick={() => onSelectTheme(t.id)}
              >
                <span className="swatch-dot" style={{ background: t.accent, borderColor: t.bg }} />
                <span>{t.name}</span>
              </button>
            ))}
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
