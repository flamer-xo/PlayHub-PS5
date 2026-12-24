export interface DiagnosticEvent {
  at: string; code: string; operation: string; details: Record<string, string | number | boolean>;
}
const preference = "trofy-web-diagnostics";
const defaults = import.meta.env?.TROFY_WEB_DIAGNOSTICS_DEFAULT === true || import.meta.env?.TROFY_WEB_DIAGNOSTICS_DEFAULT === "true";
function initial() { try { const value = localStorage.getItem(preference); return value === null ? defaults : value === "on"; } catch { return defaults; } }
let snapshot = { enabled: initial(), events: [] as readonly DiagnosticEvent[] };
const listeners = new Set<() => void>();
export function sanitizeDiagnostic(value: string): string {
  return value.replace(/https?:\/\/[^\s"'<>]+/gi, "[url]")
    .replace(/\b(?:\d{1,3}\.){3}\d{1,3}\b/g, "[address]")
    .replace(/\[[a-f0-9]*:[a-f0-9:.%_-]+\]/gi, "[address]")
    .replace(/[A-Za-z]:[\\/][^\n"'<>]*/g, "[path]")
    .replace(/\/(?:data|user|mnt|home)\/[^\s"'<>]*/g, "[path]")
    .replace(/(?:pin|ticket|cookie|authorization)\s*[:=]\s*[^\s,;]+/gi, "[redacted]")
    .replace(/\b[a-f0-9]{32,}\b/gi, "[redacted]").replace(/\b\d{6}\b/g, "[redacted]").slice(0, 300);
}
function publish() { for (const listener of listeners) listener(); }
export const diagnosticSnapshot = () => snapshot;
export const subscribeDiagnostics = (listener: () => void) => { listeners.add(listener); return () => { listeners.delete(listener); }; };
export function setDiagnostics(enabled: boolean) {
  snapshot = { enabled, events: [] }; try { localStorage.setItem(preference, enabled ? "on" : "off"); } catch {}
  publish();
}
export function clearDiagnostics() { snapshot = { ...snapshot, events: [] }; publish(); }
export function recordDiagnostic(code: string, operation: string, data: Record<string, unknown> = {}) {
  if (!snapshot.enabled) return;
  const details: DiagnosticEvent["details"] = {};
  const allowed = new Set(["status", "elapsedMs", "name", "message", "readyState", "networkState", "mediaCode", "currentTime", "duration", "buffered", "online", "visibility", "attempt", "bytes"]);
  for (const [key, value] of Object.entries(data)) {
    if (!allowed.has(key)) continue;
    if (typeof value === "number" && Number.isFinite(value) || typeof value === "boolean") details[key] = value as number | boolean;
    else if (typeof value === "string") details[key] = sanitizeDiagnostic(value);
  }
  const last = snapshot.events.at(-1);
  if (last?.code === code && last.operation === operation && JSON.stringify(last.details) === JSON.stringify(details)) return;
  snapshot = { ...snapshot, events: [...snapshot.events.slice(-199), {at: new Date().toISOString(), code: sanitizeDiagnostic(code), operation: sanitizeDiagnostic(operation), details}] };
  publish();
}
export function diagnosticsText() { return JSON.stringify({ app: "Play Hub Web", events: snapshot.events }, null, 2); }
export async function observedFetch(url: string, init: RequestInit = {}, operation = "request") {
  const start = performance.now();
  try {
    const response = await fetch(url, init);
    recordDiagnostic(`HTTP_${response.status}`, operation, {status: response.status, elapsedMs: Math.round(performance.now() - start)});
    return response;
  } catch (error) {
    recordDiagnostic(init.signal?.aborted ? "REQUEST_ABORTED" : "NETWORK_ERROR", operation, {
      name: error instanceof Error ? error.name : "Error", elapsedMs: Math.round(performance.now() - start), online: typeof navigator === "undefined" ? true : navigator.onLine,
    });
    throw error;
  }
}
export function installDiagnostics() {
  const error = (event: ErrorEvent) => recordDiagnostic("JS_ERROR", "interface", {message: event.message});
  const rejection = (event: PromiseRejectionEvent) => recordDiagnostic("JS_REJECTION", "interface", {name: event.reason instanceof Error ? event.reason.name : "Error", message: event.reason instanceof Error ? event.reason.message : "Unhandled rejection"});
  window.addEventListener("error", error); window.addEventListener("unhandledrejection", rejection);
  return () => { window.removeEventListener("error", error); window.removeEventListener("unhandledrejection", rejection); };
}
