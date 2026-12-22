import { useEffect, useRef, useState } from "react";
import { FocusScope, useFocus } from "@ps5-react/core";
import type { Game } from "./model";
import type { Colors } from "./ui";
import { Box, Button, Label } from "./ui";
import { cue, playSectionTone, playTone, useExperience } from "./experience";

declare global {
  var __trofyPlaytime: {
    set(id: string, minutes: number): boolean;
    reset(id: string): boolean;
    poll(): { stored?: boolean; id?: string; minutes?: number; reset?: boolean; error?: string } | null;
  } | undefined;
}

const MAX_MINUTES = 6000000;

function formatStep(totalMinutes: number): string {
  const m = Math.max(0, Math.round(totalMinutes));
  const h = Math.floor(m / 60);
  const rem = m % 60;
  return `${h} h ${String(rem).padStart(2, "0")} min`;
}

export function PlaytimeEditorModal({
  p,
  game,
  onClose,
  onSaved,
}: {
  p: Colors;
  game: Game;
  onClose: () => void;
  onSaved: (id: string, minutes: number, reset: boolean) => void;
}) {
  const { preferences } = useExperience();
  const { focus } = useFocus();
  const initial = game.timeKnown === false ? 0 : Math.max(0, Math.round(game.minutes));
  const [minutes, setMinutes] = useState(initial);
  const [busy, setBusy] = useState(false);
  const [error, setError] = useState("");
  const alive = useRef(true);
  const timer = useRef<ReturnType<typeof setTimeout> | null>(null);

  useEffect(() => {
    alive.current = true;
    focus("playtime-save");
    return () => {
      alive.current = false;
      if (timer.current) clearTimeout(timer.current);
    };
  }, [focus]);

  function step(delta: number) {
    if (busy) return;
    setError("");
    setMinutes((cur) => Math.max(0, Math.min(MAX_MINUTES, cur + delta)));
    if (preferences.sound >= 0) playTone(preferences.sound);
  }

  function submit(reset: boolean) {
    if (busy) return;
    if (reset && game.custom) return;
    const bridge = globalThis.__trofyPlaytime;
    if (!bridge) {
      setError("Playtime saving unavailable in this session.");
      return;
    }
    setBusy(true);
    setError("");
    const started = reset ? bridge.reset(game.id) : bridge.set(game.id, minutes);
    if (!started) {
      setBusy(false);
      setError("Busy. Please try again.");
      return;
    }
    let attempts = 0;
    const poll = () => {
      if (!alive.current) return;
      const result = bridge.poll();
      if (result) {
        setBusy(false);
        if (result.stored) {
          if (preferences.sound >= 0) playSectionTone(cue.record);
          onSaved(game.id, typeof result.minutes === "number" ? result.minutes : minutes, Boolean(result.reset));
          onClose();
        } else {
          setError(result.error || "Could not save playtime.");
        }
        return;
      }
      if (++attempts > 160) {
        setBusy(false);
        setError("Save timed out.");
        return;
      }
      timer.current = setTimeout(poll, 50);
    };
    timer.current = setTimeout(poll, 50);
  }

  return (
    <Box w={1600} h={900} c="#071426B8" style={{ zIndex: 70 }}>
      <FocusScope
        autoFocus
        trap
        onBack={() => {
          if (!busy) {
            if (preferences.sound >= 0) playSectionTone(cue.back);
            onClose();
          }
          return true;
        }}
        onAction={(a: string) => {
          if (a === "l1") { step(-600); return true; }
          if (a === "r1") { step(600); return true; }
          if (a === "left") { step(-60); return true; }
          if (a === "right") { step(60); return true; }
          if (a === "up") { step(15); return true; }
          if (a === "down") { step(-15); return true; }
          if (a === "triangle" && !game.custom) { submit(true); return true; }
          return ["l2", "r2", "square", "touchpad"].includes(a);
        }}
      >
        <Box x={470} y={230} w={660} h={430} c={p.card} style={{ padding: 36, borderRadius: 22 }}>
          <Label size={28} bold color={p.ink}>Edit Playtime</Label>
          <Label translate={false} size={18} color={p.muted} lines={1} style={{ marginTop: 8 }}>{game.title}</Label>
          <Box y={118} w={588} h={96} c={p.soft} style={{ borderRadius: 16, alignItems: "center", justifyContent: "center" }}>
            <Label translate={false} size={46} bold color={p.accent}>{formatStep(minutes)}</Label>
          </Box>
          <Label translate={false} size={15} color={p.muted} style={{ marginTop: 14, textAlign: "center" }}>
            L1 / R1: ±10 h · Left / Right: ±1 h · Up / Down: ±15 min
          </Label>
          {error ? <Label translate={false} size={15} color="#E05252" style={{ marginTop: 10 }}>{error}</Label> : null}
          <Box y={272} w={588} style={{ flexDirection: "row", gap: 14, justifyContent: "center" }}>
            <Button p={p} focusKey="playtime-save" onPress={() => submit(false)}>
              <Label color={p.ink}>{busy ? "Saving…" : "Save (X)"}</Label>
            </Button>
            {!game.custom ? (
              <Button p={p} focusKey="playtime-reset" onPress={() => submit(true)}>
                <Label color={p.muted}>Reset (△)</Label>
              </Button>
            ) : null}
            <Button p={p} focusKey="playtime-cancel" onPress={onClose}>
              <Label color={p.muted}>Cancel (○)</Label>
            </Button>
          </Box>
        </Box>
      </FocusScope>
    </Box>
  );
}
