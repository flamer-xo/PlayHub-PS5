import { useEffect, useRef, useState } from "react";
import { FocusScope, View, useNavigationEvents } from "@ps5-react/core";
import type { Memory } from "./model";
import { playedDate } from "./model";
import { useCollectionPage } from "./collection-pages";
import { prefetchArtwork } from "./original-art";
import { captureTitle } from "./i18n";
import { cue, playTone, useExperience } from "./experience";
import { ControlHint } from "./footer";
import { Box, Label, MediaBackdrop, MemoryImage } from "./ui";

function mergeMemories(current: Memory[], incoming: Memory[]): Memory[] {
  if (!incoming.length) return current;
  const seen = new Set(current.map(item => item.id));
  const added = incoming.filter(item => !seen.has(item.id));
  return added.length ? [...current, ...added] : current;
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
  const [fullscreen, setFullscreen] = useState(false);
  const [cursor, setCursor] = useState("");
  const [hasMore, setHasMore] = useState(canPageGame);
  const seenCursors = useRef(new Set<string>([""]));

  const currentIdx = Math.max(0, items.findIndex(item => item.id === currentId));
  const active = items[currentIdx] ?? initial;

  // Fetch all pages of this game's captures progressively so the user can browse every capture seamlessly.
  const shouldFetchPage = canPageGame && hasMore && items.length < 300;
  const page = useCollectionPage("media", gameId, cursor, shouldFetchPage);

  useEffect(() => {
    if (!shouldFetchPage || !page.value) return;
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

  // Preload adjacent captures so moving Left/Right feels instant without a loading screen.
  useEffect(() => {
    for (const offset of [1, 2, -1]) {
      const neighbor = items[currentIdx + offset];
      if (!neighbor || neighbor.artKey) continue;
      prefetchArtwork("mediaThumb", neighbor.id);
      if (neighbor.kind !== "video") prefetchArtwork("photo", neighbor.id);
    }
  }, [currentIdx, items]);

  const step = (delta: number) => {
    if (items.length <= 1) return;
    const nextIdx = currentIdx + delta;
    if (nextIdx < 0 || nextIdx >= items.length) return;
    playTone(preferences.sound);
    setCurrentId(items[nextIdx].id);
  };

  useNavigationEvents(event => {
    if (event.type !== "move") return;
    if (event.direction === "left") step(-1);
    else if (event.direction === "right") step(1);
  });

  const totalItems = items.length;
  const counterLabel = totalItems > 1 ? `${currentIdx + 1} / ${totalItems}${hasMore ? "+" : ""}` : "";

  return (
    <Box w={1600} h={900} style={{ zIndex: 12 }}>
      <MediaBackdrop memory={active} />
      <FocusScope
        autoFocus
        trap
        onBack={() => {
          if (fullscreen) {
            playTone(cue.key);
            setFullscreen(false);
            return true;
          }
          close();
          return true;
        }}
        onAction={(action: string) => {
          if (action === "l1") { step(-1); return true; }
          if (action === "r1") { step(1); return true; }
          if (action === "square") { playTone(cue.key); setFullscreen(v => !v); return true; }
          return ["confirm", "l2", "r2", "triangle", "touchpad"].includes(action);
        }}
      >
        <View
          focusable
          focusKey="media-viewer-focus"
          nextFocusLeft="media-viewer-focus"
          nextFocusRight="media-viewer-focus"
          nextFocusUp="media-viewer-focus"
          nextFocusDown="media-viewer-focus"
          style={{ position: "absolute", left: 0, top: 0, width: 1, height: 1, opacity: 0 }}
        />
        {fullscreen ? (
          <Box x={0} y={0} w={1600} h={900} c="#000000">
            <MemoryImage memory={active} width={1600} height={900} />
          </Box>
        ) : (
          <>
            <Box x={110} y={45} w={1380}>
              <View
                style={{
                  flexDirection: "row",
                  justifyContent: "space-between",
                  alignItems: "center",
                }}
              >
                <Label translate={false} size={24} color="#FFFFFF" bold>
                  {captureTitle(active.title)}
                </Label>
                {counterLabel ? (
                  <Label translate={false} size={18} bold color="#C8D4E0">
                    {counterLabel}
                  </Label>
                ) : null}
              </View>
            </Box>
            <Box x={110} y={112}>
              <MemoryImage memory={active} width={1380} height={665} />
            </Box>
            {active.kind === "video" ? (
              <Box x={110} y={784} w={1380}>
                <Label size={19} color="#D0DBE6">Prévia do clipe</Label>
              </Box>
            ) : null}
            <Box x={110} y={825} w={1380}>
              <View
                style={{
                  flexDirection: "row",
                  justifyContent: "space-between",
                  alignItems: "center",
                }}
              >
                <Label color="#C8D4E0" size={18}>
                  {playedDate(active.date)} · {active.artKey ? "Imagem ilustrativa" : active.kind === "video" ? "Prévia de vídeo local" : "Captura local"}
                </Label>
                <View style={{ flexDirection: "row", alignItems: "center", gap: 22 }}>
                  {totalItems > 1 ? <ControlHint control="← →" label="Navegar" color="#C8D4E0" /> : null}
                  <ControlHint control="square" label="Tela cheia" color="#C8D4E0" />
                  <ControlHint control="○" label="Voltar" color="#C8D4E0" />
                </View>
              </View>
            </Box>
          </>
        )}
      </FocusScope>
    </Box>
  );
}
