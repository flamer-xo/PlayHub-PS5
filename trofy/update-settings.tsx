import { View, useFocus } from "@ps5-react/core";
import { cue, playTone } from "./experience";
import { Box, Button, Icon, Label, Panel, type Colors } from "./ui";
import { formatMegabytes, updateErrorMessageKey, type AppUpdateController } from "./update";

export function UpdateSettings({ p, appUpdate, onRequestApply }: { p: Colors; appUpdate: AppUpdateController; onRequestApply?: () => void }) {
  const { focusedKey } = useFocus();
  const { status, supported } = appUpdate;
  const st = status.state;
  const checking = st === "checking";
  const downloading = st === "downloading";
  const ready = st === "ready";
  const applying = st === "applying";
  const applied = st === "applied";

  const canDownload = supported && status.available && !downloading && !ready && !applying;
  const showAction = downloading || ready || canDownload;

  const pct = status.bytesTotal > 0 ? Math.min(100, Math.round((status.bytesLoaded * 100) / status.bytesTotal)) : 0;
  const checkFocused = focusedKey === "settings-update-check";
  const actionFocused = focusedKey === "settings-update-action";

  const totalBytes = status.bytesTotal || status.size;
  const sizeDisplay = formatMegabytes(totalBytes);
  const formatDisplayVersion = (v: string) => v.replace(/^v/i, "").replace(/^(\d+\.\d+)\.0$/, "$1");
  const currentDisplay = `v${formatDisplayVersion(status.currentVersion)}`;
  const latestDisplay = status.latestVersion ? `v${formatDisplayVersion(status.latestVersion)}` : "—";

  let statusIcon = "download";
  let statusIconColor = p.accent;
  let statusIconBg = p.soft;
  let titleText = "Atualização";

  if (!supported) {
    statusIcon = "close";
    statusIconColor = p.muted;
    titleText = "Atualização indisponível nesta sessão.";
  } else if (applying) {
    statusIcon = "clock";
    titleText = "Aplicando atualização e fechando o Play Hub…";
  } else if (applied) {
    statusIcon = "check";
    titleText = "Atualização aplicada. Reabra o Play Hub pelo menu do console.";
  } else if (downloading) {
    statusIcon = "download";
    titleText = `Baixando atualização… ${pct}%`;
  } else if (checking) {
    statusIcon = "clock";
    titleText = "Verificando atualizações…";
  } else if (st === "error" && status.error) {
    statusIcon = "close";
    statusIconColor = "#C83E3B";
    statusIconBg = "#FEE4E2";
    titleText = updateErrorMessageKey(status.error);
  } else if (ready || status.available) {
    statusIcon = ready ? "check" : "download";
    titleText = status.latestVersion ? `Nova versão v${status.latestVersion}` : "Atualização disponível";
  } else if (status.checkedAt > 0) {
    statusIcon = "check";
    titleText = "Você já está na versão mais recente.";
  } else {
    titleText = "Verificar agora";
  }

  const checkLabel = checking ? "Verificando…" : "Verificar agora";
  const actionLabel = downloading
    ? "Cancelar download"
    : ready
      ? "Aplicar e fechar Play Hub"
      : "Baixar atualização";

  const onAction = () => {
    playTone(cue.key);
    if (downloading) appUpdate.cancelDownload();
    else if (ready) {
      if (onRequestApply) onRequestApply();
      else appUpdate.applyUpdate();
    }
    else if (canDownload) appUpdate.startDownload();
  };

  const renderAction = (
    focusKey: string,
    label: string,
    icon: string,
    onPress: () => void,
    focused: boolean,
    nav: { up: string; down: string },
  ) => (
    <View style={{ borderRadius: 12, borderWidth: 2, borderColor: focused ? "#082F6D" : "transparent" }}>
      <Button
        p={p}
        focusKey={focusKey}
        label={label}
        pressScale={0.97}
        onPress={onPress}
        nextFocusLeft="settings-update"
        nextFocusRight={focusKey}
        nextFocusUp={nav.up}
        nextFocusDown={nav.down}
        style={{
          width: 384,
          height: 50,
          justifyContent: "center",
          borderRadius: 10,
          borderWidth: 1,
          backgroundColor: focused ? p.accent : p.soft,
          borderColor: focused ? p.accent : p.line,
          gap: 10,
        }}
      >
        <Icon name={icon} size={18} color={focused ? "#FFFFFF" : p.ink} />
        <Label size={16} bold color={focused ? "#FFFFFF" : p.ink}>{label}</Label>
      </Button>
    </View>
  );

  return (
    <>
      <Label size={27} bold color={p.ink}>Atualização</Label>
      <Label size={15} color={p.muted} style={{ marginTop: 4 }}>
        Verifique e baixe novas versões do Play Hub.
      </Label>

      <Panel x={0} y={72} w={444} h={500} p={p}>
        <Box x={28} y={28} w={388} h={444} style={{ justifyContent: "space-between" }}>
          <View>
            <View
              style={{
                width: 54,
                height: 54,
                borderRadius: 12,
                backgroundColor: statusIconBg,
                alignItems: "center",
                justifyContent: "center",
              }}
            >
              <Icon name={statusIcon} size={24} color={statusIconColor} />
            </View>

            <Label size={22} bold color={st === "error" ? "#C83E3B" : p.ink} lines={2} style={{ marginTop: 18 }}>
              {titleText}
            </Label>

            {ready ? (
              <View style={{ marginTop: 8, gap: 6 }}>
                <Label size={14} color={p.accent} lines={3}>
                  Atualização verificada e pronta para aplicar.
                </Label>
                <Label size={13} color={p.muted} lines={3}>
                  Se abrir a versão anterior, abra outro app ou reinicie o console.
                </Label>
              </View>
            ) : downloading ? (
              <View style={{ marginTop: 14, gap: 8 }}>
                <View style={{ width: 388, height: 10, borderRadius: 5, backgroundColor: p.line, overflow: "hidden" }}>
                  <View style={{ width: Math.max(12, Math.round((388 * pct) / 100)), height: 10, borderRadius: 5, backgroundColor: p.accent }} />
                </View>
                <Label translate={false} size={14} color={p.muted}>
                  {`${formatMegabytes(status.bytesLoaded)} / ${sizeDisplay}`}
                </Label>
              </View>
            ) : status.available && supported ? (
              <View style={{ flexDirection: "row", alignItems: "center", gap: 6, marginTop: 6 }}>
                <Label size={14} color={p.muted}>Pronta para baixar</Label>
                {totalBytes > 0 ? (
                  <Label translate={false} size={14} color={p.muted}>{`· ${sizeDisplay}`}</Label>
                ) : null}
              </View>
            ) : st === "error" && status.error ? (
              <Label translate={false} size={13} color={p.muted} style={{ marginTop: 8 }}>
                {status.error}
              </Label>
            ) : !supported ? (
              <Label size={14} color={p.muted} lines={3} style={{ marginTop: 8 }}>
                Instalação automática disponível apenas para .exfat em /data/homebrew.
              </Label>
            ) : (
              <Label size={14} color={p.muted} lines={3} style={{ marginTop: 8 }}>
                Clique em Verificar agora para buscar novas versões.
              </Label>
            )}
          </View>

          <View style={{ gap: 10 }}>
            {showAction
              ? renderAction(
                  "settings-update-action",
                  actionLabel,
                  downloading ? "close" : ready ? "check" : "download",
                  onAction,
                  actionFocused,
                  { up: "settings-update-action", down: "settings-update-check" },
                )
              : null}
            {renderAction(
              "settings-update-check",
              checkLabel,
              "search",
              () => {
                playTone(cue.key);
                if (supported && !checking && !downloading && !applying) appUpdate.checkNow();
              },
              checkFocused,
              { up: showAction ? "settings-update-action" : "settings-update-check", down: "settings-update-check" },
            )}
          </View>
        </Box>
      </Panel>

      <Panel x={460} y={72} w={538} h={500} p={p}>
        <Box x={26} y={24} w={486} h={452} style={{ justifyContent: "space-between" }}>
          <View>
            <Label size={20} bold color={p.ink}>Informações</Label>

            <View
              style={{
                marginTop: 14,
                backgroundColor: p.bg,
                borderRadius: 12,
                borderWidth: 1,
                borderColor: p.line,
              }}
            >
              <View style={{ height: 50, paddingLeft: 18, paddingRight: 18, flexDirection: "row", justifyContent: "space-between", alignItems: "center" }}>
                <Label size={14} color={p.muted}>Versão instalada</Label>
                <Label translate={false} size={14} bold color={p.ink}>{currentDisplay}</Label>
              </View>
              <View style={{ height: 1, backgroundColor: p.line }} />
              <View style={{ height: 50, paddingLeft: 18, paddingRight: 18, flexDirection: "row", justifyContent: "space-between", alignItems: "center" }}>
                <Label size={14} color={p.muted}>Nova versão</Label>
                <Label translate={false} size={14} bold color={status.available || ready || downloading ? p.accent : p.ink}>
                  {latestDisplay}
                </Label>
              </View>
              <View style={{ height: 1, backgroundColor: p.line }} />
              <View style={{ height: 50, paddingLeft: 18, paddingRight: 18, flexDirection: "row", justifyContent: "space-between", alignItems: "center" }}>
                <Label size={14} color={p.muted}>Tamanho do download</Label>
                <Label translate={false} size={14} bold color={p.ink}>{sizeDisplay}</Label>
              </View>
            </View>

            {(status.available || ready || downloading) && status.notes.length > 0 ? (
              <View style={{ marginTop: 22 }}>
                <Label size={16} bold color={p.ink}>Novidades desta versão</Label>
                <View
                  style={{
                    marginTop: 10,
                    backgroundColor: p.bg,
                    borderRadius: 12,
                    borderWidth: 1,
                    borderColor: p.line,
                    paddingTop: 12,
                    paddingBottom: 12,
                    paddingLeft: 16,
                    paddingRight: 16,
                    gap: 8,
                  }}
                >
                  {status.notes.slice(0, 4).map((note, idx) => (
                    <View key={idx} style={{ flexDirection: "row", alignItems: "flex-start", gap: 10 }}>
                      <View style={{ width: 6, height: 6, borderRadius: 3, backgroundColor: p.accent, marginTop: 7 }} />
                      <Label translate={false} size={14} color={p.ink} lines={2} style={{ flex: 1 }}>
                        {note}
                      </Label>
                    </View>
                  ))}
                </View>
              </View>
            ) : null}
          </View>
        </Box>
      </Panel>
    </>
  );
}
