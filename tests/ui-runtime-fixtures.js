// Mocks inside the desktop QuickJS process only. No network exists here.
if (typeof Date.parse !== "undefined") throw Error("Expected the native Date.now-only profile");
globalThis.__runtime_failed = 0;
globalThis.__qa = { errors: [], requests: 0, mediaReturned: 0, canceled: 0, nodes: new Map(), children: new Map() };
__qa.animations=[];
const animateValue=NativeUI.animValueAnimate;
NativeUI.animValueAnimate=(handle,target,config,done)=>{__qa.animations.push({handle,from:NativeUI.animValueGet(handle),target,duration:config.duration});return animateValue(handle,target,config,done);};
const originalError = console.error;
console.error = (...args) => { __qa.errors.push(args.map(String).join(" ")); if(__case!=="render-error")originalError(...args); };

// Observe the real native scene without changing its operations.
const create = NativeUI.createNode, props = NativeUI.setProps, destroy = NativeUI.destroyNode;
const append = NativeUI.appendChild, insert = NativeUI.insertBefore, remove = NativeUI.removeChild, spans = NativeUI.setTextSpans;
NativeUI.createNode = (type) => { const id = create(type); __qa.nodes.set(id, { type }); return id; };
NativeUI.setProps = (id, value) => { const old = __qa.nodes.get(id); if (old) Object.assign(old, value); return props(id, value); };
const link = (parent, child) => { if (!__qa.children.has(parent)) __qa.children.set(parent, new Set()); __qa.children.get(parent).add(child); };
NativeUI.appendChild = (parent, child) => { link(parent, child); return append(parent, child); };
NativeUI.insertBefore = (parent, child, before) => { link(parent, child); return insert(parent, child, before); };
NativeUI.removeChild = (parent, child) => { __qa.children.get(parent)?.delete(child); return remove(parent, child); };
const forget = (id) => { for (const child of __qa.children.get(id) ?? []) forget(child); __qa.children.delete(id); __qa.nodes.delete(id); };
NativeUI.destroyNode = (id) => { forget(id); return destroy(id); };
NativeUI.setTextSpans = (id, value) => { const old = __qa.nodes.get(id); if (old && value.length) old.text = value.map(v => v.text ?? "").join(""); return spans(id, value); };

const layoutStress=__case.startsWith("layouts-");
const count = layoutStress?Number(__case.slice(8)):__case === "gallery-window" ? 9 : __case === "gallery" ? 4 : __case === "catalog500" ? 500 : ["carousel","feedback","trophy-controls","photo-memory"].includes(__case) ? 14 : 2;
const games = Array.from({ length: count }, (_, i) => ({ id: "PPSA" + String(i + 1).padStart(5, "0"), title: __case === "render-error" ? null : "Local game " + (i + 1), platform: "PS5", minutes: 60, earned: 1, total: 36, lastPlayed: "2026-10-16T09:00:00Z", genre: "", description: "", timeKnown: true, trophiesKnown: true }));
const data = { profile: "PC mock", games, trophies: [], memories: [], mode: "live", detailsDeferred: count > 24 };
if(__case==="trophy-controls"){
 for(const g of games){g.total=12;for(let i=0;i<12;i++)data.trophies.push({id:g.id+"-"+i,gameId:g.id,title:"Trophy "+g.id+" "+i,description:"Mock local trophy",tier:i===0?"gold":"bronze",earned:i===0,stateKnown:true});}
}
if(__case==="feedback"||__case==="nav-sound"||__case==="photo-shortcut"||__case==="search-keyboard"){
 __qa.pulses=0;__qa.tones=0;
 __qa.lights=[];__qa.cues=[];
 globalThis.__trofyFeedback={photoOpen(){__qa.tones++;__qa.photoSounds=(__qa.photoSounds??0)+1;return true;},squareHold(enabled,haptics){__qa.squareEnabled=enabled;__qa.squareHaptics=haptics;},readPreferences(){return '{"holidayNoticeSeen":true}';},savePreferences(value){__qa.padPrefs=JSON.parse(value);return true;},tone(id){__qa.tones++;__qa.cues.push(id);return true;},vibration(enabled){__qa.vibration=enabled;},pulse(){__qa.pulses++;return true;},light(id,enabled){__qa.lights.push({id,enabled});return false;}};
}
if(__case==="feedback")data.trophies.push({id:games[0].id+"-0000",gameId:games[0].id,title:"Platinum",description:"",tier:"platinum",earned:true,stateKnown:true});
if(__case==="session-store"){
 data.diagnostics=["CACHE:SESSION_ONLY"];
 globalThis.__trofyFeedback={readPreferences(){return "";},savePreferences(){return false;},tone(){return false;},pulse(){return false;},light(){return false;}};
}
if(__case==="persistent-settings"){
 let readyChecks=0,state=2,polls=0;
 __qa.savedPreferences=[];__qa.earlyWrites=0;
 globalThis.__trofyFeedback={
  storageReady(){return ++readyChecks>=3;},
  readPreferences(){return readyChecks>=3?' {"theme":"night","sound":3,"momentLimit":12,"holidayNoticeSeen":true}':"";},
  savePreferences(value){if(readyChecks<3)__qa.earlyWrites++;__qa.savedPreferences.push(JSON.parse(value));state=1;polls=0;return false;},
  preferencesState(){if(state===1&&++polls>=3)state=2;return state;},
  tone(){return false;},pulse(){return false;},light(){return false;}
 };
}
globalThis.__ps5ReactNative = { platform: "ps5", language:"pt-BR", exit() {}, pad: { state() { return { connected: true, buttons: 0 }; } } };
if(__case==="web-settings"){
 __qa.webStarts=0;
 globalThis.__trofyFeedback={readPreferences(){return '{"language":"en","holidayNoticeSeen":true,"web":{"enabled":true,"automatic":true,"pin":"345678"}}';},savePreferences(){return true;},preferencesState(){return 2;},tone(){return false;},pulse(){return false;},light(){return false;}};
 globalThis.__trofyWeb={start(){__qa.webStarts++;},status(){return 'http://192.168.42.7:9111';},pin(){return '345678';},ticket(){return 'a'.repeat(32);},qrImage(side,modules){__qa.qr={side,modules};return 'pc-qr';}};
}
if(__case==="update-ui"){
 __qa.updateExited=false;
 __qa.updateCalls=0;
 globalThis.__ps5ReactNative.exit=()=>{__qa.updateExited=true;};
 globalThis.__trofyFeedback={readPreferences(){return '{"holidayNoticeSeen":true,"updateAutoCheck":true}';},savePreferences(){return true;},preferencesState(){return 2;},tone(){return false;},pulse(){return false;},light(){return false;}};
 const stale={currentVersion:"0.1.0",state:"ready",available:true,latestVersion:"0.3.49",sha256:"",size:134217728,bytesLoaded:134217728,bytesTotal:134217728,stagedVersion:"0.3.49",notes:["Trofy Web stale cache"],error:"",checkedAt:1700000000,installKind:"exfat",targetName:"Trofy.exfat",targetCount:1,writable:true,freeBytes:500000000};
 globalThis.__trofyUpdate={
  status(){__qa.updateCalls++;return {busy:false,statusRaw:JSON.stringify(stale),statusSeq:1,actionRaw:"",actionSeq:0};},
  refresh(){__qa.updateCalls++;return true;},
  check(){__qa.updateCalls++;return true;},
  download(){__qa.updateCalls++;return true;},
  cancel(){__qa.updateCalls++;return true;},
  apply(){__qa.updateCalls++;return true;}
 };
}
if(__case.startsWith('locale-')){
 const locales={'locale-en':'ar','locale-es':'es-MX','locale-fr':'fr-CA'};
 if(__case==='locale-missing')delete globalThis.__ps5ReactNative.language;
 else globalThis.__ps5ReactNative.language=locales[__case];
 data.games[0].title='Configurações';
 data.games[0].minutes=1080;data.games[0].total=0;data.games[0].earned=0;
 data.games[0].description='Dados locais do perfil. Horas baseadas nas sessões registradas.';
}
globalThis.__trofyReadOnly = {
  readStartup() { __qa.startAt=Date.now();return { name: "PC mock", pending: true }; },
  pollStartup() { return __case === "startup-timeout" ? null : data; },
  cancelStartup() { __qa.canceled++; },
  notifyHomeReady() { __qa.elapsed=Date.now()-__qa.startAt;__qa.homeReadyCalls = (__qa.homeReadyCalls ?? 0) + 1; }
};
globalThis.__qa.heroRetains = 0;
globalThis.__trofyArtwork = { retain(kind) {
  if (__case === "hero-cache" && kind === "background") { __qa.heroRetains++; return { token: 1, source: "pc-hero", pending: false }; }
  return null;
}, release() {}, poll() { return []; } };
if(__case==="gallery-filtered"){
 __qa.warm=new Set();
 __trofyArtwork.prefetch=(kind,id)=>{if(kind==="mediaThumb")__qa.warm.add(id);};
 __trofyArtwork.cancelPrefetch=kind=>{if(kind==="mediaThumb")__qa.warm.clear();};
}
if(__case==="memory-diagnostics"){
 globalThis.__trofyArtwork.limitMiB=128;
 globalThis.__trofyArtwork.memory=()=>({heapCapacity:256*1048576,heapUsed:180*1048576,heapPeak:210*1048576,allocationFailures:0,pixelUsed:99*1048576,pixelPeak:111*1048576,pixelLimit:128*1048576});
}
if(__case==="hero-cache"||__case==="photo-controls"||__case==="photo-memory"||__case==="photo-pending"||__case==="photo-shortcut"){
 let token=0;const tokens=new Map();__qa.activeArt=new Map();
 globalThis.__trofyArtwork={
  peek(kind,key){
   if(__case==="photo-pending"&&kind==="background"&&key==="PPSA00002"&&__qa.wallpaperResolved)return {pending:false,error:"ART:UNAVAILABLE"};
   return null;
  },
  retain(kind,key){const id=kind+":"+key;tokens.set(++token,id);__qa.activeArt.set(id,(__qa.activeArt.get(id)??0)+1);if(kind==="background")__qa.heroRetains++;return __case==="photo-pending"&&id==="background:PPSA00002"?(__qa.wallpaperResolved?{token,pending:false,error:"ART:UNAVAILABLE"}:{token,pending:true}):{token,source:"pc-"+id,pending:false};},
  release(token){const id=tokens.get(token);if(id){__qa.activeArt.set(id,__qa.activeArt.get(id)-1);tokens.delete(token);}},
  poll(){
   if(__case!=="photo-pending"||!__qa.wallpaperResolved)return [];
   return [...tokens].filter(([,id])=>id==="background:PPSA00002").map(([token])=>({token,pending:false,error:"ART:UNAVAILABLE"}));
  }
 };
}
if(__case==="warm-cache"){
 let reads=0;
 __trofyReadOnly.readStartup=()=>({name:"PC mock",pending:true,cached:data});
 __trofyReadOnly.pollStartup=()=>++reads===1?{mode:"unavailable",games:[],memories:[],trophies:[],diagnostics:["LOADER:SEND_ELF"]}:data;
 const cached=new Map();let token=0;__qa.prefetched=0;
 globalThis.__trofyArtwork={
  prefetch(kind,key){__qa.prefetched++;cached.set(kind+":"+key,{token:0,source:"pc-warm-"+key,pending:false});},
  peek(kind,key){return cached.get(kind+":"+key)??null;},
  retain(kind,key){const id=kind+":"+key;if(!cached.has(id)){__qa.prefetched++;cached.set(id,{source:"pc-warm-"+key,pending:false});}return {...cached.get(id),token:++token};},release(){},poll(){return [];}
 };
}
if(__case==="hide-game"){
 __qa.lastPreferences={};
 globalThis.__trofyFeedback={readPreferences(){return "{}";},savePreferences(value){__qa.lastPreferences=JSON.parse(value);return true;},tone(){return false;},pulse(){return false;},light(){return false;}};
}
if(["image-reuse","startup-visuals","startup-art-timeout"].includes(__case)){
 let token=0;const cached=new Map(),leases=new Map();__qa.activeArt=new Map();__qa.imageReads=new Map();
 const view=a=>Date.now()>=a.due?{source:"pc-"+a.id,pending:false,bytes:1024*1024}:{pending:true};
 const request=(kind,key)=>{const id=kind+":"+key;let a=cached.get(id);if(!a){a={id,due:kind==="cover"?0:__case==="startup-art-timeout"?Infinity:Date.now()+900};cached.set(id,a);__qa.imageReads.set(id,(__qa.imageReads.get(id)??0)+1);}return a;};
 globalThis.__trofyArtwork={
  prefetch:request,
  peek(kind,key){const a=cached.get(kind+":"+key);return a?view(a):null;},
  retain(kind,key){const a=request(kind,key);leases.set(++token,a);__qa.activeArt.set(a.id,(__qa.activeArt.get(a.id)??0)+1);return {token,...view(a)};},
  release(token){const a=leases.get(token);if(a){leases.delete(token);__qa.activeArt.set(a.id,__qa.activeArt.get(a.id)-1);if(a.id.startsWith("mediaThumb:")&&!__qa.activeArt.get(a.id))cached.delete(a.id);}},
  poll(){return [...leases].map(([token,a])=>({token,...view(a)}));}
 };
}
if(__case==="trophy-detail"){
 data.trophies.push({id:games[0].id+"-0001",gameId:games[0].id,title:"Linked trophy",description:"Fixture",tier:"gold",earned:true,stateKnown:true});
}
let pending = null, pendingMeta = null, due = 0;
globalThis.__trofyCollection = {
  request(kind, game, cursor) {
    if (pending) return false;
    if (__case==="trophy-detail" && kind==="trophy:0001"){
      __qa.requests++;
      pendingMeta={kind,game,cursor};
      pending={...data,memories:Array.from({length:cursor?2:6},(_,i)=>({id:game+"-"+(cursor?"linked-next-":"linked-")+i,gameId:game,title:"Linked capture "+i,date:"2026-10-16T09:00:00Z",kind:"image"})),mediaMore:!cursor,mediaCursor:cursor?"":"next"};
      due=Date.now();
      return true;
    }
    if (kind !== "media" || (cursor&&__case!=="gallery-filtered"&&__case!=="gallery-large"&&__case!=="gallery"&&__case!=="gallery-atomic"&&__case!=="gallery-astrobot")) throw Error("Unexpected startup collection");
    __qa.requests++;
    pendingMeta={kind,game,cursor};
    pending = { ...data, memories: [
      { id: game + "-one", gameId: game, title: "Local photo", date: "2026-10-16T09:00:00.01Z", kind: "image" },
      { id: game + "-two", gameId: game, title: "Local clip", date: "2026-10-16T09:00:00.1Z", kind: "video" }
    ] };
    if((__case==="gallery-empty"&&game==="PPSA00001")||(__case==="carousel"&&game==="PPSA00006"))pending.memories=[];
    if(__case==="gallery-empty"&&game==="PPSA00002")pending.memories=[{ id: game + "-one", gameId: game, title: "Local photo", date: "2026-10-16T09:00:00.01Z", kind: "image" }];
    if(__case==="gallery-polish"||layoutStress){
      const photo=i=>({id:game+"-"+i+".png",gameId:game,title:"Captura de tela",kind:"image",date:"2026-10-16T09:00:00Z"});
      pending.memories=[photo(1),photo(2)];
      if(game==="PPSA00001")for(const ext of ["webm","mp4"])pending.memories.push({...photo(3),id:game+"-3."+ext,kind:"video",title:"Clipe de jogo",durationMs:29000});
    }
    if(__case==="gallery"){
      pending.memories=Array.from({length:cursor?2:12},(_,i)=>({id:game+"-"+(cursor?"next-"+i:i===0?"one":i===1?"two":i),gameId:game,title:i===1?"Local clip":"Local photo",date:"2026-10-16T09:00:00Z",kind:i===1?"video":"image"}));
      pending.mediaMore=!cursor;pending.mediaCursor=cursor?"":"next";
    }
    if(__case==="gallery-astrobot"){
      const start=cursor?.startsWith("p:")?Number(cursor.slice(2)):Number(cursor||0);
      const end=Math.min(43,start+12);
      pending.memories=Array.from({length:end-start},(_,i)=>{
        const n=start+i;
        const vid=n>=38;
        return {id:vid?`video/_QkVidEdt/${game}/clip-${n}.MP4`:`photo/NPXS40087/${game}/001/shot-${n}.png`,gameId:game,title:vid?"Clip":"Shot",date:"2026-10-16T09:00:00Z",kind:vid?"video":"image",format:vid?"mp4":"png"};
      });
      Object.assign(pending,{mediaTotal:43,mediaPhotos:38,mediaVideos:5,mediaCountsComplete:true,mediaMore:end<43,mediaCursor:end<43?`p:${end}`:""});
    }
    if(__case==="gallery-filtered"){
      const start=Number(cursor||0),end=Math.min(276,start+16);
      pending.memories=Array.from({length:end-start},(_,i)=>{
        const n=start+i;
        return {id:game+"-"+n,gameId:game,title:"Capture",date:"2026-10-16T09:00:00Z",kind:n>=8&&n<47?"video":"image"};
      });
      Object.assign(pending,{mediaTotal:276,mediaPhotos:237,mediaVideos:39,mediaCountsComplete:true,mediaMore:end<276,mediaCursor:end<276?String(end):""});
      __qa.loaded=end;
    }
    if(__case==="gallery-large"){
      const start=Number(cursor||0),end=Math.min(53,start+18);
      pending.memories=Array.from({length:end-start},(_,i)=>({id:game+"-"+(start+i),gameId:game,title:"Capture",date:"2026-10-16T09:00:00Z",kind:(start+i)%2?"video":"image"}));
      Object.assign(pending,{mediaTotal:53,mediaPhotos:27,mediaVideos:26,mediaCountsComplete:true,mediaMore:end<53,mediaCursor:end<53?String(end):""});
      if(cursor)__qa.nextPage=cursor;
    }
    if(__case==="gallery-atomic"){
      if(game==="PPSA00001"){
        pending.memories=Array.from({length:cursor?5:10},(_,i)=>({id:game+"-"+(cursor?"p2-"+i:"p1-"+i),gameId:game,title:i===0?"Clip":"Photo",date:"2026-10-16T09:00:00Z",kind:i===0?"video":"image"}));
        pending.mediaMore=!cursor;pending.mediaCursor=cursor?"":"p2";
        if(!cursor)Object.assign(pending,{mediaTotal:15,mediaPhotos:13,mediaVideos:2,mediaCountsComplete:true});
        else pending.mediaCountsComplete=false;
      }else{
        pending.memories=[
          {id:game+"-a",gameId:game,title:"Photo A",date:"2026-10-16T09:00:00Z",kind:"image"},
          {id:game+"-b",gameId:game,title:"Photo B",date:"2026-10-16T09:00:00Z",kind:"image"},
          {id:game+"-c",gameId:game,title:"Clip C",date:"2026-10-16T09:00:00Z",kind:"video"},
        ];
        pending.mediaMore=false;pending.mediaCursor="";
        pending.mediaTotal=3;pending.mediaPhotos=2;pending.mediaVideos=1;pending.mediaCountsComplete=true;
      }
    }
    due = Date.now() + ((__case==="gallery-large"&&cursor)||__case === "slow-media" || __case === "gallery-window" || (__case === "gallery-atomic" && game === "PPSA00001" && cursor === "p2") ? 2500 : 0);
    return true;
  },
  cancel(kind, game, cursor) {
    if (pending && pendingMeta && (!kind || (pendingMeta.kind === kind && pendingMeta.game === game && pendingMeta.cursor === cursor))) {
      pending = null; pendingMeta = null; __qa.collectionCanceled = (__qa.collectionCanceled ?? 0) + 1;
    }
  },
  poll() {
    if (__case === "media-error") { pending = null; pendingMeta = null; throw Error("Mock inaccessible capture metadata"); }
    if (Date.now() < due) return null;
    const value = pending;
    pending = null; pendingMeta = null;
    if (value) __qa.mediaReturned++;
    return value;
  }
};
if(__case==="gallery-atomic"){
 data.detailsDeferred=true;
 __trofyCollection.indexAllMedia=()=>true;
 __trofyCollection.pollMediaIndex=()=>{
   if(!__qa.releasePartial)return null;
   __qa.partialReturned=true;
   return {indexed:true,partial:true,mediaIndex:{
     PPSA00001:{total:1,photos:1,videos:0,countsComplete:false,mediaMore:true,memories:[]}
   }};
 };
}
if (typeof __refreshText === "function") {
 globalThis.__trofyFeedback ??= {readPreferences(){return "";},savePreferences(){return false;},tone(){return false;},pulse(){return false;},light(){return false;}};
 globalThis.__trofyFeedback.refreshText=()=>{__qa.repaints=(__qa.repaints??0)+1;__refreshText();};
}


if(__case==="gallery-polish"||layoutStress){
  __ps5ReactNative.language="en";
  __qa.thumbs=new Set();
  if(layoutStress){
    __trofyFeedback={...__trofyFeedback,readPreferences(){return '{"holidayNoticeSeen":true,"libraryLayout":"unknown"}';},
      savePreferences(value){__qa.layout=JSON.parse(value).libraryLayout;return false;}};
  }
  __qa.transitions=[];__qa.commands=[];__qa.videos=[];__qa.livePhotos=new Set();__qa.prefetchedPhotos=[];__qa.prefetchedThumbs=[];__qa.cachedPhotos=new Set();
  let token=0;
  const image=(kind,key)=>kind==="photo"&&key===__qa.delayedPhoto ? {pending:true}
    : {source:(kind==="mediaThumb"?"pc-thumb-":"pc-")+key,width:3840,height:2160,pending:false};
  __trofyArtwork={
    peek:image,
    memory(){return {heapCapacity:256*1048576,photoNeighbors:1};},
    warmCovers(ids){__qa.warmed=ids;},
    prefetch(kind,key){if(kind==="photo"){__qa.prefetchedPhotos.push(key);__qa.cachedPhotos.add(key);}if(kind==="mediaThumb")__qa.prefetchedThumbs.push(key);},
    cancelPrefetch(){},
    retain(kind,key){token++;if(kind==="mediaThumb")__qa.thumbs.add(key);if(kind==="photo")__qa.livePhotos.add(token);return {...image(kind,key),token};},
    release(id){__qa.livePhotos.delete(id);},
    poll(){return __qa.completedPhoto ? [...__qa.livePhotos].map(token=>({...image("photo",__qa.completedPhoto),token})) : [];}
  };
  globalThis.__trofyDisplay={
    transition(ms){__qa.transitions.push(ms);},
    photo(key,hud){__qa.photo=key;__qa.hud=hud;},
    hasPhoto(key){return key!==__qa.delayedPhoto&&__qa.cachedPhotos.has(key);},
    prefetchPhoto(key){__qa.cachedPhotos.add(key);},
    video(key){__qa.videos.push(key);return true;},
    playing(){return true;},
    progress(){return __qa.progress ?? {positionMs:5000,durationMs:29000,paused:false,playing:true};},
    control(action){if(action==="dismiss"){__qa.photo="";__qa.dismissed=true;}else __qa.commands.push(action);}
  };
}
