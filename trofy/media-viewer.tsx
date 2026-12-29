import { useEffect, useLayoutEffect, useRef, useState } from "react";
import { FocusScope, Image, View, useNavigationEvents } from "@ps5-react/core";
import type { Memory } from "./model";
import { playedDate } from "./model";
import { useCollectionPage } from "./collection-pages";
import { useOriginalArtState, prefetchArtwork } from "./original-art";
import { captureTitle } from "./i18n";
import { playTone, useExperience } from "./experience";
import { ControlHint } from "./footer";
import { art } from "./art";
import { Box, Label } from "./ui";

const VIDEO_HUD_AUTOHIDE_MS = 3000;

function mergeMemories(current: Memory[], incoming: Memory[]): Memory[] {
  if (!incoming.length) return current;
  const seen = new Set(current.map(item => item.id));
  const added = incoming.filter(item => !seen.has(item.id));
  return added.length ? [...current, ...added] : current;
}

function formatTimeMs(ms: number): string {
  const sec = Math.max(0, Math.floor(ms / 1000));
  const m = Math.floor(sec / 60);
  const s = sec % 60;
  return `${m}:${String(s).padStart(2, "0")}`;
}

export function MediaViewer({
  initial,
  initialList,
  live,
  close,
}: {
  initial: Memory;
  initialList: Memory[];
  live: boolean;
  close: () => void;
}) {
  const { preferences } = useExperience();
  const gameId = initial.gameId;
  const canPageGame = live && /^(PPSA|CUSA|CUST)\d{5}$/.test(gameId) && initialList.every(item => item.gameId === gameId);
  const [items, setItems] = useState<Memory[]>(() => (initialList.length ? initialList : [initial]));
  const [currentId, setCurrentId] = useState(initial.id);
  const [hudHidden, setHudHidden] = useState(false);
  const [videoHudVisible, setVideoHudVisible] = useState(true);
  const [cursor, setCursor] = useState("");
  const [hasMore, setHasMore] = useState(canPageGame);
  const seenCursors = useRef(new Set<string>([""]));
  const hudTimer = useRef<ReturnType<typeof setTimeout> | undefined>(undefined);

  const currentIdx = Math.max(0, items.findIndex(item => item.id === currentId));
  const active = items[currentIdx] ?? initial;

  const shouldFetchPage = canPageGame && hasMore && items.length < 512;
  const page = useCollectionPage("media", gameId, cursor, shouldFetchPage);

  useEffect(() => {
    if (!shouldFetchPage || !page.value || (page.value.mediaMore && !page.value.mediaCursor)) return;
    const memories = page.value.memories.filter(m => m.gameId === gameId);
    if (memories.length) {
      setItems(prev => mergeMemories(prev, memories));
    }
    const nextCursor = page.value.mediaMore && page.value.mediaCursor ? page.value.mediaCursor : "";
    if (nextCursor && !seenCursors.current.has(nextCursor)) {
      seenCursors.current.add(nextCursor);
      setCursor(nextCursor);
    } else {
      setHasMore(false);
    }
  }, [shouldFetchPage, page.value, gameId]);

  useEffect(() => {
    if (page.error) setHasMore(false);
  }, [page.error]);

  const [slideshow, setSlideshow] = useState(false);
  const [playing, setPlaying] = useState(false);
  const [paused, setPaused] = useState(false);
  const [videoError, setVideoError] = useState("");
  const [positionMs, setPositionMs] = useState(0);
  const [durationMs, setDurationMs] = useState(active.durationMs ?? 0);

  const video = active.kind === "video";
  const playableVideo = video && /\.(mp4|webm)$/i.test(active.id);
  const display = globalThis.__trofyDisplay;

  // Frame-1 instant 4K check: if native GL texture LRU already holds this photo,
  // bind it immediately on frame 1 with zero blurry thumbnail flash.
  const cachedInDisplay = !video && !active.artKey && Boolean(display?.hasPhoto?.(active.id));
  const original = useOriginalArtState("photo", active.id, !active.artKey && (!playableVideo || !playing));
  // Never flash a blurry thumbnail for photos when native 4K is loading/cached;
  // only show sidecar thumbnail for video stills when video isn't playing.
  const videoThumb = video && !original.source
    ? globalThis.__trofyArtwork?.peek?.("mediaThumb", active.id)?.source
    : undefined;
  const source = original.source ?? (video ? videoThumb : undefined) ?? art[active.artKey as keyof typeof art];
  const resolution = !video && original.width && original.height ? ` · ${original.width} × ${original.height}` : "";
  const photos = items.filter(item => item.kind !== "video");

  const showHud = !hudHidden && (!playing || videoHudVisible);

  // Full-screen lookahead: pre-decode N+1 and N-1 at native 4K in the background
  // so flipping Left/Right or L1/R1 transitions straight from crisp 4K to crisp 4K.
  useEffect(() => {
    for (const offset of [1, -1]) {
      const neighbor = items[currentIdx + offset];
      if (!neighbor || neighbor.artKey) continue;
      if (neighbor.kind === "video") {
        prefetchArtwork("mediaThumb", neighbor.id);
      } else {
        prefetchArtwork("photo", neighbor.id);
        display?.prefetchPhoto?.(neighbor.id);
      }
    }
  }, [currentIdx, items, display]);

  function clearHudTimer() {
    if (hudTimer.current !== undefined) {
      clearTimeout(hudTimer.current);
      hudTimer.current = undefined;
    }
  }

  function wakeVideoHud() {
    clearHudTimer();
    setVideoHudVisible(true);
    if (!hudHidden) {
      hudTimer.current = setTimeout(() => {
        hudTimer.current = undefined;
        setVideoHudVisible(false);
      }, VIDEO_HUD_AUTOHIDE_MS);
    }
  }

  useLayoutEffect(() => {
    if (!display) return;
    const readyKey = (!video && (cachedInDisplay || original.source)) || (video && original.source) ? active.id : "";
    display.photo(readyKey, showHud);
  }, [active.id, video, cachedInDisplay, original.source, showHud, display]);

  useLayoutEffect(() => () => {
    clearHudTimer();
    display?.control("dismiss");
  }, [display]);

  useEffect(() => {
    setPaused(false);
    setVideoError("");
    setPositionMs(0);
    setDurationMs(active.durationMs ?? 0);
    clearHudTimer();
    setVideoHudVisible(true);
    if (!playableVideo || !display?.video(active.id)) {
      setPlaying(false);
      if (playableVideo) {
        const info = display?.progress?.();
        setVideoError(info?.error || "Playback unavailable for this clip");
      }
      return;
    }
    setPlaying(true);
    wakeVideoHud();
    let timer: ReturnType<typeof setTimeout>;
    function poll() {
      const info = display?.progress?.();
      if (info) {
        setPositionMs(info.positionMs);
        if (info.durationMs > 0) setDurationMs(info.durationMs);
        if (info.error) setVideoError(info.error);
        if (!info.playing) {
          setPlaying(false);
          setPaused(false);
          setVideoHudVisible(true);
          clearHudTimer();
          display?.control("stop");
          return;
        }
      } else if (!display?.playing()) {
        setPlaying(false);
        setPaused(false);
        setVideoHudVisible(true);
        clearHudTimer();
        display?.control("stop");
        return;
      }
      timer = setTimeout(poll, 150);
    }
    timer = setTimeout(poll, 150);
    return () => {
      clearTimeout(timer);
      clearHudTimer();
      display.control("stop");
    };
  }, [active.id, playableVideo, display]);

  useEffect(() => {
    if (!slideshow || video || photos.length < 2) return;
    const timer = setTimeout(() => {
      const next = (photos.findIndex(m => m.id === active.id) + 1) % photos.length;
      setCurrentId(photos[next].id);
    }, 5000);
    return () => clearTimeout(timer);
  }, [active.id, slideshow, video, photos.length]);

  function step(delta: number) {
    const next = items[currentIdx + delta];
    if (!next) return;
    clearHudTimer();
    display?.control("dismiss");
    setSlideshow(false);
    playTone(preferences.sound);
    setCurrentId(next.id);
  }

  useNavigationEvents(event => {
    if (event.type !== "move" || !(event.direction === "left" || event.direction === "right")) return;
    const left = event.direction === "left";
    if (playing) {
      display?.control(left ? "rewind" : "forward");
      wakeVideoHud();
    } else {
      step(left ? -1 : 1);
    }
  });

  function toggle() {
    if (!playing) return;
    const nextPaused = !paused;
    display?.control(nextPaused ? "pause" : "resume");
    setPaused(nextPaused);
    if (nextPaused) {
      clearHudTimer();
      setVideoHudVisible(true);
    } else {
      wakeVideoHud();
    }
  }

  const counterLabel = `${currentIdx + 1} / ${items.length}${hasMore ? "+" : ""}`;
  const totalDur = durationMs || (active.durationMs ?? 0);
  const progressRatio = totalDur > 0 ? Math.max(0, Math.min(1, positionMs / totalDur)) : 0;
  const fallbackNote = videoError
    ? `Unable to play clip · ${videoError}`
    : /\.webm$/i.test(active.id)
    ? "WebM clip · Unsupported or unreadable video stream"
    : "Clip preview · Unsupported or unreadable video stream";

  return (
    <Box w={1600} h={900} c="#000000" style={{ zIndex: 12 }}>
      <FocusScope
        autoFocus
        trap
        onBack={() => {
          close();
          return true;
        }}
        onAction={(action: string) => {
          if (action === "l1" || action === "r1") {
            step(action === "l1" ? -1 : 1);
            return true;
          }
          if (action === "square") {
            setHudHidden(v => {
              const next = !v;
              if (!next && playing) wakeVideoHud();
              return next;
            });
            return true;
          }
          if (action === "triangle") {
            if (!video && photos.length > 1) setSlideshow(v => !v);
            return true;
          }
          return ["l2", "r2", "touchpad"].includes(action);
        }}
      >
        <View
          focusable
          focusKey="media-viewer-focus"
          onPress={toggle}
          nextFocusLeft="media-viewer-focus"
          nextFocusRight="media-viewer-focus"
          nextFocusUp="media-viewer-focus"
          nextFocusDown="media-viewer-focus"
          style={{ position: "absolute", left: 0, top: 0, width: 1, height: 1, opacity: 0 }}
        />
        {!cachedInDisplay && source ? (
          <Image source={source} resizeMode="contain" style={{ width: 1600, height: 900 }} />
        ) : !cachedInDisplay && !playing ? (
          <Box w={1600} h={900} style={{ alignItems: "center", justifyContent: "center" }}>
            <Label size={22} color="#B7C9DD">
              {original.pending ? "Carregando imagem" : "Imagem indisponível nesta leitura"}
            </Label>
          </Box>
        ) : null}

        {showHud ? (
          <>
            {/* Top HUD bar: strictly anchored inside logical TV safe area [80, 1520]. */}
            <Box x={0} y={0} w={1600} h={92} c="#071120DD">
              <Box x={80} y={0} w={1160} h={92} style={{ justifyContent: "center", overflow: "hidden" }}>
                <Label translate={false} size={24} bold color="#FFFFFF" lines={1} style={{ width: 1160 }}>
                  {captureTitle(active.title)}
                </Label>
              </Box>
              <Box x={1260} y={0} w={260} h={92} style={{ justifyContent: "center", alignItems: "flex-end" }}>
                <Label translate={false} size={18} bold color="#FFFFFF" lines={1} style={{ width: 260, textAlign: "right" }}>
                  {counterLabel}
                </Label>
              </Box>
            </Box>

            {/* Bottom HUD bar: strictly anchored inside logical TV safe area [80, 1520]. */}
            <Box x={0} y={784} w={1600} h={116} c="#071120DD">
              {playing ? (
                <Box x={80} y={18} w={1440} h={24}>
                  <Box x={0} y={9} w={1276} h={6} c="#FFFFFF30" style={{ borderRadius: 3 }}>
                    <Box x={0} y={0} w={Math.round(1276 * progressRatio)} h={6} c="#0864F7" style={{ borderRadius: 3 }} />
                  </Box>
                  <Box x={1292} y={0} w={148} h={24} style={{ justifyContent: "center", alignItems: "flex-end" }}>
                    <Label translate={false} size={14} bold color="#FFFFFF" lines={1} style={{ width: 148, textAlign: "right" }}>
                      {totalDur > 0 ? `${formatTimeMs(positionMs)} / ${formatTimeMs(totalDur)}` : formatTimeMs(positionMs)}
                    </Label>
                  </Box>
                </Box>
              ) : video && !playing ? (
                <Box x={80} y={14} w={1440} h={28} style={{ justifyContent: "center", overflow: "hidden" }}>
                  <Label translate={false} size={17} color="#D4E7FA" lines={1} style={{ width: 1440 }}>
                    {fallbackNote}
                  </Label>
                </Box>
              ) : null}

              <Box x={80} y={playing ? 52 : video ? 48 : 34} w={560} h={40} style={{ justifyContent: "center", overflow: "hidden" }}>
                <Label translate={false} size={19} color="#FFFFFF" lines={1} style={{ width: 560 }}>
                  {playedDate(active.date)}{resolution}
                </Label>
              </Box>
              <Box x={640} y={playing ? 52 : video ? 48 : 34} w={880} h={40} style={{ flexDirection: "row", alignItems: "center", justifyContent: "flex-end", gap: 18 }}>
                {playing ? <ControlHint control="X" label={paused ? "Play" : "Pause"} color="#FFFFFF" /> : null}
                {playing || items.length > 1 ? <ControlHint control="← →" label={playing ? "-10s / +10s" : "Navegar"} color="#FFFFFF" /> : null}
                {items.length > 1 ? <ControlHint control="L1 / R1" label="Navegar" color="#FFFFFF" /> : null}
                {!video && photos.length > 1 ? <ControlHint control="△" label={slideshow ? "Stop slideshow" : "Slideshow"} color="#FFFFFF" /> : null}
                <ControlHint control="square" label="HUD" color="#FFFFFF" />
                <ControlHint control="○" label="Voltar" color="#FFFFFF" />
              </Box>
            </Box>
          </>
        ) : null}
      </FocusScope>
    </Box>
  );
}
