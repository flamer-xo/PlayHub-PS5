import { useEffect, useLayoutEffect, useRef, useState } from "react";
import { createRoot } from "react-dom/client";
import { games, captures, type Capture, type Game, type WebTrophy } from "./catalog";
import { demoTrophies, withDemoTrophyCounts } from "./demo-trophies.mjs";
import { PlayHubMark } from "./PlayHubMark";
import "./acervo.css";

type Catalog = { games: Game[]; captures: Capture[]; trophies: WebTrophy[]; demo?: boolean };
const demo = { games: games.map(withDemoTrophyCounts), captures, trophies: demoTrophies, demo: true };
const sections = [["colecao","Coleção"],["jogos","Jogos"],["trofeus","Troféus"],["galeria","Galeria"]];
const ranks = { platinum:"Platina",gold:"Ouro",silver:"Prata",bronze:"Bronze" };
const num = new Intl.NumberFormat("pt-BR",{maximumFractionDigits:1});
const hour = (g: Game) => g.timeKnown === false ? "Tempo indisponível" : num.format(g.hours)+" h";
const state = (t: WebTrophy) => t.stateKnown === false ? "Indisponível" : t.earned ? "Conquistado" : "Pendente";
const link = (type:string,id:string) => "#"+type+"/"+encodeURIComponent(id);

function Acervo({data}:{data:Catalog}) {
  const [route,setRoute]=useState(location.hash);
  const [query,setQuery]=useState("");
  const [order,setOrder]=useState("Nome");
  const [rank,setRank]=useState("");
  const [status,setStatus]=useState("");
  const [medium,setMedium]=useState("");
  const [album,setAlbum]=useState("");
  const [trophyGame,setTrophyGame]=useState("");
  const [dark,setDark]=useState(()=>{try{return localStorage.getItem("acervo-dark")!=="0"}catch{return false}});
  const positions=useRef(new Map<string,number>());
  const [page,id]=route.slice(1).split("/");
  const active=page==="jogo"?"jogos":page==="midia"?"galeria":page||"colecao";
  const game=data.games.find(g=>g.id===decodeURIComponent(id||""));
  const media=data.captures.find(c=>c.id===decodeURIComponent(id||""));
  const name=(id:string)=>data.games.find(g=>g.id===id)?.title||"";
  useLayoutEffect(()=>{
    window.scrollTo(0,positions.current.get(route)||0);
    const save=()=>positions.current.set(route,window.scrollY);
    const update=()=>setRoute(location.hash);
    window.addEventListener("scroll",save);window.addEventListener("hashchange",update);
    return ()=>{window.removeEventListener("scroll",save);window.removeEventListener("hashchange",update)};
  },[route]);
  useEffect(()=>{document.documentElement.classList.toggle("night",dark);try{localStorage.setItem("acervo-dark",dark?"1":"0")}catch{}},[dark]);
  function photos(items:Capture[],featured=false) {
    return items.length?<div className={"prints"+(featured?" feature":"")}>{items.map(c=><a key={c.id} href={link("midia",c.id)}><figure><img src={c.preview} alt="" loading="lazy"/><figcaption><small>{c.kind==="video"?"▶ Clipe":"Fotografia"} · {c.date}</small><strong>{c.title}</strong><span>{name(c.gameId)}</span></figcaption></figure></a>)}</div>:<p>Nenhuma mídia nesta amostra.</p>
  }
  function awards(items:WebTrophy[]) {
    return items.length?<ul className="awards">{items.map(t=><li key={t.id}><span className={"medal "+t.tier} aria-hidden="true">✦</span><div><small>{ranks[t.tier]} · {state(t)}</small><h3>{t.title}</h3><p>{t.description}</p><a href={link("jogo",t.gameId)}>{name(t.gameId)}</a></div></li>)}</ul>:<p>Nenhum troféu disponível para esta seleção.</p>
  }
  const known=data.games.filter(g=>g.timeKnown!==false);
  const options=data.games.map(g=><option key={g.id} value={g.id}>{g.title}</option>);
  const recent = [...data.games].sort((a,b)=>(b.lastPlayed ?? "").localeCompare(a.lastPlayed ?? ""));
  const [picked,setPicked]=useState("");
  const featured=recent.find(g=>g.id===picked) ?? recent[0];
  const stats=[
    [data.games.length,"Jogos"], [known.length?num.format(known.reduce((n,g)=>n+g.hours,0))+" h":"—","Jogadas"],
    [data.games.reduce((n,g)=>n+g.earned,0),"Troféus"], [data.captures.length,"Mídias"]
  ];
  return <><header><a className="mark" href="#colecao"><PlayHubMark size={28} />Play Hub <span>Web</span></a>
    {data.demo&&<small>Demonstração</small>}<button aria-label="Alternar tema" onClick={()=>setDark(!dark)}>{dark?"☀":"◐"}</button></header>
    <main>{(!page||page==="colecao")&&<>
      <div className="collection-title"><h1>Minha coleção</h1><a href="#jogos">Biblioteca ↗</a></div>
      {featured ? <section className="spotlight" aria-label="Jogos da coleção">
        <div className="scene">{featured.art&&<img src={featured.art} alt="" fetchPriority="high"/>}</div>
        <div className="game-panel"><small>{featured===recent[0]&&featured.lastPlayed?"Último jogo":"Jogo em destaque"}</small>
          <h2>{featured.title}</h2><p>{hour(featured)} · {featured.total>0?featured.earned+" de "+featured.total+" troféus":"Troféus indisponíveis"}</p>
          {featured.total>0&&<progress value={featured.earned} max={featured.total} aria-label="Troféus ganhos"/>}
          <a className="open-game" href={link("jogo",featured.id)}>Ver jogo <span>→</span></a>
        </div>
        {recent.length>1&&<div className="shelf" aria-label="Selecionar jogo em destaque">{recent.slice(0,6).map(g=><button key={g.id} aria-label={g.title} aria-pressed={g===featured} onClick={()=>setPicked(g.id)}>{g.art?<img src={g.art} alt=""/>:<span>{g.title}</span>}</button>)}</div>}
      </section>:<p>Nenhum jogo disponível.</p>}
      <dl className="totals">{stats.map(([value,label])=><div key={label}><dt>{label}</dt><dd>{value}</dd></div>)}</dl>
      <div className="rule"><h2>Mídias recentes</h2><a href="#galeria">Ver galeria →</a></div>{photos(data.captures.slice(0,3))}
    </>}
    {page==="jogos"&&<><h1>Biblioteca</h1><div className="filters"><input aria-label="Buscar jogo" type="search" placeholder="Buscar jogo" value={query} onChange={e=>setQuery(e.target.value)}/><select aria-label="Ordenar jogos" value={order} onChange={e=>setOrder(e.target.value)}>{["Nome","Horas","Troféus"].map(x=><option key={x}>{x}</option>)}</select></div><div className="index">{data.games.filter(g=>g.title.toLowerCase().includes(query.toLowerCase())).sort((a,b)=>order==="Nome"?a.title.localeCompare(b.title):order==="Horas"?b.hours-a.hours:b.earned-a.earned).map(g=><a key={g.id} href={link("jogo",g.id)}>{g.art&&<img src={g.art} alt=""/>}<div><small>{g.platform||g.genre}</small><h2>{g.title}</h2><p>{hour(g)} · {g.earned} troféus ganhos</p></div><b>↗</b></a>)}</div></>}
    {page==="trofeus"&&<><h1>Troféus</h1><div className="filters"><select aria-label="Jogo" value={trophyGame} onChange={e=>setTrophyGame(e.target.value)}><option value="">Todos os jogos</option>{options}</select><select aria-label="Categoria" value={rank} onChange={e=>setRank(e.target.value)}><option value="">Categorias</option>{Object.entries(ranks).map(([k,v])=><option key={k} value={k}>{v}</option>)}</select><select aria-label="Estado" value={status} onChange={e=>setStatus(e.target.value)}><option value="">Todos os estados</option>{["Conquistado","Pendente","Indisponível"].map(x=><option key={x}>{x}</option>)}</select></div>{awards(data.trophies.filter(t=>(!trophyGame||t.gameId===trophyGame)&&(!rank||t.tier===rank)&&(!status||state(t)===status)))}</>}
    {page==="galeria"&&<><h1>Galeria</h1><div className="filters"><select aria-label="Álbum" value={album} onChange={e=>setAlbum(e.target.value)}><option value="">Todos os jogos</option>{options}</select><select aria-label="Tipo" value={medium} onChange={e=>setMedium(e.target.value)}><option value="">Tudo</option><option value="photo">Fotos</option><option value="video">Clipes</option></select></div>{photos(data.captures.filter(c=>(!album||album===c.gameId)&&(!medium||medium===c.kind)))}</>}
    {(page==="jogo"||page==="midia")&&<button className="back" onClick={()=>{if(history.state?.acervo)history.back();else location.hash=active}}>← Voltar</button>}
    {page==="jogo"&&game&&<><div className="gamehead">{game.art&&<img src={game.art} alt=""/>}<div><small>{[game.platform,game.genre].filter(Boolean).join(" · ")}</small><h1>{game.title}</h1><p>{game.description}</p><p>{hour(game)} · {game.total?game.earned+" / "+game.total+" troféus":"Troféus indisponíveis"}{game.trophiesKnown===false&&game.total>0?" · Contagem parcial":""}{game.platinum?" · Platina confirmada":""}</p>{game.lastPlayed&&<small>Última sessão · {game.lastPlayed}</small>}</div></div><div className="rule"><h2>Mídias do jogo</h2></div>{photos(data.captures.filter(c=>c.gameId===game.id))}<div className="rule"><h2>Troféus</h2></div>{awards(data.trophies.filter(t=>t.gameId===game.id))}</>}
    {page==="midia"&&media&&<><div className="viewer">{media.kind==="photo"?<img src={media.preview} alt={media.title}/>:<video src={media.source} poster={media.preview} controls playsInline preload="none"/>}</div><div className="rule"><h2>{media.title}</h2><a href={media.downloadSource||media.source} download={media.fileName}>Baixar ↓</a></div><p><a href={link("jogo",media.gameId)}>{name(media.gameId)}</a> · {media.date}{media.duration&&" · "+media.duration}</p>{!!media.trophyIds?.length&&awards(data.trophies.filter(t=>media.trophyIds?.includes(t.id)))}</>}
    </main><nav aria-label="Navegação principal">{sections.map(([key,label])=><a key={key} aria-current={active===key?"page":undefined} href={"#"+key}>{label}</a>)}</nav></>
}
window.addEventListener("click",event=>{
  if(event.defaultPrevented||event.ctrlKey||event.metaKey||event.shiftKey||event.altKey||event.button!==0)return;
  const anchor=(event.target as Element).closest<HTMLAnchorElement>("a[href^='#']");
  if(!anchor||anchor.hash===location.hash)return;
  event.preventDefault();history.pushState({acervo:true},"",anchor.hash);window.dispatchEvent(new Event("hashchange"));
});
const root=createRoot(document.getElementById("root")!);
if(import.meta.env.DEV&&new URLSearchParams(location.search).has("local")){
  fetch("/catalog.json").then(r=>r.json()).then(data=>root.render(<Acervo data={data}/>)).catch(()=>root.render(<p>Catálogo indisponível.</p>));
}else root.render(<Acervo data={demo}/>);
