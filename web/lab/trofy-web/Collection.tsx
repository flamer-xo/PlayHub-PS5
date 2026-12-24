import { useLayoutEffect, useRef, useState } from "react";
import { Icon, type WebCatalog } from "./App";
import type { Capture, Game, WebTrophy } from "./catalog";
import "./collection.css";

const sections = [
  ["inicio", "Diário", "clock"], ["biblioteca", "Jogos", "library"],
  ["trofeus", "Troféus", "trophy"], ["galeria", "Galeria", "gallery"],
] as const;
const tiers = { platinum: "Platina", gold: "Ouro", silver: "Prata", bronze: "Bronze" };
const number = new Intl.NumberFormat("pt-BR", { maximumFractionDigits: 1 });
const date = new Intl.DateTimeFormat("pt-BR", { dateStyle: "medium", timeZone: "UTC" });
const dateLabel = (value?: string) => value && /^\d{4}-\d{2}-\d{2}/.test(value)
  && Number.isFinite(Date.parse(value)) ? date.format(Date.parse(value)) : value;
const hours = (value: number) => `${number.format(value)} h`;
const earned = (trophy: WebTrophy) => trophy.stateKnown !== false && trophy.earned;
const status = (trophy: WebTrophy) => trophy.stateKnown === false ? "unknown" : trophy.earned ? "earned" : "pending";
const statusLabel = { earned: "Conquistado", pending: "Pendente", unknown: "Estado indisponível" };
const gameLink = (id: string, tab = "") => `#jogo?id=${encodeURIComponent(id)}${tab ? `&aba=${tab}` : ""}`;
const mediaLink = (id: string) => `#midia?id=${encodeURIComponent(id)}`;

function Art({ src, icon, eager = false, alt = "" }: {
  src?: string; icon: "library" | "gallery" | "trophy"; eager?: boolean; alt?: string;
}) {
  return <span className="shelf-art">
    <Icon name={icon} />
    {src && <img src={src} alt={alt} loading={eager ? "eager" : "lazy"} decoding="async"
      onError={event => { event.currentTarget.hidden = true; }} />}
  </span>;
}

function GameGrid({ games }: { games: readonly Game[] }) {
  if (!games.length) return <p className="shelf-empty">Nenhum jogo encontrado.</p>;
  return <div className="shelf-game-grid">{games.map(game => <a key={game.id} href={gameLink(game.id)} className="shelf-game">
    <Art src={game.art} icon="library" />
    <span className="shelf-game-info"><strong>{game.title}</strong>
      <small>{game.timeKnown === false ? "Tempo indisponível" : hours(game.hours)}{game.platform && ` · ${game.platform}`}</small>
      {game.total > 0 && <small>{game.earned}/{game.total} troféus{game.trophiesKnown === false && " · Parcial"}</small>}
    </span>
    {game.platinum && <span className="shelf-platinum" title="Platina"><Icon name="trophy" /><span className="shelf-sr">Platina</span></span>}
  </a>)}</div>;
}

function MediaGrid({ captures }: { captures: readonly Capture[] }) {
  if (!captures.length) return <p className="shelf-empty">Nenhuma mídia nesta amostra.</p>;
  return <div className="shelf-media-grid">{captures.map(capture => <a key={capture.id}
    href={mediaLink(capture.id)} className="shelf-media">
    <Art src={capture.preview} icon="gallery" />
    {capture.kind === "video" && <span className="shelf-clip"><Icon name="play" />{capture.duration ?? "Clipe"}</span>}
    <span className="shelf-media-info"><strong>{capture.title}</strong><small>{dateLabel(capture.date)}</small></span>
  </a>)}</div>;
}

function TrophyRows({ rows, games }: { rows: readonly WebTrophy[]; games?: Map<string, Game> }) {
  if (!rows.length) return <p className="shelf-empty">Nenhum troféu disponível para esta seleção.</p>;
  return <ul className="shelf-trophy-list">{rows.map(trophy => <li key={trophy.id}>
    <span className="shelf-tier" data-tier={trophy.tier}><Art src={trophy.icon} icon="trophy" /></span>
    <div><strong>{trophy.title}</strong>
      <small>{tiers[trophy.tier]}{games?.get(trophy.gameId) && <> · <a href={gameLink(trophy.gameId, "trofeus")}>{games.get(trophy.gameId)?.title}</a></>}</small>
      {trophy.description && <p>{trophy.description}</p>}
    </div>
    <small className="shelf-trophy-state" data-state={status(trophy)}>
      {statusLabel[status(trophy)]}
      {earned(trophy) && trophy.earnedAt && <span>{dateLabel(trophy.earnedAt)}</span>}
    </small>
  </li>)}</ul>;
}

function gameOptions(games: readonly Game[]) {
  return <><option value="">Todos os jogos</option>{games.map(game => <option key={game.id} value={game.id}>{game.title}</option>)}</>;
}

function Journal({ games, captures }: { games: readonly Game[]; captures: readonly Capture[] }) {
  const titles = new Map(games.map(game => [game.id, game.title]));
  const entries = [
    ...games.flatMap(game => game.lastPlayed && /^\d{4}-\d{2}-\d{2}/.test(game.lastPlayed)
      ? [{ key: game.id, date: game.lastPlayed, href: gameLink(game.id), title: game.title,
          kind: "Última sessão registrada", image: game.art, icon: "library" as const }] : []),
    ...captures.map(capture => ({
      key: capture.id, date: capture.date, href: mediaLink(capture.id),
      title: titles.get(capture.gameId) ?? capture.title,
      kind: capture.kind === "video" ? "Clipe" : "Foto", image: capture.preview, icon: "gallery" as const,
    })),
  ].sort((a, b) => b.date.localeCompare(a.date)).slice(0, 9);
  const days = new Map<string, typeof entries>();
  for (const entry of entries) {
    const day = /^\d{4}-\d{2}-\d{2}/.test(entry.date) ? entry.date.slice(0, 10) : entry.date;
    const group = days.get(day) ?? [];
    group.push(entry);
    days.set(day, group);
  }
  if (!days.size) return <p className="shelf-empty">Nenhuma atividade disponível nesta amostra.</p>;
  return [...days].map(([day, rows]) => <section className="shelf-day" key={day}>
    <h3>{dateLabel(day) || "Data indisponível"}</h3>
    <ul>{rows.map(row => <li key={row.key}>
      <a href={row.href}><Art src={row.image} icon={row.icon} />
        <span><small>{row.kind}</small><strong>{row.title}</strong></span><Icon name="arrow" /></a>
    </li>)}</ul>
  </section>);
}

export function Collection({ catalog }: { catalog: WebCatalog }) {
  const { games, captures, trophies = [], demo } = catalog;
  const gameById = new Map(games.map(game => [game.id, game]));
  const [route, setRoute] = useState(() => location.hash || "#inicio");
  const [theme, setTheme] = useState(() => localStorage.getItem("trofy-collection-theme") === "dark" ? "dark" : "light");
  const [search, setSearch] = useState("");
  const [order, setOrder] = useState("recent");
  const [medium, setMedium] = useState("all");
  const [trophyGame, setTrophyGame] = useState("");
  const [tier, setTier] = useState("");
  const [trophyState, setTrophyState] = useState("");
  const [limit, setLimit] = useState(60);
  const positions = useRef(new Map<string, number>());
  const main = useRef<HTMLElement>(null);
  const [page, query] = route.slice(1).split("?", 2);
  const params = new URLSearchParams(query);
  const id = params.get("id") ?? "";
  const tab = params.get("aba") ?? "resumo";
  const galleryGame = params.get("jogo") ?? "";
  const game = gameById.get(id);
  const capture = captures.find(item => item.id === id);
  const navPage = page === "jogo" ? "biblioteca" : page === "midia" ? "galeria" : page;
  const trackBack = useRef(new Set<string>());
  const isDetail = page === "jogo" || page === "midia";

  useLayoutEffect(() => {
    function update() {
      const hash = location.hash || "#inicio";
      if (hash !== route) setRoute(hash);
    }
    const scroller = main.current;
    if (!scroller) return;
    scroller.scrollTop = positions.current.get(route) ?? 0;
    function save() { positions.current.set(route, scroller!.scrollTop); }
    scroller.addEventListener("scroll", save);
    window.addEventListener("hashchange", update);
    return () => {
      scroller.removeEventListener("scroll", save);
      window.removeEventListener("hashchange", update);
    };
  }, [route]);
  useLayoutEffect(() => {
    document.documentElement.dataset.theme = theme;
    document.querySelector('meta[name="theme-color"]')?.setAttribute("content", theme === "light" ? "#F4F6F8" : "#0b1019");
    try { localStorage.setItem("trofy-collection-theme", theme); } catch {}
  }, [theme]);

  function back() {
    if (trackBack.current.has(route)) history.back();
    else location.hash = page === "midia" ? "galeria" : "biblioteca";
  }

  const displayedGames = games.filter(item => item.title.toLocaleLowerCase("pt-BR").includes(search.trim().toLocaleLowerCase("pt-BR")));
  if (order === "title") displayedGames.sort((a, b) => a.title.localeCompare(b.title, "pt-BR"));
  if (order === "hours") displayedGames.sort((a, b) => (b.timeKnown === false ? -1 : b.hours) - (a.timeKnown === false ? -1 : a.hours));
  if (order === "trophies") displayedGames.sort((a, b) => b.earned - a.earned);
  const knownTime = games.filter(item => item.timeKnown !== false);
  const category = params.get("categoria") ?? tier;
  const filteredTrophies = trophies.filter(item => (!trophyGame || item.gameId === trophyGame)
    && (!category || item.tier === category) && (!trophyState || status(item) === trophyState));
  const gameTrophies = trophies.filter(item => item.gameId === id);
  const gameCaptures = captures.filter(item => item.gameId === id);

  return <div className="shelf-shell">
    <header className="shelf-header"><div className="shelf-header-inner">
      <a href="#inicio" className="shelf-brand" aria-label="Play Hub Web · Diário">play hub<span>.</span></a>
      <div className="shelf-tools">
        <button className="shelf-icon-button" aria-label={theme === "dark" ? "Ativar tema claro" : "Ativar tema escuro"}
          onClick={() => setTheme(theme === "dark" ? "light" : "dark")}><Icon name={theme === "dark" ? "sun" : "moon"} /></button>
      </div>
    </div></header>
    <nav className="shelf-nav" aria-label="Navegação principal">{sections.map(([key, label, icon]) =>
      <a key={key} href={`#${key}`} aria-current={navPage === key ? "page" : undefined}><Icon name={icon} />{label}</a>)}</nav>
    <main ref={main} className="shelf-scroll" onClick={event => {
      if (event.button || event.metaKey || event.ctrlKey || event.shiftKey || event.altKey) return;
      const link = (event.target as Element).closest<HTMLAnchorElement>("a[href^='#']");
      if (link && /^#(?:jogo|midia)\?/.test(link.hash) && route !== link.hash) {
        positions.current.set(route, main.current?.scrollTop ?? 0);
        trackBack.current.add(link.hash);
      }
    }}><div className="shelf-content">
      {isDetail && <button className="shelf-back" onClick={back}><Icon name="back" /> Voltar</button>}
      {page === "inicio" && <>
        <div className="shelf-heading"><h1>Diário de jogo</h1>{demo && <small>Demonstração</small>}</div>
        <div className="shelf-journal-layout">
          <section className="shelf-ledger" aria-labelledby="collection-totals">
            <h2 id="collection-totals">Em números</h2>
            <dl>
              <div><dt>Jogos</dt><dd>{games.length}</dd></div>
              <div><dt>{knownTime.length < games.length ? "Tempo registrado" : "Tempo jogado"}</dt><dd>{knownTime.length ? hours(knownTime.reduce((sum, item) => sum + item.hours, 0)) : "—"}</dd></div>
              <div><dt>Troféus ganhos</dt><dd>{games.reduce((sum, item) => sum + item.earned, 0)}</dd></div>
              <div><dt>Platinas confirmadas</dt><dd>{games.filter(item => item.platinum).length}</dd></div>
            </dl>
          </section>
          <section className="shelf-feed" aria-labelledby="collection-activity">
            <h2 id="collection-activity">Atividade recente</h2>
            <Journal games={games} captures={captures} />
          </section>
        </div>
      </>}
      {page === "biblioteca" && <>
        <div className="shelf-heading"><h1>Jogos</h1><small>{games.length} na coleção</small></div>
        <div className="shelf-filters"><label><span>Buscar</span><input type="search" value={search} placeholder="Nome do jogo" onChange={event => setSearch(event.target.value)} /></label>
          <label><span>Ordenar por</span><select value={order} onChange={event => setOrder(event.target.value)}>
            <option value="recent">Mais recentes</option><option value="hours">Tempo jogado</option><option value="title">Nome A–Z</option><option value="trophies">Troféus ganhos</option>
          </select></label></div>
        <GameGrid games={displayedGames} />
      </>}
      {page === "trofeus" && <>
        <div className="shelf-heading"><h1>Troféus</h1></div>
        <div className="shelf-filters">
          <label><span>Jogo</span><select value={trophyGame} onChange={event => { setTrophyGame(event.target.value); setLimit(60); }}>{gameOptions(games)}</select></label>
          <label><span>Categoria</span><select value={params.get("categoria") ?? tier} onChange={event => {
            if (params.has("categoria")) { history.replaceState(history.state, "", "#trofeus"); setRoute("#trofeus"); }
            setTier(event.target.value); setLimit(60);
          }}><option value="">Todas</option>{Object.entries(tiers).map(([value, label]) => <option key={value} value={value}>{label}</option>)}</select></label>
          <label><span>Estado</span><select value={trophyState} onChange={event => { setTrophyState(event.target.value); setLimit(60); }}><option value="">Todos</option>
            {Object.entries(statusLabel).map(([value, label]) => <option key={value} value={value}>{label}</option>)}</select></label>
        </div>
        <TrophyRows rows={filteredTrophies.slice(0, limit)} games={gameById} />
        {filteredTrophies.length > limit && <button className="shelf-back" onClick={() => setLimit(limit + 60)}>Mostrar mais troféus</button>}
      </>}
      {page === "galeria" && <>
        <div className="shelf-heading"><h1>Galeria</h1></div>
        <div className="shelf-filters">
          <label><span>Jogo</span><select value={galleryGame} onChange={event => {
            location.hash = event.target.value ? `galeria?jogo=${encodeURIComponent(event.target.value)}` : "galeria";
          }}>{gameOptions(games)}</select></label>
          <label><span>Tipo</span><select value={medium} onChange={event => setMedium(event.target.value)}>
            <option value="all">Todas as mídias</option><option value="photo">Fotos</option><option value="video">Clipes</option>
          </select></label>
        </div>
        <MediaGrid captures={captures.filter(item => (!galleryGame || item.gameId === galleryGame) && (medium === "all" || item.kind === medium))} />
      </>}
      {page === "jogo" && (game ? <>
        <div className="shelf-game-head"><Art src={game.art} icon="library" eager /><div>
          {(game.platform || game.genre) && <small>{[game.platform, game.genre].filter(Boolean).join(" · ")}</small>}
          <h1>{game.title}</h1>{game.platinum && <span><Icon name="trophy" /> Platina confirmada</span>}
        </div></div>
        <nav className="shelf-tabs" aria-label="Detalhes do jogo">
          {[["resumo", "Resumo"], ["trofeus", "Troféus"], ["midias", "Mídias"]].map(([key, label]) =>
            <a key={key} href={gameLink(game.id, key === "resumo" ? "" : key)} aria-current={tab === key ? "page" : undefined}
              onClick={event => {
                if (event.metaKey || event.ctrlKey || event.shiftKey || event.altKey) return;
                event.preventDefault();
                const next = event.currentTarget.hash;
                if (trackBack.current.has(route)) trackBack.current.add(next);
                history.replaceState(history.state, "", next);
                setRoute(next);
              }}>{label}</a>)}
        </nav>
        {tab === "trofeus" ? <TrophyRows rows={gameTrophies} /> : tab === "midias" ? <MediaGrid captures={gameCaptures} /> :
          <div className="shelf-game-summary">
            {game.description && <p>{game.description}</p>}
            <dl>
              <div><dt>Tempo jogado</dt><dd>{game.timeKnown === false ? "Indisponível" : hours(game.hours)}</dd></div>
              <div><dt>Troféus ganhos</dt><dd>{game.total > 0 ? `${game.earned} de ${game.total}` : "Indisponível"}{game.total > 0 && game.trophiesKnown === false && <small>Contagem parcial</small>}</dd></div>
              {game.lastPlayed && <div><dt>Última sessão</dt><dd>{dateLabel(game.lastPlayed)}</dd></div>}
            </dl>
          </div>}
      </> : <p className="shelf-empty">Jogo indisponível.</p>)}
      {page === "midia" && (capture ? <>
        <div className="shelf-heading"><h1>{capture.title}</h1></div>
        <div className="shelf-viewer">
          {capture.kind === "video" ? <video key={capture.id} controls playsInline preload="none" poster={capture.preview} src={capture.source} />
            : <Art src={capture.preview} alt={capture.title} icon="gallery" eager />}
        </div>
        <div className="shelf-viewer-info">
          <div>{gameById.has(capture.gameId) && <a href={gameLink(capture.gameId, "midias")}>{gameById.get(capture.gameId)?.title}</a>}
            <p>{[dateLabel(capture.date), capture.duration].filter(Boolean).join(" · ")}</p></div>
          <a className="shelf-download" href={capture.downloadSource ?? capture.source} download={capture.fileName}>
            <Icon name="download" /> {capture.kind === "photo" ? "Baixar foto" : "Baixar clipe"}
          </a>
        </div>
        {!!capture.trophyIds?.length && <TrophyRows rows={trophies.filter(item => item.gameId === capture.gameId && capture.trophyIds?.includes(item.id))} />}
      </> : <p className="shelf-empty">Mídia indisponível.</p>)}
    </div></main>
  </div>;
}
