import { useEffect, useMemo, useLayoutEffect, useRef, useState } from "react";
import { FocusScope, Image, View, useNavigationEvents } from "@ps5-react/core";
import type { Memory } from "./model";
import { playedDate } from "./model";
import { useCollectionPage } from "./collection-pages";
import { useOriginalArtState, prefetchArtwork, cancelPrefetchArtwork } from "./original-art";
import { captureTitle } from "./i18n";
import { playTone, useExperience } from "./experience";
import { ControlHint } from "./footer";
import { art } from "./art";
import { Box, Label } from "./ui";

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
  // Pure edge-to-edge media by default: HUD is OFF until Square is explicitly pressed.
  const [hudVisible, setHudVisible] = useState(false);
  const [cursor, setCursor] = useState("");
  const [hasMore, setHasMore] = useState(canPageGame);
  const seenCursors = useRef(new Set<string>([""]));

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
  const positionRef = useRef(0);
  const durationRef = useRef(active.durationMs ?? 0);
  const pendingSeekRef = useRef<{ targetMs: number; expiresAt: number } | null>(null);

  const video = active.kind === "video";
  const playableVideo = video && /\.(mp4|webm)$/i.test(active.id);
  const display = globalThis.__trofyDisplay;
  useLayoutEffect(()=>{
    globalThis.__trofyArtwork?.mediaPriority?.(true,playableVideo);
    return ()=>globalThis.__trofyArtwork?.mediaPriority?.(true,false);
  },[playableVideo]);

  // Frame-1 instant 4K check: if native GL texture LRU already holds this photo,
  // bind it immediately on frame 1 with zero blurry thumbnail flash.
  const cachedInDisplay = !video && !active.artKey && Boolean(display?.hasPhoto?.(active.id));
  const original = useOriginalArtState("photo", active.id, !active.artKey && !video);
  // Present the original directly. Keep the dark transition quiet for fast hits.
  const [waitingFor,setWaitingFor]=useState("");
  useEffect(()=>{
    if(video||active.artKey||cachedInDisplay||original.source)return;
    const timer=setTimeout(()=>setWaitingFor(active.id),200);
    return ()=>clearTimeout(timer);
  },[active.id,video,active.artKey,cachedInDisplay,original.source]);
  const source = original.source ?? art[active.artKey as keyof typeof art];
  const photoError = !video && !cachedInDisplay && !original.source && original.error
    ? `${original.error}${original.error.includes("errno=") ? "" : " errno=n/a"} · ${Array.from(active.id).slice(-48).join("")}`
    : "";
  const resolution = !video && original.width && original.height ? ` · ${original.width} × ${original.height}` : "";
  const photos = useMemo(() => items.filter(item => item.kind !== "video"), [items]);
  const [telemetry, setTelemetry] = useState("");

  const showHud = hudVisible;

  useEffect(() => {
    if(!live||video||active.artKey)return;
    const slots=globalThis.__trofyArtwork?.memory?.().photoNeighbors??0;
    for (const offset of [1, -1].slice(0,slots)) {
      const neighbor = items[currentIdx + offset];
      if (neighbor && !neighbor.artKey && neighbor.kind!=="video") prefetchArtwork("photo", neighbor.id);
    }
    return ()=>cancelPrefetchArtwork("photo");
  }, [currentIdx, items, live, video, active.artKey]);

  useLayoutEffect(() => {
    if (!display) return;
    const readyKey = (!video && (cachedInDisplay || original.source)) || (video && original.source) ? active.id : "";
    display.photo(readyKey, showHud);
  }, [active.id, video, cachedInDisplay, original.source, showHud, display]);

  useLayoutEffect(() => () => {
    display?.control("dismiss");
  }, [display]);

  useEffect(() => {
    setPaused(false);
    setVideoError("");
    setTelemetry("");
    pendingSeekRef.current = null;
    positionRef.current = 0;
    durationRef.current = active.durationMs ?? 0;
    setPositionMs(0);
    setDurationMs(active.durationMs ?? 0);
    if (!playableVideo || !display?.video(active.id)) {
      setPlaying(false);
      if (playableVideo) {
        const info = display?.progress?.();
        setVideoError(info?.error || "Playback unavailable for this clip");
      }
      return;
    }
    setPlaying(true);
    let timer: ReturnType<typeof setTimeout>;
    function poll() {
      const info = display?.progress?.();
      if (info) {
        setTelemetry(info.telemetry ?? "");
        if (info.durationMs > 0) {
          durationRef.current = info.durationMs;
          setDurationMs(info.durationMs);
        }
        const pending = pendingSeekRef.current;
        if (pending) {
          const settled =
            info.seeking === false ||
            (info.seeking === undefined && Math.abs(info.positionMs - pending.targetMs) <= 2000) ||
            Date.now() >= pending.expiresAt;
          if (settled) {
            pendingSeekRef.current = null;
            positionRef.current = info.positionMs;
            setPositionMs(info.positionMs);
          }
        } else {
          positionRef.current = info.positionMs;
          setPositionMs(info.positionMs);
        }
        if (info.error) setVideoError(info.error);
        if (!info.playing) {
          pendingSeekRef.current = null;
          setPlaying(false);
          setPaused(false);
          display?.control("stop");
          return;
        }
      } else if (!display?.playing()) {
        pendingSeekRef.current = null;
        setPlaying(false);
        setPaused(false);
        display?.control("stop");
        return;
      }
      timer = setTimeout(poll, 150);
    }
    timer = setTimeout(poll, 150);
    return () => {
      clearTimeout(timer);
      pendingSeekRef.current = null;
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
    display?.control("dismiss");
    setSlideshow(false);
    setHudVisible(false);
    playTone(preferences.sound);
    setCurrentId(next.id);
  }

  useNavigationEvents(event => {
    if (event.type !== "move" || !(event.direction === "left" || event.direction === "right")) return;
    const left = event.direction === "left";
    if (playing) {
      const dur = durationRef.current || (active.durationMs ?? 0);
      const pending = pendingSeekRef.current;
      const base = pending && Date.now() < pending.expiresAt ? pending.targetMs : positionRef.current;
      const raw = base + (left ? -10000 : 10000);
      const target = Math.max(0, dur > 0 ? Math.min(dur, raw) : raw);
      pendingSeekRef.current = { targetMs: target, expiresAt: Date.now() + 2500 };
      positionRef.current = target;
      setPositionMs(target);
      display?.control(left ? "rewind" : "forward");
    } else {
      step(left ? -1 : 1);
    }
  });

  function toggle() {
    if (!playing) return;
    const nextPaused = !paused;
    display?.control(nextPaused ? "pause" : "resume");
    setPaused(nextPaused);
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
            setHudVisible(v => !v);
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
        ) : !cachedInDisplay && !playing && !video && !photoError && waitingFor===active.id ? (
          <Box w={1600} h={900} style={{ alignItems: "center", justifyContent: "center" }}>
            <Label size={22} color="#B7C9DD">
              Carregando imagem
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
                {playing && telemetry ? <Label translate={false} color="#FFFFFF" size={13} lines={1} style={{ width: 1160 }}>{telemetry}</Label> : null}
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
        ) : photoError || (video && !playing && videoError) ? (
          <Box x={80} y={828} w={1440} h={36} c="#071120CC" style={{ borderRadius: 8, paddingLeft: 16, paddingRight: 16, justifyContent: "center", overflow: "hidden" }}>
            <Label translate={false} size={16} color="#D4E7FA" lines={1} style={{ width: 1408 }}>
              {photoError || fallbackNote}
            </Label>
          </Box>
        ) : null}
      </FocusScope>
    </Box>
  );
}
