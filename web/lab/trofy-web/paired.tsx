import {installDiagnostics, observedFetch} from "./diagnostics";
import { keepWebLanguageHint, useWebLanguage } from "./web-language";
import { useEffect, useRef, useState, type FormEvent } from "react";
import { createRoot } from "react-dom/client";
import { LocalizedApp, type WebCatalog } from "./App";
import { PairingScreen } from "./PairingScreen";
import { redesign } from "./preview-design";

function preloadFirstImages(catalog: WebCatalog) {
  if (document.hidden) return Promise.resolve();
  const featured = catalog.games.filter(game => /^\d{4}-\d{2}-\d{2}/.test(game.lastPlayed ?? ""))
    .sort((a, b) => (b.lastPlayed ?? "").localeCompare(a.lastPlayed ?? ""))[0] ?? catalog.games[0];
  const sources = [featured?.art, ...catalog.captures.slice(0, 2).map(capture => capture.preview)];
  const images = [...new Set(sources.filter((src): src is string => !!src))].map(src => {
    const image = new Image();
    image.src = src;
    return image;
  });
  return new Promise<void>(resolve => {
    const deadline = window.setTimeout(resolve, 1800);
    void Promise.allSettled(images.map(image => image.decode())).then(() => {
      window.clearTimeout(deadline);
      resolve();
    });
  });
}

const SESSION_CATALOG_KEY = "trofy-web-catalog";

function loadSessionCatalog(): WebCatalog | null {
  try {
    const raw = sessionStorage.getItem(SESSION_CATALOG_KEY);
    if (!raw) return null;
    const data: WebCatalog = JSON.parse(raw);
    if (!Array.isArray(data?.games) || !Array.isArray(data?.captures)) return null;
    return data;
  } catch {
    return null;
  }
}

function saveSessionCatalog(data: WebCatalog | null) {
  try {
    if (data) sessionStorage.setItem(SESSION_CATALOG_KEY, JSON.stringify(data));
    else sessionStorage.removeItem(SESSION_CATALOG_KEY);
  } catch {}
}

function PairedApp() {
  const locale = useWebLanguage();
  const [ticket] = useState(() => {
    const value = /^#pair=([0-9a-f]{32})(?:&lang=[a-zA-Z-]{2,12})?$/.exec(location.hash)?.[1];
    if(value){keepWebLanguageHint();history.replaceState(null,"",location.pathname+location.search);}
    return value;
  });
  const [catalog, setCatalog] = useState<WebCatalog | null>(() => ticket ? null : loadSessionCatalog());
  const lastCatalogJson = useRef<string | null>(ticket ? null : (() => { try { return sessionStorage.getItem(SESSION_CATALOG_KEY); } catch { return null; } })());
  const [checking, setChecking] = useState(() => !catalog);
  const [error,setError] = useState("");
  const [busy,setBusy] = useState(false), [unavailable,setUnavailable] = useState(false);
  const [attempt,setAttempt] = useState(0);
  const triedTicket=useRef(false);
  useEffect(installDiagnostics,[]);
  async function readCatalog(response: Response, signal: AbortSignal) {
    const data: WebCatalog = await response.json();
    if(!Array.isArray(data.games)||!Array.isArray(data.captures)||data.trophies!==undefined&&!Array.isArray(data.trophies))throw new Error("Invalid catalog");
    const serialized = JSON.stringify(data);
    if (serialized === lastCatalogJson.current) return;
    lastCatalogJson.current = serialized;
    void preloadFirstImages(data);
    saveSessionCatalog(data);
    if (!signal.aborted) setCatalog(data);
  }
  useEffect(()=>{
    let stopped=false;
    const controller=new AbortController();
    const deadline=window.setTimeout(()=>controller.abort(),10_000);
    async function check(){
      try{
        if(ticket&&!triedTicket.current){
          triedTicket.current=true;
          const response=await observedFetch("/api/pair",{method:"POST",headers:{"Content-Type":"application/json"},body:JSON.stringify({ticket}),signal:controller.signal},"pair-qr");
          if(!response.ok)setError("O QR Code expirou ou já foi usado. Reabra Acesso web no PS5 ou use o PIN.");
        }
        const response=await observedFetch("/api/catalog",{cache:"no-store",signal:controller.signal},"catalog");
        if(stopped||controller.signal.aborted)return;
        if(response.status===401){
          lastCatalogJson.current=null;
          saveSessionCatalog(null);
          setCatalog(null);
          setUnavailable(false);
        } else if(response.ok){
          await readCatalog(response,controller.signal);
          if(controller.signal.aborted)throw new Error("Catalog timed out");
          setUnavailable(false);
        } else throw new Error("Catalog unavailable");
      }catch{
        if(!stopped)setUnavailable(true);
      }finally{
        window.clearTimeout(deadline);
        if(!stopped)setChecking(false);
      }
    }
    void check();
    return ()=>{stopped=true;window.clearTimeout(deadline);controller.abort();};
  },[ticket,attempt]);
  async function pair(event:FormEvent<HTMLFormElement>){
    event.preventDefault();const pin=new FormData(event.currentTarget).get("pin");
    if (busy) return;
    const controller=new AbortController();
    const deadline=window.setTimeout(()=>controller.abort(),10_000);
    setBusy(true);setError("");
    try{
      const response=await observedFetch("/api/pair",{method:"POST",headers:{"Content-Type":"application/json"},body:JSON.stringify({pin}),signal:controller.signal},"pair-pin");
      if(response.status===429){setError("Muitas tentativas. Aguarde um minuto e tente de novo.");return;}
      if(response.status===401){setError("PIN incorreto.");return;}
      if(!response.ok)throw new Error("Pair unavailable");
      setChecking(true);
      const result=await observedFetch("/api/catalog",{cache:"no-store",signal:controller.signal},"catalog");
      if(!result.ok)throw new Error("Catalog unavailable");
      await readCatalog(result,controller.signal);
      if(controller.signal.aborted)throw new Error("Catalog timed out");
      setUnavailable(false);
    }catch{setError("Não foi possível conectar ao Play Hub Web.");}
    finally{window.clearTimeout(deadline);setChecking(false);setBusy(false);}
  }
  function renameGame(gameId: string, nextTitle: string) {
    setCatalog(prev => {
      if (!prev) return prev;
      const next: WebCatalog = {
        ...prev,
        games: prev.games.map(g => g.id === gameId ? { ...g, title: nextTitle, titleEditable: true } : g),
      };
      lastCatalogJson.current = JSON.stringify(next);
      saveSessionCatalog(next);
      return next;
    });
  }
  function refreshCatalog() {
    lastCatalogJson.current = null;
    setAttempt(value => value + 1);
  }
  if(catalog)return <LocalizedApp catalog={catalog} redesign={redesign} live locale={locale} onGameTitleChange={renameGame} onCatalogRefresh={refreshCatalog}/>;
  return <PairingScreen locale={locale} error={error} checking={checking} busy={busy} onSubmit={pair}
    retry={unavailable?()=>{setChecking(true);setAttempt(value=>value+1);}:undefined}/>;
}

function PreviewPairing() {
  const locale = useWebLanguage();
  const query = new URLSearchParams(location.search);
  return <PairingScreen locale={locale}
    action={query.get("interface") === "nova" ? "/unlock?interface=nova" : "/unlock"}
    error={query.get("erro") === "1" ? "PIN incorreto." : undefined} />;
}

createRoot(document.getElementById("root")!).render(
  import.meta.env.VITE_TROFY_LAN === "1" ? <PreviewPairing /> : <PairedApp />,
);
