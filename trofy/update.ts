import { useState } from "react";

export type UpdateInstallKind = "exfat" | "folder" | "ambiguous" | "external";
export type UpdateStateName = "idle" | "checking" | "downloading" | "ready" | "applying" | "applied" | "error";

export interface UpdateStatus {
  currentVersion: string;
  state: UpdateStateName;
  available: boolean;
  latestVersion: string;
  sha256: string;
  size: number;
  bytesLoaded: number;
  bytesTotal: number;
  stagedVersion: string;
  notes: string[];
  error: string;
  checkedAt: number;
  installKind: UpdateInstallKind;
  targetName: string;
  targetCount: number;
  writable: boolean;
  freeBytes: number;
}

export interface NativeUpdaterBridge {
  status(): { busy: boolean; statusRaw: string; statusSeq?: number; actionRaw: string; actionSeq: number };
  refresh(): boolean;
  check(): boolean;
  download(): boolean;
  cancel(): boolean;
  apply(): boolean;
}

declare global {
  var __trofyUpdate: NativeUpdaterBridge | undefined;
}

export function formatMegabytes(bytes: number): string {
  if (!bytes || bytes <= 0) return "—";
  return `${(bytes / (1024 * 1024)).toFixed(1)} MB`;
}

export function emptyUpdateStatus(currentVersion = "0.0.0"): UpdateStatus {
  return {
    currentVersion,
    state: "idle",
    available: false,
    latestVersion: "",
    sha256: "",
    size: 0,
    bytesLoaded: 0,
    bytesTotal: 0,
    stagedVersion: "",
    notes: [],
    error: "",
    checkedAt: 0,
    installKind: "external",
    targetName: "",
    targetCount: 0,
    writable: false,
    freeBytes: 0,
  };
}

function normalizeStateName(value: unknown): UpdateStateName {
  if (
    value === "checking" ||
    value === "downloading" ||
    value === "ready" ||
    value === "applying" ||
    value === "applied" ||
    value === "error"
  ) {
    return value;
  }
  return "idle";
}

function normalizeInstallKind(value: unknown): UpdateInstallKind {
  if (value === "exfat" || value === "folder" || value === "ambiguous") return value;
  return "external";
}

export function normalizeUpdateStatus(raw: unknown, previous?: UpdateStatus): UpdateStatus {
  const base = previous ?? emptyUpdateStatus();
  if (!raw || typeof raw !== "object") return base;
  const data = raw as Record<string, unknown>;
  const notes = Array.isArray(data.notes)
    ? data.notes.filter((item): item is string => typeof item === "string" && item.length > 0).slice(0, 4)
    : base.notes;
  return {
    currentVersion: typeof data.currentVersion === "string" && data.currentVersion ? data.currentVersion : base.currentVersion,
    state: data.state !== undefined ? normalizeStateName(data.state) : base.state,
    available: typeof data.available === "boolean" ? data.available : base.available,
    latestVersion: typeof data.latestVersion === "string" ? data.latestVersion : base.latestVersion,
    sha256: typeof data.sha256 === "string" ? data.sha256 : base.sha256,
    size: typeof data.size === "number" && Number.isFinite(data.size) ? data.size : base.size,
    bytesLoaded: typeof data.bytesLoaded === "number" && Number.isFinite(data.bytesLoaded) ? data.bytesLoaded : base.bytesLoaded,
    bytesTotal: typeof data.bytesTotal === "number" && Number.isFinite(data.bytesTotal) ? data.bytesTotal : base.bytesTotal,
    stagedVersion: typeof data.stagedVersion === "string" ? data.stagedVersion : base.stagedVersion,
    notes,
    error: typeof data.error === "string" ? data.error : base.error,
    checkedAt: typeof data.checkedAt === "number" && Number.isFinite(data.checkedAt) ? data.checkedAt : base.checkedAt,
    installKind: data.installKind !== undefined ? normalizeInstallKind(data.installKind) : base.installKind,
    targetName: typeof data.targetName === "string" ? data.targetName : base.targetName,
    targetCount: typeof data.targetCount === "number" && Number.isFinite(data.targetCount) ? data.targetCount : base.targetCount,
    writable: typeof data.writable === "boolean" ? data.writable : base.writable,
    freeBytes: typeof data.freeBytes === "number" && Number.isFinite(data.freeBytes) ? data.freeBytes : base.freeBytes,
  };
}

export function updateErrorMessageKey(code: string): string {
  if (!code) return "";
  if (code === "UPDATE:CANCELED") return "Download cancelado.";
  if (code === "UPDATE:DISK_FULL") return "Espaço insuficiente em /data/homebrew.";
  if (code === "UPDATE:UNSUPPORTED_INSTALL") {
    return "Instalação automática disponível apenas para .exfat em /data/homebrew.";
  }
  if (code === "UPDATE:INTERRUPTED") return "O download anterior foi interrompido.";
  if (
    code === "UPDATE:SHA256_MISMATCH" ||
    code === "UPDATE:SIZE_MISMATCH" ||
    code === "UPDATE:INVALID_EXFAT" ||
    code === "UPDATE:STAGE_VERIFY_FAILED"
  ) {
    return "O arquivo baixado falhou na verificação de integridade.";
  }
  if (code.startsWith("UPDATE:MANIFEST_")) {
    return "Não foi possível ler as informações da versão.";
  }
  if (code.startsWith("NET:") || code.startsWith("UPDATER:")) {
    return "Não foi possível conectar ao GitHub.";
  }
  return "Não foi possível concluir a atualização.";
}

export interface AppUpdateController {
  supported: boolean;
  busy: boolean;
  status: UpdateStatus;
  checkNow(): void;
  startDownload(): void;
  cancelDownload(): void;
  applyUpdate(): void;
}

export function useAppUpdate(options: {
  currentVersion?: string;
  autoCheck: boolean;
  startupReady: boolean;
  inUpdateSettings: boolean;
  onApplying: () => void;
}): AppUpdateController {
  const { currentVersion = "0.0.0" } = options;
  const [status] = useState<UpdateStatus>(() => emptyUpdateStatus(currentVersion));
  return {
    supported: false,
    busy: false,
    status,
    checkNow() {},
    startDownload() {},
    cancelDownload() {},
    applyUpdate() {},
  };
}
