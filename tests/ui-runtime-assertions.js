function check(value, label) {
  if (!value) { __runtime_failed++; console.error("FAIL", __case, label); }
}
function textExists(text) { return [...__qa.nodes.values()].some(node => node.text === text); }
function homeExists() { return JSON.parse(__ps5ReactInspect()).some(node => node.focusKey === "home-record"); }
for (let frame = 0; frame < 650; frame++) {
  NativeUI.tick(16);
  __ps5ReactFrame(16);
  NativeUI.commit();
  if (__case !== "render-error") {
    check(!textExists("Cada jogo, uma história."), "in-app splash slogan never appears");
    check(!__qa.animations.some(a => a.duration === 570), "no in-app splash ray animation runs");
  }
}
check(!textExists("Cada jogo, uma história."), "splash removed");
if (__case !== "render-error" && JSON.parse(__ps5ReactInspect()).some(n => n.focusKey === "holiday-popup-keep")) {
  __ps5ReactFocus("holiday-popup-keep");
  __ps5ReactDispatch("confirm");
  for (let i = 0; i < 15; i++) { NativeUI.tick(16); __ps5ReactFrame(16); NativeUI.commit(); }
}
if (__case !== "render-error") check((__qa.homeReadyCalls ?? 0) >= 1, "Home UI notifies the native compositor");
check(__qa.requests <= 2, "at most two metadata pages");
if(__case==="startup-visuals")check(__qa.elapsed>=900&&__qa.elapsed<1250,"launch waits for visible originals and reveals promptly");
if(__case==="startup-art-timeout")check(__qa.elapsed>=4950&&__qa.elapsed<5100,"hard boot deadline includes artwork");
if (__case === "render-error") {
  check(textExists("Sua biblioteca") && !textExists("Código: UI:RENDER"), "screen recovers to Library");
  check(__qa.errors.includes("UI:RENDER"), "intentional render fault was logged");
} else {
  check(__qa.errors.length === 0, "no native UI exceptions");
  if (__case==="layouts-0")check(__ps5ReactFocus("nav-games"),"empty library reachable");
  else if (__case !== "startup-timeout") check(homeExists(), "home survived data and media arrival");
  else check(__qa.canceled > 0 && __qa.requests === 0, "startup timeout cancels collection");
  if (["media", "slow-media", "catalog500"].includes(__case)) check(__qa.mediaReturned === 2, "metadata arrived without Date.parse");
}
if(__case.startsWith('locale-')){
 const en=__case==='locale-en'||__case==='locale-missing',es=__case==='locale-es';
 const frames=()=>{for(let i=0;i<30;i++){NativeUI.tick(16);__ps5ReactFrame(16);NativeUI.commit();}};
 check(textExists(en?'YOUR LAST GAME':es?'TU ÚLTIMO JUEGO':'VOTRE DERNIER JEU'),'native home is translated');
 check(textExists('Configurações'),'console-provided game title is preserved');
 check(__ps5ReactFocus("memory-PPSA00001-one"),"localized capture preview is reachable");
 __ps5ReactDispatch("confirm");frames();
 check(!textExists(en?"Back":es?"Volver":"Retour"),"capture viewer opens with HUD hidden");
 __ps5ReactDispatch("square");frames();
 check(textExists(en?"Back":es?"Volver":"Retour"),"capture viewer translates the circle hint");
 __ps5ReactDispatch("back");frames();
 __ps5ReactDispatch('touchpad');frames();
 check(textExists(en?'Settings':es?'Configuración':'Paramètres'),'settings translated');
 check(textExists(en?'Hidden games':es?'Juegos ocultos':'Jeux masqués'),'hidden management translated');
 for(const [choice,title] of [['en','Settings'],['es','Configuración'],['fr','Paramètres'],['pt-BR','Configurações'],['ko','설정'],['zh-CN','设置'],['ja','設定']]){
  check(__ps5ReactFocus('settings-language-'+choice),'manual language reachable '+choice);
  __ps5ReactDispatch('confirm');frames();check(textExists(title),'language updates without restarting '+choice);
 }
 check(__qa.repaints>=7,'font-family changes request a clean native frame');
 check(__ps5ReactFocus('settings-language-auto'),'Automatic reachable');__ps5ReactDispatch('confirm');frames();
 check(textExists(en?'Settings':es?'Configuración':'Paramètres'),'Automatic returns to console language');
 check(__ps5ReactFocus('settings-diagnostics'),'stable controller IDs across languages');__ps5ReactDispatch('confirm');frames();
 check(textExists(en?'IMAGES / MEMORY':es?'IMÁGENES / MEMORIA':'IMAGES / MÉMOIRE'),'diagnostic translated');
 __ps5ReactDispatch('back');frames();__ps5ReactDispatch('back');frames();
 check(__ps5ReactFocus('home-record'),'localized game record reachable');__ps5ReactDispatch('confirm');frames();
 check(textExists(en?'about 18 hours played':es?'about 18 hours jugadas':'about 18 hours jouées'),'composed game playtime translated');
 check(textExists(en?'PS5 · YOUR JOURNEY':es?'PS5 · TU RECORRIDO':'PS5 · VOTRE PARCOURS'),'game overview journey translated');
 check(!textExists('Dados locais do perfil. Horas baseadas nas sessões registradas.'),'generated reader description translated');
 check(__qa.errors.length===0,'localized UI has no native exceptions');
}
if (__case === "web-settings") {
 const frames=()=>{for(let i=0;i<40;i++){NativeUI.tick(16);__ps5ReactFrame(16);NativeUI.commit();}};
 __ps5ReactDispatch("touchpad");frames();
 check(__ps5ReactFocus("settings-web"),"web section is reachable");frames();
 check(textExists("345678")&&textExists("http://192.168.42.7:9111"),"automatic PIN and address are shown");
 check(__qa.qr?.side>20&&__qa.qr.modules.length===__qa.qr.side**2,"QR matrix generated from paired URL");
 __ps5ReactDispatch("right");frames();
 check(JSON.parse(__ps5ReactInspect()).some(n=>n.focusKey==="settings-web-refresh"&&n.focused),"right moves straight to refresh");
 const starts=__qa.webStarts;__ps5ReactDispatch("confirm");frames();check(__qa.webStarts>starts,"refresh button starts the connection");
 check(__qa.errors.length===0,"web settings have no native exceptions");
}
if (__case === "settings"||__case==="session-store"||__case==="persistent-settings") {
  const advance = () => { for (let i = 0; i < 20; i++) { NativeUI.tick(16); __ps5ReactFrame(16); NativeUI.commit(); } };
  __ps5ReactDispatch("touchpad"); advance();
  check(textExists("Configurações") && textExists("Jogos ocultos"), "final settings rendered natively");
  check(textExists("Made with ❤ by flamer"),"flamer byline appears in shared settings footer");
  check(!textExists("Padrão")&&!textExists("Modo noturno")&&!textExists("12 momentos")&&!textExists("Aparência")&&!textExists("Estalo")&&!textExists("Pluma"), "fixed defaults have no controls or decorative labels");
  check([...__qa.nodes.values()].some(n=>/^v0\.1$/.test(n.text??"")),"settings display the app version");
  check(!textExists("Pôster claro")&&!textExists("Pôster imersivo"),"photo model selection exists only in photo mode");
  if(__case==="session-store")check(textExists("Alterações apenas nesta sessão"),"nonpersistent preferences are explicit");
  if(__case==="persistent-settings"){
   check(__qa.earlyWrites===0,"defaults never overwrite preferences before hydration");
   check(__qa.savedPreferences.length===1&&__qa.savedPreferences[0].theme==="blue"&&__qa.savedPreferences[0].sound===3&&__qa.savedPreferences[0].momentLimit===3&&__qa.savedPreferences[0].haptic===0&&__qa.savedPreferences[0].light===true&&__qa.savedPreferences[0].motion===true,"persisted settings hydrate before autosave");
   check(textExists("Alterações salvas nesta instalação"),"asynchronous save acknowledgment reaches settings");
  }
  check(!__ps5ReactFocus("settings-telegram")&&!textExists("Telegram"),"upstream Telegram tab removed from settings");
  check(!__ps5ReactFocus("settings-update")&&!textExists("Atualização")&&!textExists("Nova versão"),"Updates tab and new version badge removed from settings");
  check(__ps5ReactFocus("settings-github"),"controller can focus GitHub");
  advance();
  check(textExists("Made with ❤ by flamer")&&!textExists("PS5 React")&&textExists("github.com/flamer-xo/PlayHub-PS5")&&[...__qa.nodes.values()].some(n=>n.imageName==="github-trofy"),"GitHub shows the PlayHub-PS5 repository QR and flamer byline");
  check(__ps5ReactFocus("settings-diagnostics"), "controller can focus diagnostics");
  __ps5ReactDispatch("confirm"); advance();
  check(textExists("IMAGENS / MEMÓRIA"), "diagnostic screen rendered natively");
  if(__case==="session-store")check(textExists("CACHE:SESSION_ONLY"),"session storage explained in diagnostic");
  check(!textExists("Tentar imagens novamente"), "manual image retry is not exposed");
  __ps5ReactDispatch("back"); advance();
  check(textExists("Configurações"), "back restores settings");
  check(__qa.errors.length === 0, "settings and diagnostics have no native exceptions");
}
if (__case === "hero-cache") {
  const advance = () => { for (let i = 0; i < 20; i++) { NativeUI.tick(16); __ps5ReactFrame(16); NativeUI.commit(); } };
  check(__qa.heroRetains === 1, "one root-owned hero lease");
  const heroNodes=[...__qa.nodes.entries()].filter(([id,node])=>node.imageName==="pc-background:PPSA00001");
  check(heroNodes.length===1,"one home image, without a duplicate backing layer");
  if(heroNodes.length===1){
    const [id,node]=heroNodes[0];
    const parent=[...__qa.children.entries()].find(([key,children])=>children.has(id));
    const clip=parent&&__qa.nodes.get(parent[0]);
    check(node.width===602&&node.height===654,"home image uses the full original 602x654 area");
    check(clip?.width===602&&clip?.height===654,"home clipping reaches both the upper side and lower rounded corner");
  }
  for (const key of ["nav-games", "nav-trophies", "nav-gallery", "nav-home"]) {
    check(__ps5ReactFocus(key), "focus navigation " + key);
    __ps5ReactDispatch("confirm"); advance();
    check((__qa.activeArt.get("mediaThumb:PPSA00001-one")??0)>=1,"root preview survives leaving Home");
  }
  check(__qa.heroRetains === 1, "navigation did not release/reacquire hero");
  check(homeExists() && !textExists("Preparando imagem"), "hero immediately ready on return");
  check(__ps5ReactFocus("memory-PPSA00001-one"), "focus a local photo");
  __ps5ReactDispatch("confirm"); advance();
  check(__qa.activeArt.get("mediaThumb:PPSA00001-one")===1,"photo overlay releases hidden duplicate preview lease while root preview remains");
  __ps5ReactDispatch("back"); advance();
  check(__qa.heroRetains === 1 && homeExists() && !textExists("Preparando imagem"), "photo roundtrip preserves the same hero");
  check(__qa.errors.length === 0, "native library and image navigation have no exceptions");
}
if(__case==="carousel"){
 const frames=(n)=>{for(let i=0;i<n;i++){NativeUI.tick(16);__ps5ReactFrame(16);NativeUI.commit();}};
 check(__ps5ReactFocus("nav-games"),"focus library tab");__ps5ReactDispatch("confirm");frames(40);
 check(__ps5ReactFocus("library-cover-0"),"focus selected cover");
 const covers=()=>JSON.parse(__ps5ReactInspect()).filter(n=>n.focusKey&&n.focusKey.startsWith("library-cover-"));
 check(covers().length===12,"two full rows and next row mounted");
 check(textExists("Sua biblioteca")&&textExists("3%")&&!textExists("da coleção"),"approved grid renders a compact percentage");
 __ps5ReactDispatch("r2");frames(40);
 check(textExists("Local game 9")&&!textExists("Local game 1"),"R2 changes the complete page");
 check(covers().length===10&&covers().some(n=>n.focusKey==="library-cover-8"&&n.focused),"next page preserves focus on a visible cover");
 __ps5ReactDispatch("l2");frames(40);
 check(__ps5ReactFocus("library-cover-0"),"L2 returns to first page");
 __ps5ReactDispatch("right");frames(3);
 check(covers().some(n=>n.focusKey==="library-cover-1"&&n.focused),"right moves between square covers");
 __ps5ReactDispatch("down");frames(3);
 check(covers().some(n=>n.focusKey==="library-cover-5"&&n.focused),"down moves to the next row");
 __ps5ReactDispatch("square");frames(20);
 check(__ps5ReactFocus("action-trophies"),"trophy shortcut available in cover actions");
 __ps5ReactDispatch("confirm");frames(40);check(textExists("Conquistadas")&&textExists("A conquistar"),"action opens game trophy filters");
 __ps5ReactDispatch("back");frames(40);
 check(covers().some(n=>n.focusKey==="library-cover-5"&&n.focused),"return preserves the focused cover");
 const focused=key=>JSON.parse(__ps5ReactInspect()).some(n=>n.focusKey===key&&n.focused);
 const send=action=>{__ps5ReactDispatch(action);frames(15);};
 send("confirm");check(focused("detail-Resumo"),"entry focuses Resumo");
 send("down");check(focused("detail-summary-content"),"down enters Resumo");
 send("up");check(focused("detail-Resumo"),"up returns to Resumo tab");
 send("right");check(focused("detail-Troféus")&&textExists("Seus marcos"),"direction only moves tab focus");
 send("confirm");check(focused("detail-Troféus")&&textExists("Troféus do jogo"),"X selects focused tab");
 send("r1");check(focused("detail-Memórias"),"R1 activates and focuses Memórias");
 send("down");check(focused("detail-Memórias"),"empty Memórias retains tab focus");
 send("l1");check(focused("detail-Troféus"),"L1 restores trophy tab focus");
 send("back");check(focused("library-cover-5"),"Circle restores same game cover");
 check(__qa.errors.length===0,"square grid, focus and trophy action have no native errors");
}
if(__case==="hide-game"){
 const frames=()=>{for(let i=0;i<35;i++){NativeUI.tick(16);__ps5ReactFrame(16);NativeUI.commit();}};
 check(__ps5ReactFocus("nav-games"),"library reachable");__ps5ReactDispatch("confirm");frames();
 check(__ps5ReactFocus("library-cover-0"),"selected cover focused");__ps5ReactDispatch("square");frames();
 check(textExists("Ocultar este jogo no Play Hub"),"square opens cover actions");
 check(__ps5ReactFocus("action-photo"),"photo action reachable with controller");__ps5ReactDispatch("confirm");frames();
 check(textExists("Modo foto")&&textExists("Alterar modelo"),"photo mode is functional, not just a study");
 check(__ps5ReactFocus("photo-stage"),"photo mode controller anchor reachable");__ps5ReactDispatch("back");frames();
 __ps5ReactDispatch("square");frames();
 check(__ps5ReactFocus("action-hide"),"hide action focusable");__ps5ReactDispatch("confirm");frames();
 check(__qa.lastPreferences.hiddenGames?.includes("PPSA00001"),"hide is stored in preferences");
 check(!textExists("Local game 1"),"hidden title removed from library");
 __ps5ReactDispatch("touchpad");frames();
 check(__ps5ReactFocus("settings-hidden"),"hidden games tab is reachable");
 __ps5ReactDispatch("confirm");frames();
 check(textExists("Jogos ocultos"),"hidden list is in its settings tab");
 check(__ps5ReactFocus("restore-PPSA00001"),"restore action reachable");__ps5ReactDispatch("confirm");frames();
 check(__qa.lastPreferences.hiddenGames?.length===0,"restore updates preferences");
 check(__qa.errors.length===0,"hide/restore has no runtime errors");
}
if(__case==="warm-cache"){
 const frames=()=>{for(let i=0;i<35;i++){NativeUI.tick(16);__ps5ReactFrame(16);NativeUI.commit();}};
 check(__qa.prefetched>0,"covers prewarmed before entering library");
 check(homeExists()&&__ps5ReactFocus("reader-retry"),"catalog retained with visible loader Retry");
 __ps5ReactDispatch("confirm");frames();
 check(homeExists()&&!JSON.parse(__ps5ReactInspect()).some(n=>n.focusKey==="reader-retry"),"live retry cleared the warning");
 check(__ps5ReactFocus("nav-games"),"library reachable");__ps5ReactDispatch("confirm");frames();
 check([...__qa.nodes.values()].some(n=>JSON.stringify(n).includes("pc-warm-PPSA00001")),"library uses native cached source");
 check(__ps5ReactFocus("nav-trophies"),"trophy tab reachable");__ps5ReactDispatch("confirm");frames();
 check(__ps5ReactFocus("nav-games"),"return library");__ps5ReactDispatch("confirm");frames();
 check([...__qa.nodes.values()].some(n=>JSON.stringify(n).includes("pc-warm-PPSA00001")),"return reuses native cached source");
 check(__qa.errors.length===0,"warm cache navigation has no runtime errors");
}


if(__case==='navigation'){
 const frames=()=>{for(let i=0;i<25;i++){NativeUI.tick(16);__ps5ReactFrame(16);NativeUI.commit();}};
 const hasFocus=key=>JSON.parse(__ps5ReactInspect()).some(n=>n.focusKey===key&&n.focused);
 check(hasFocus('nav-home'),'opening puts focus on the Home tab');
 check(__renderedPixel(645,75)===0x0864F7,'opening paints the underline under Home');
 __ps5ReactDispatch('l1');frames();check(hasFocus('nav-home'),'L1 at Home stays at the first tab');
 check(__ps5ReactFocus('nav-stats'),'stats reachable');__ps5ReactDispatch('confirm');frames();
 check(!textExists('Beta')&&!textExists('Play Hub'),'header shows clean Play Hub logo without Beta badge or visible text');
 __ps5ReactDispatch('r1');frames();check(hasFocus('nav-search')&&!textExists('Buscar na sua coleção'),'R1 reaches the magnifier');
 __ps5ReactDispatch('l1');frames();check(hasFocus('nav-stats'),'L1 from magnifier goes back to journey');
 __ps5ReactDispatch('r1');frames();__ps5ReactDispatch('r1');frames();check(hasFocus('nav-search'),'R1 at the magnifier stays at the last item');
 __ps5ReactDispatch('right');frames();check(hasFocus('nav-search'),'Right at the magnifier stays at the last item');
 __ps5ReactDispatch('confirm');frames();check(textExists('Buscar na sua coleção'),'Cross opens the keyboard');
 __ps5ReactDispatch('r1');frames();check(textExists('Buscar na sua coleção'),'R1 keeps the search keyboard open');
 __ps5ReactDispatch('l1');frames();check(hasFocus('nav-stats')&&!textExists('Buscar na sua coleção'),'L1 returns from search to the previous tab');
 __ps5ReactDispatch('touchpad');frames();check(textExists('Configurações'),'touchpad opens settings');
 check(!__ps5ReactFocus('nav-profile')&&!__ps5ReactFocus('nav-settings'),'profile and touchpad hint not selectable');
 check(__qa.errors.length===0,'navigation has no exceptions');
}
if(__case==='feedback'){
 const frames=()=>{for(let i=0;i<20;i++){NativeUI.tick(16);__ps5ReactFrame(16);NativeUI.commit();}};
 check(__ps5ReactFocus('nav-games'),'games reachable');__ps5ReactDispatch('confirm');frames();
 check(__ps5ReactFocus('library-cover-0'),'first cover focusable');frames();__qa.pulses=0;
 const route=[['right',1],['right',2],['right',3],['down',7],['left',6],['left',5],['left',4],['up',0]];
 for(let i=0;i<route.length;i++){__ps5ReactDispatch(route[i][0]);frames();check(JSON.parse(__ps5ReactInspect()).some(n=>n.focusKey==='library-cover-'+route[i][1]&&n.focused),'direction reaches '+route[i][1]);check(__qa.pulses===i+1,'one haptic call for each real selection change');}
 __ps5ReactDispatch('down');frames();__ps5ReactDispatch('down');frames();check(JSON.parse(__ps5ReactInspect()).some(n=>n.focusKey==='library-cover-8'&&n.focused),'down advances to the next page');
 check(__ps5ReactFocus('library-cover-13'),'last cover reachable');frames();const before=__qa.pulses;
 __ps5ReactDispatch('down');frames();check(JSON.parse(__ps5ReactInspect()).some(n=>n.focusKey==='library-cover-13'&&n.focused),'bottom stays on cover');check(__qa.pulses===before,'blocked movement emits no pulse');
 __ps5ReactDispatch('up');frames();check(JSON.parse(__ps5ReactInspect()).some(n=>n.focusKey==='library-cover-9'&&n.focused),'up returns in list after bottom');
 for(let i=0;i<3;i++){__ps5ReactDispatch('up');frames();}
 const hasFocus=key=>JSON.parse(__ps5ReactInspect()).some(n=>n.focusKey===key&&n.focused);
 check(hasFocus('library-all'),'up from the first row reaches Todos');
 __ps5ReactDispatch('right');frames();check(hasFocus('library-platinum'),'right reaches Platinados');
 __ps5ReactDispatch('confirm');frames();check(textExists('1 jogos')&&hasFocus('library-platinum'),'platinum filter applies and keeps button focus');
 __ps5ReactDispatch('left');frames();__ps5ReactDispatch('confirm');frames();
 __ps5ReactDispatch('touchpad');frames();check(__ps5ReactFocus('settings-controller'),'controller panel reachable');frames();
 __ps5ReactDispatch('right');frames();check(hasFocus('settings-vibration'),'right selects vibration');
 __ps5ReactDispatch('confirm');frames();__ps5ReactDispatch('down');frames();__ps5ReactDispatch('confirm');frames();
 check(__qa.vibration===false&&__qa.padPrefs.light===false,'effects persist as disabled');
 check(__ps5ReactFocus('nav-games'),'games reachable after settings');__ps5ReactDispatch('confirm');frames();
 check(__ps5ReactFocus('library-cover-0'),'cover reachable with effects off');frames();
 const silent=__qa.pulses;
 __ps5ReactDispatch('right');frames();
 check(__qa.pulses===silent&&__qa.squareHaptics===false&&!__qa.lights.at(-1)?.enabled,'both effects stay disabled in library');
 __ps5ReactDispatch('touchpad');frames();check(__ps5ReactFocus('settings-controller'),'controller panel remains reachable');frames();
 __ps5ReactDispatch('right');frames();__ps5ReactDispatch('confirm');frames();__ps5ReactDispatch('down');frames();__ps5ReactDispatch('confirm');frames();
 check(__qa.vibration===true&&__qa.padPrefs.light===true,'both switches restore the original effects');
 check(__qa.errors.length===0,'feedback sequence has no exceptions');
}
if(__case==='gallery'){
 const frames=()=>{for(let i=0;i<40;i++){NativeUI.tick(16);__ps5ReactFrame(16);NativeUI.commit();}};
 const tiles=()=>JSON.parse(__ps5ReactInspect()).filter(n=>n.focusKey?.startsWith('memory-'));
 const hasFocus=id=>JSON.parse(__ps5ReactInspect()).some(n=>n.focusKey===id&&n.focused);
 check(__ps5ReactFocus('nav-gallery'),'gallery reachable');__ps5ReactDispatch('confirm');frames();
 check(textExists('Sua galeria')&&textExists('Fotos e clipes'),'album layout renders directly');
 check(textExists('Todos 14')&&textExists('Fotos 12')&&textExists('Vídeos 2'),'filter sub-tabs show atomic full-game counts (never partial slice)');
 check(textExists('Filtrar'),'footer shows Triangle filter hint');
 check(__ps5ReactFocus('gallery-album-PPSA00001'),'first album focusable');frames();
 check(tiles().length===9,'default 3x3 grid mounts 9 captures');
 __ps5ReactDispatch('down');frames();check(__ps5ReactFocus('gallery-album-PPSA00002'),'down selects next album');
 check(tiles().every(n=>n.focusKey.includes('PPSA00002')),'right panel follows selected game');
 __ps5ReactDispatch('r2');frames();check(__ps5ReactFocus('gallery-album-PPSA00003'),'R2 moves through albums from the list');
 check(__qa.requests===6,'only visited albums queried across their two metadata pages (never PPSA00004)');
 check(__ps5ReactFocus('gallery-album-PPSA00001'),'return to first album');frames();__ps5ReactDispatch('confirm');frames();
 check(hasFocus('gallery-album-PPSA00001'),'confirm stays on the album');
 __ps5ReactDispatch('right');frames();
 check(tiles().some(n=>n.focusKey==='memory-PPSA00001-one'&&n.focused),'Right enters first capture');
 __ps5ReactDispatch('up');frames();check(hasFocus('gallery-filter-all'),'up from top row reaches All filter pill');
 __ps5ReactDispatch('right');frames();check(hasFocus('gallery-filter-photo'),'right moves to Photos filter pill');
 __ps5ReactDispatch('confirm');frames();
 check(!tiles().some(n=>n.focusKey==='memory-PPSA00001-two'||n.focusKey==='memory-PPSA00001-next-1'),'Photos filter hides both video clips');
 __ps5ReactDispatch('triangle');frames();
 check(tiles().length===2&&tiles().some(n=>n.focusKey==='memory-PPSA00001-two')&&tiles().some(n=>n.focusKey==='memory-PPSA00001-next-1'),'Triangle cycles to Videos filter and shows both clips atomically');
 __ps5ReactDispatch('triangle');frames();
 check(tiles().length===9,'Triangle cycles back to All filter with full 3x3 grid');
 check(__ps5ReactFocus('memory-PPSA00001-one'),'refocus first capture after filter cycle');frames();
 __ps5ReactDispatch('right');frames();__ps5ReactDispatch('down');frames();__ps5ReactDispatch('down');frames();__ps5ReactDispatch('down');frames();
 check(tiles().some(n=>n.focusKey==='memory-PPSA00001-10'&&n.focused),'D-pad scrolls to the next row');
 check(!tiles().some(n=>n.focusKey==='memory-PPSA00001-one'),'old rows unmount rather than loading every capture');
 __ps5ReactDispatch('r2');frames();
 check(tiles().some(n=>n.focusKey==='memory-PPSA00001-next-1'&&n.focused),'R2 crosses into captures from the next metadata page');
 __ps5ReactDispatch('l2');frames();check(tiles().some(n=>n.focusKey==='memory-PPSA00001-4'&&n.focused),'L2 returns to previous capture row');
 __ps5ReactDispatch('confirm');frames();__ps5ReactDispatch('back');frames();check(textExists('Sua galeria'),'closing viewer returns to same gallery');
 __ps5ReactDispatch('back');frames();check(JSON.parse(__ps5ReactInspect()).some(n=>n.focusKey==='gallery-album-PPSA00001'&&n.focused),'circle from grid returns to albums');
 check(__qa.errors.length===0,'album gallery and cursor navigation have no errors');
}
if(__case==="gallery-filtered"){
 const frames=(n=12)=>{while(n--){NativeUI.tick(16);__ps5ReactFrame(16);NativeUI.commit();}};
 const key=a=>{__ps5ReactDispatch(a);frames();};
 const tiles=()=>JSON.parse(__ps5ReactInspect()).filter(n=>n.focusKey?.startsWith("memory-"));
 __ps5ReactFocus("nav-gallery");key("confirm");frames(20);
 __ps5ReactFocus("gallery-album-PPSA00001");key("right");key("up");key("right");key("confirm");frames(30);
 check(textExists("Todos 276")&&textExists("Fotos 237")&&textExists("Vídeos 39"),"sticky mixed counts");
 check(__qa.loaded===64&&tiles().length===9,"eight photos followed by a video-only page fill viewport and two rows");
 key("down");key("down");key("down");key("down");
 check(tiles().some(n=>n.focused&&n.focusKey==="memory-PPSA00001-48"),"advance beyond partial photo row");
 check(__qa.warm.size>0,"lookahead queued");
 key("back");key("down");
 check(![...__qa.warm].some(id=>id.startsWith("PPSA00001-")),"game switch cancels stale thumbnails");
}
if(__case==="gallery-astrobot"){
 const frames=(n=12)=>{while(n--){NativeUI.tick(16);__ps5ReactFrame(16);NativeUI.commit();}};
 const tiles=()=>JSON.parse(__ps5ReactInspect()).filter(n=>n.focusKey?.startsWith("memory-"));
 __ps5ReactFocus("nav-gallery");__ps5ReactDispatch("confirm");frames(20);
 check(textExists("Todos 43")&&textExists("Fotos 38")&&textExists("Vídeos 5"),"ASTRO BOT counts show 43/38/5");
 __ps5ReactDispatch("triangle");frames(20);
 __ps5ReactDispatch("triangle");frames(40);
 check(!textExists("Nenhum vídeo para este jogo."),"Videos filter never renders false empty state when count is 5");
 check(tiles().length===5&&tiles().every(n=>n.focusKey.includes(".MP4")),"Videos filter auto-fetches and displays all 5 videos from later pages");
 check(__qa.errors.length===0,"gallery-astrobot has zero UI errors");
}
if(__case==="gallery-large"){
 const frames=(n=8)=>{while(n--){NativeUI.tick(16);__ps5ReactFrame(16);NativeUI.commit();}};
 const key=a=>{__ps5ReactDispatch(a);frames();};
 const tile=i=>JSON.parse(__ps5ReactInspect()).some(n=>n.focused&&n.focusKey==="memory-PPSA00001-"+i);
 __ps5ReactFocus("nav-gallery");key("confirm");frames(20);
 __ps5ReactFocus("gallery-album-PPSA00001");key("right");key("right");
 for(let i=1;i<=17;i++){
  key("down");
  if(i===4)check(__qa.nextPage==="18","prefetch two rows from edge");
  if(i===6||i===12){check(tile(i*3-2),"focus stays pending");frames(165);}
  check(tile(i*3+1),"single Down to row "+i);
 }
 key("left");key("up");check(tile(48),"horizontal and upward scroll");
 key("back");key("down");
 check(JSON.parse(__ps5ReactInspect()).some(n=>n.focused&&n.focusKey==="gallery-album-PPSA00002"),"sidebar stays locked");
}
if(__case==='gallery-atomic'){
 const frames=(n=20)=>{for(let i=0;i<n;i++){NativeUI.tick(16);__ps5ReactFrame(16);NativeUI.commit();}};
 const tiles=()=>JSON.parse(__ps5ReactInspect()).filter(n=>n.focusKey?.startsWith('memory-'));
 check(__ps5ReactFocus('nav-gallery'),'gallery reachable');__ps5ReactDispatch('confirm');frames(10);
 // While PPSA00001 page 2 is still in flight, NEVER show the partial page-1 slice count (10 / 9 / 1).
 check(textExists('Todos 15')&&textExists('Fotos 13')&&textExists('Vídeos 2'),'complete counts before delayed continuation');
 check(!textExists('Todos 10')&&!textExists('Fotos 9'),'partial page-slice count is never displayed as total');
 __qa.releasePartial=true;frames(10);
 check(__qa.partialReturned&&textExists('Todos 15')&&textExists('Fotos 13')&&textExists('Vídeos 2'),'partial background index preserves page totals');
 // Switch to PPSA00002 while PPSA00001 page 2 is still delayed.
 check(__ps5ReactFocus('gallery-album-PPSA00001'),'sidebar focusable');
 __ps5ReactDispatch('down');frames(180);
 check(textExists('Todos 3')&&textExists('Fotos 2')&&textExists('Vídeos 1'),'active game displays its own exact atomic counts');
 check(tiles().length===3&&tiles().every(n=>n.focusKey.includes('PPSA00002')),'stale PPSA00001 response never bleeds into PPSA00002 grid');
 __ps5ReactDispatch('up');frames(10);
 __ps5ReactDispatch('triangle');frames(180);
 check(textExists('Todos 15')&&textExists('Fotos 13')&&textExists('Vídeos 2'),'totals survive switch, filter and incomplete continuation');
 check(__qa.errors.length===0,'gallery-atomic runs with zero errors');
}
if(__case==='gallery-empty'||__case==='catalog500'){
 const frames=()=>{for(let i=0;i<35;i++){NativeUI.tick(16);__ps5ReactFrame(16);NativeUI.commit();}};
 check(__ps5ReactFocus('nav-gallery'),'gallery reachable');__ps5ReactDispatch('confirm');frames();
 if(__case==='gallery-empty'){
  check(textExists('Nenhuma captura acessível para este jogo e perfil.'),'empty selected album has a useful state');
  check(__ps5ReactFocus('gallery-album-PPSA00001'),'empty album focusable');__ps5ReactDispatch('down');frames();
  check(__ps5ReactFocus('memory-PPSA00002-one'),'another album still exposes its captures');
  __ps5ReactDispatch('triangle');frames();__ps5ReactDispatch('triangle');frames();
  check(textExists('Todos 1')&&textExists('Fotos 1')&&textExists('Vídeos 0'),'zero video count remains visible');
  check(textExists('Nenhum vídeo para este jogo.'),'Videos filter shows clean empty state when game has only photos');
  __ps5ReactDispatch('triangle');frames();
 }else{
  const nodes=JSON.parse(__ps5ReactInspect());
  check(nodes.filter(n=>n.focusKey?.startsWith('gallery-album-')).length===4,'500-game collection only mounts four album covers');
  check(nodes.filter(n=>n.focusKey?.startsWith('memory-')).length<=6,'large collection does not mount every capture');
  check(__qa.requests===2,'large collection does not scan all game albums');
 }
 check(__qa.errors.length===0,'empty/large album gallery has no UI errors');
}
if(__case==='memory-diagnostics'){
 const frames=()=>{for(let i=0;i<35;i++){NativeUI.tick(16);__ps5ReactFrame(16);NativeUI.commit();}};
 __ps5ReactDispatch('touchpad');frames();check(__ps5ReactFocus('settings-diagnostics'),'diagnostic reachable');__ps5ReactDispatch('confirm');frames();
 check(textExists('CACHE_LIMIT:128 MiB  ORIGINAL_RESOLUTION:YES'),'diagnostic reports actual fallback cache limit');
 check(textExists('ARENA_USED:180.0 / 256.0 MiB'),'diagnostic distinguishes heap capacity, live use and peak');
 check(textExists('PIXELS_USED:99.0  PEAK:111.0 MiB'),'image use and image peak are explicit');
 check(__qa.errors.length===0,'memory diagnostic has no UI errors');
}
if(__case==='trophy-controls'){
 const frames=()=>{for(let i=0;i<20;i++){NativeUI.tick(16);__ps5ReactFrame(16);NativeUI.commit();}};
 const dispatch=action=>{__ps5ReactDispatch(action);frames();};
 const focused=key=>JSON.parse(__ps5ReactInspect()).some(n=>n.focusKey===key&&n.focused);
 check(__ps5ReactFocus('nav-trophies'),'trophies reachable');dispatch('confirm');
 check(focused('trophy-filter-Todas'),'start on Todas');
 dispatch('right');check(focused('trophy-filter-Conquistadas'),'D-pad moves on status row');dispatch('confirm');
 dispatch('down');check(focused('trophy-game-all'),'down moves to games');
 dispatch('up');check(focused('trophy-filter-Conquistadas'),'up returns to status');
 dispatch('left');dispatch('confirm');
 dispatch('r2');check(focused('trophy-filter-Todas'),'R2 preserves status-row focus');
 dispatch('l2');check(focused('trophy-filter-Todas'),'L2 can return to all outside the game row');
 dispatch('down');check(focused('trophy-game-all'),'start game row at all');
 const gameKey=i=>'trophy-game-PPSA000'+String(i).padStart(2,'0');
 for(let i=1;i<=14;i++){dispatch('right');check(focused(gameKey(i)),'D-pad crosses game window toward '+i);}
 dispatch('right');check(focused(gameKey(14)),'last game does not wrap to all');
 dispatch('confirm');dispatch('up');
 check(focused('trophy-filter-Todas'),'up returns to Todas from last game');
 dispatch('down');check(focused(gameKey(14)),'down restores the last focused game');
 for(let i=13;i>=1;i--){dispatch('left');check(focused(gameKey(i)),'D-pad crosses back toward '+i);}
 dispatch('left');check(focused('trophy-game-all'),'left can return to all');dispatch('confirm');
 dispatch('down');check(focused('trophy-card-PPSA00001-0'),'down reaches first trophy');
 dispatch('r2');check(focused('trophy-card-PPSA00001-6'),'R2 on trophy cards advances pages');
 dispatch('up');check(focused('trophy-game-all'),'up returns to games even on later pages');
 check(__qa.errors.length===0,'trophy controls have no exceptions');
}

if(__case==='search-keyboard'){
 const frames=()=>{for(let i=0;i<20;i++){NativeUI.tick(16);__ps5ReactFrame(16);NativeUI.commit();}};
 check(__ps5ReactFocus('nav-search'),'search reachable');__ps5ReactDispatch('confirm');frames();
 for(const key of ['search-key-0','search-key-1']){check(__ps5ReactFocus(key),'letter reachable');__ps5ReactDispatch('confirm');frames();}
 check(textExists('AB'),'on-screen keyboard enters text');
 __ps5ReactDispatch('square');frames();check(!textExists('AB'),'square deletes last letter');
 __ps5ReactDispatch('triangle');frames();check(textExists('A '),'triangle inserts space');
 __ps5ReactDispatch('l2');frames();check(textExists('Nome do jogo…'),'L2 clears query');
 check(__ps5ReactFocus('search-key-11'),'L reachable');__ps5ReactDispatch('confirm');frames();
 __ps5ReactDispatch('r2');frames();check(textExists('Sua biblioteca')&&!textExists('Buscar na sua coleção'),'R2 submits and closes keyboard');
 check(__ps5ReactFocus('library-clear-search'),'an active search provides a reset button');
 __ps5ReactDispatch('confirm');frames();check(!__ps5ReactFocus('library-clear-search')&&textExists('Local game 2'),'clearing restores the full library');
 check(__ps5ReactFocus('library-search'),'reopen search');__ps5ReactDispatch('confirm');frames();
 __ps5ReactDispatch('back');frames();check(!textExists('Buscar na sua coleção'),'circle cancels');
 check([5,6,7,8].every(id=>__qa.cues.includes(id)),'keyboard uses four distinct cues');
 check(__qa.errors.length===0,'keyboard has no native errors');
}
if(__case==='nav-sound'){
 const frames=()=>{for(let i=0;i<25;i++){NativeUI.tick(16);__ps5ReactFrame(16);NativeUI.commit();}};
 let entryTones=__qa.tones;
 check(__ps5ReactFocus('nav-trophies'),'trophies reachable');__ps5ReactDispatch('confirm');frames();
 check(__qa.tones-entryTones===1,'entering Conquistas plays exactly one sound');
 check(__ps5ReactFocus('trophy-filter-Todas'),'filter reachable');frames();let tones=__qa.tones;
 __ps5ReactDispatch('right');frames();check(__qa.tones>tones,'trophy direction produces sound');tones=__qa.tones;
 __ps5ReactDispatch('r2');frames();check(__qa.tones>tones,'game trigger produces sound without moving focus');
 check(__ps5ReactFocus('nav-gallery'),'gallery reachable');__ps5ReactDispatch('confirm');frames();
 check(__ps5ReactFocus('memory-PPSA00001-one'),'first gallery thumbnail reachable');frames();tones=__qa.tones;
 __ps5ReactDispatch('right');frames();check(__qa.tones>tones,'gallery direction produces sound');
 entryTones=__qa.tones;check(__ps5ReactFocus('nav-trophies'),'return to trophies');__ps5ReactDispatch('confirm');frames();
 check(__qa.tones-entryTones===1,'returning from gallery plays exactly one sound');
 check(__qa.pulses>0,'gallery and trophy navigation include gentle haptics');
 check(__ps5ReactFocus('nav-games'),'games reachable for header sound test');__ps5ReactDispatch('confirm');frames();
 entryTones=__qa.tones;__ps5ReactDispatch('r1');frames();check(__qa.tones-entryTones===1,'R1 from games to trophies emits one tone');
 __ps5ReactDispatch('r1');frames();entryTones=__qa.tones;__ps5ReactDispatch('l1');frames();check(__qa.tones-entryTones===1,'L1 from gallery to trophies emits one tone');
 check(__qa.errors.length===0,'navigation sound has no errors');
}
if(__case==='image-reuse'){
 const frames=(n=80)=>{for(let i=0;i<n;i++){NativeUI.tick(16);__ps5ReactFrame(16);NativeUI.commit();}};
 const initialReads=new Map(__qa.imageReads);
 for(const key of ['nav-games','nav-trophies','nav-gallery','nav-home']){
  check(__ps5ReactFocus(key),'cached screen reachable '+key);__ps5ReactDispatch('confirm');frames();
  check((__qa.activeArt.get('mediaThumb:PPSA00001-one')??0)>=1,'home preview stays referenced across tabs');
 }
 for(const [id,reads] of initialReads)if(id.startsWith('mediaThumb:')&&__qa.activeArt.get(id))check(__qa.imageReads.get(id)===reads,'pinned preview was never reread '+id);
 check(__ps5ReactFocus('nav-games'),'games reachable');__ps5ReactDispatch('confirm');frames();
 for(const cover of ['library-cover-0','library-cover-1','library-cover-0']){
  check(__ps5ReactFocus(cover),'game cover reachable '+cover);__ps5ReactDispatch('confirm');frames();
  check([...__qa.nodes.values()].some(n=>n.imageName?.startsWith('pc-background:')),'wallpaper visible');
  __ps5ReactDispatch('back');frames(20);
 }
 check(__qa.imageReads.get('background:PPSA00002')===1,'visited game wallpaper loaded only once');
 check(__qa.errors.length===0,'image return paths have no UI errors');
}

if(__case==='photo-controls'){
 const frames=()=>{for(let i=0;i<20;i++){NativeUI.tick(16);__ps5ReactFrame(16);NativeUI.commit();}};
 check(__ps5ReactFocus('nav-games'),'library reachable');__ps5ReactDispatch('confirm');frames();
 check(__ps5ReactFocus('library-cover-0'),'cover reachable');__ps5ReactDispatch('square');frames();
 check(__ps5ReactFocus('action-photo'),'photo action reachable');__ps5ReactDispatch('confirm');frames();
 check(textExists('MINHA JORNADA'),'light poster initially shown');
 __ps5ReactDispatch('confirm');frames();check(!textExists('Ajuste vendo o pôster no lugar'),'X does not enter editing');
 __ps5ReactDispatch('square');frames();check(textExists('EM JOGO'),'square switches to immersive poster');
 __ps5ReactDispatch('square');frames();
 check(textExists('MINHA JORNADA')&&[...__qa.nodes.values()].some(n=>n.imageName==='photo-editorial-fade'),'square switches to the editorial poster');
 __ps5ReactDispatch('square');frames();
 check(textExists('MINHA JORNADA')&&![...__qa.nodes.values()].some(n=>n.imageName==='photo-editorial-fade'),'square cycles back to the original light poster');
 __ps5ReactDispatch('triangle');frames();
 check(JSON.parse(__ps5ReactInspect()).some(n=>n.focusKey==='photo-edit'&&n.focused),'triangle enters a controller-focused crop editor');
 function editImage(){return [...__qa.nodes.entries()].find(([id,n])=>n.imageName==='pc-background:PPSA00001'&&[...__qa.children.entries()].some(([parent,children])=>children.has(id)&&__qa.nodes.get(parent)?.width===1600))?.[1];}
 const first=editImage();check(!!first,'expanded editor image is present');const left=first?.left,width=first?.width;
 const posterImage=()=>[...__qa.nodes.entries()].find(([id,n])=>n.imageName==='pc-background:PPSA00001'&&[...__qa.children.entries()].some(([parent,children])=>children.has(id)&&__qa.nodes.get(parent)?.width===450))?.[1];
 check(textExists('MINHA JORNADA')&&textExists('Local game 1'),'poster information remains visible during adjustment');
 check(first?.width===posterImage()?.width&&first?.height===posterImage()?.height&&first?.left===575+posterImage()?.left&&first?.top===50+posterImage()?.top,'outside dimmed image is exactly aligned with the unchanged poster');
 __ps5ReactDispatch('confirm');frames();check(textExists('Ajuste vendo o pôster no lugar'),'X does not commit editing');
 __ps5ReactDispatch('right');frames();check(editImage()?.left>left,'D-pad shifts the image within the crop');
 __ps5ReactDispatch('r2');frames();check(editImage()?.width>width,'R2 zooms in');
 for(let i=0;i<30;i++){__ps5ReactDispatch('r2');frames();}
 check(textExists('Zoom 200% · 100–200%'),'zoom-in stops at 200 percent');
 for(let i=0;i<40;i++){__ps5ReactDispatch('l2');frames();}
 check(textExists('Zoom 100% · 100–200%'),'zoom-out stops at minimum fill');
 __ps5ReactDispatch('triangle');frames();check(textExists('MINHA JORNADA')&&!textExists('Ajuste vendo o pôster no lugar'),'triangle fixes the crop and returns to poster');
 __ps5ReactDispatch('triangle');frames();const saved=editImage()?.left;
 __ps5ReactDispatch('left');frames();__ps5ReactDispatch('back');frames();
 check(textExists('MINHA JORNADA'),'circle cancels editing without closing photo mode');
 __ps5ReactDispatch('triangle');frames();check(editImage()?.left===saved,'cancel restores the last committed crop');
 __ps5ReactDispatch('triangle');frames();__ps5ReactDispatch('back');frames();
 check(textExists('Sua biblioteca')&&!textExists('Modo foto'),'circle returns to library outside editor');
 check(__qa.errors.length===0,'photo controls have no native errors');
}
if(__case==='photo-shortcut'){
 const frames=()=>{for(let i=0;i<20;i++){NativeUI.tick(16);__ps5ReactFrame(16);NativeUI.commit();}};
 check(__ps5ReactFocus('nav-games'),'library reachable');__ps5ReactDispatch('confirm');frames();
 check(__ps5ReactFocus('library-cover-0'),'cover focused');frames();check(__qa.squareEnabled===true,'gesture enabled only on library cover');
 __ps5ReactDispatch('square-progress-0');frames();__ps5ReactDispatch('square-progress-50');frames();
 check(!textExists('Ações do jogo')&&!textExists('Modo foto'),'holding does not open actions prematurely');
 check((__qa.activeArt.get('background:PPSA00001')??0)>1,'square hold requests the selected wallpaper before opening photo mode');
 const tones=__qa.tones,pulses=__qa.pulses;
 __ps5ReactDispatch('square-cancel');__ps5ReactDispatch('square-hold');frames();
 check(textExists('Modo foto')&&textExists('MINHA JORNADA'),'long press opens photo directly');
 check(__qa.tones===tones+1&&__qa.pulses===pulses+1,'one completion tone and small pulse');
 check(__qa.photoSounds===1,'photo uses its dedicated bubble sound');
 check(__qa.squareEnabled===false,'photo model square keeps its normal immediate action');
 __ps5ReactDispatch('back');frames();
 __ps5ReactDispatch('square-progress-0');frames();__ps5ReactDispatch('square-cancel');__ps5ReactDispatch('square');frames();
 check(textExists('Ações do jogo')&&!textExists('MINHA JORNADA'),'released short press opens only actions');
 check(__qa.errors.length===0,'photo shortcut has no UI errors');
}
if(__case==='photo-memory'){
 const frames=()=>{for(let i=0;i<25;i++){NativeUI.tick(16);__ps5ReactFrame(16);NativeUI.commit();}};
 check(__ps5ReactFocus('nav-games'),'library reachable');__ps5ReactDispatch('confirm');frames();
 const coverRefs=()=>[...__qa.activeArt].filter(([id,refs])=>id.startsWith('cover:')&&refs>0).length;
 check(coverRefs()>=12,'visible library holds twelve cover leases');
 check(__ps5ReactFocus('library-cover-1'),'second game reachable');__ps5ReactDispatch('square');frames();
 check(__ps5ReactFocus('action-photo'),'photo action reachable');__ps5ReactDispatch('confirm');frames();
 check(coverRefs()>=8&&coverRefs()<14,'photo keeps the bounded opening covers resident');
 check(__qa.activeArt.get('background:PPSA00002')===1,'photo wallpaper has a live lease');
 check([...__qa.nodes.values()].some(n=>n.imageName==='pc-background:PPSA00002'),'original wallpaper is displayed');
 __ps5ReactDispatch('triangle');frames();check(textExists('Ajuste vendo o pôster no lugar'),'photo editor remains active outside disabled library artwork context');
 __ps5ReactDispatch('triangle');frames();__ps5ReactDispatch('back');frames();
 check(coverRefs()>=12,'return restores visible library references');
 check(__qa.errors.length===0,'photo memory ownership has no UI errors');
}
if(__case==='photo-pending'){
 const frames=()=>{for(let i=0;i<25;i++){NativeUI.tick(16);__ps5ReactFrame(16);NativeUI.commit();}};
 check(__ps5ReactFocus('nav-games'),'library reachable');__ps5ReactDispatch('confirm');frames();
 check(__ps5ReactFocus('library-cover-1'),'second game focused');__ps5ReactDispatch('square');frames();
 check(__ps5ReactFocus('action-photo'),'photo action reachable');__ps5ReactDispatch('confirm');frames();
 const poster=()=>[...__qa.nodes.entries()].find(([id,n])=>n.imageName==='pc-cover:PPSA00002'&&[...__qa.children.entries()].some(([parent,children])=>children.has(id)&&__qa.nodes.get(parent)?.width===450));
 check(!poster(),'cover is never shown while wallpaper is pending');
 check(textExists('Preparando papel de parede…'),'wallpaper loading state appears outside the poster');
 __ps5ReactDispatch('triangle');frames();check(!textExists('Ajuste vendo o pôster no lugar'),'do not commit framing against a temporary image');
 __qa.wallpaperResolved=true;frames();
 check(!!poster(),'cover appears only after wallpaper lookup reports unavailable');
 check(textExists('Compartilhe no X com #playhub'),'sharing hint appears in photo mode');
 __ps5ReactDispatch('back');frames();check(textExists('Sua biblioteca'),'photo mode returns to the library');
 for(const game of [0,1]){
  check(__ps5ReactFocus('library-cover-'+game),'game reachable on revisit');
  __ps5ReactDispatch('square');frames();
  check(__ps5ReactFocus('action-photo'),'photo action reachable on revisit');
  __ps5ReactDispatch('confirm');
  for(let i=0;i<25;i++){
   NativeUI.tick(16);__ps5ReactFrame(16);NativeUI.commit();
   check(!textExists('Preparando papel de parede…'),'settled wallpaper lookup stays settled on revisit');
  }
  __ps5ReactDispatch('back');frames();
 }
 check(__qa.errors.length===0,'pending-wallpaper fallback has no UI errors');
}
if(__case==="gallery-window"){
 const frames=n=>{for(let i=0;i<n;i++){NativeUI.tick(16);__ps5ReactFrame(16);NativeUI.commit();}};
 const hasFocus=id=>JSON.parse(__ps5ReactInspect()).some(n=>n.focused&&n.focusKey===id);
 check(__ps5ReactFocus('nav-gallery'),'gallery reachable');__ps5ReactDispatch('confirm');frames(10);
 check(__ps5ReactFocus('gallery-album-PPSA00001'),'first game reachable');
 __ps5ReactDispatch('up');frames(2);check(hasFocus('gallery-album-PPSA00001'),'Up clamps to first game');
 const returns=__qa.mediaReturned;
 for(let i=2;i<=9;i++){__ps5ReactDispatch('down');frames(2);check(hasFocus('gallery-album-PPSA0000'+i),'gallery immediately selects game '+i);}
 check(__qa.mediaReturned===returns,'focus moved before the delayed thumbnails arrived');
 __ps5ReactDispatch('down');frames(350);
 check(__qa.mediaReturned>returns&&hasFocus('gallery-album-PPSA00009'),'Down clamps while delayed media arrives');
 __ps5ReactFocus('gallery-filter-all');frames(2);
 check(hasFocus('gallery-album-PPSA00009'),'stray filter focus returns to the sidebar');
 __ps5ReactFocus('memory-PPSA00009-one');frames(2);
 check(hasFocus('gallery-album-PPSA00009'),'stray tile focus returns to the sidebar');
 __ps5ReactDispatch('right');frames(2);check(hasFocus('memory-PPSA00009-one'),'Right unlocks grid');
 __ps5ReactDispatch('left');frames(2);
 __ps5ReactDispatch('up');frames(2);check(hasFocus('gallery-album-PPSA00008'),'reverse to the previous album immediately');
 check(__qa.errors.length===0,'moving with media pending has no runtime errors');
}
if(__case==="trophy-detail"){
 const frames=()=>{for(let i=0;i<25;i++){NativeUI.tick(16);__ps5ReactFrame(16);NativeUI.commit();}};
 const hasFocus=(id)=>JSON.parse(__ps5ReactInspect()).some(n=>n.focused&&n.focusKey===id);
 check(__ps5ReactFocus('nav-trophies'),'trophy screen reachable');__ps5ReactDispatch('confirm');frames();
 check(__ps5ReactFocus('trophy-card-PPSA00001-0001'),'linked trophy reachable');__ps5ReactDispatch('confirm');frames();
 check(__ps5ReactFocus('trophy-media-next'),'first row has next');__ps5ReactDispatch('confirm');frames();
 check(hasFocus('memory-PPSA00001-linked-4'),'second row focuses first capture');
 check(__ps5ReactFocus('trophy-media-next'),'second row has next cursor');__ps5ReactDispatch('confirm');frames();
 check(hasFocus('memory-PPSA00001-linked-next-0'),'second native page focuses first capture');
 const requests=__qa.requests;
 __ps5ReactDispatch('confirm');frames();
 __ps5ReactDispatch('square');frames();check(textExists('Linked capture 0'),'viewer opens');
 __ps5ReactDispatch('back');frames();
 check(hasFocus('memory-PPSA00001-linked-next-0')&&__qa.requests===requests,'viewer returns to the same cursor and capture without a new request');
 check(__ps5ReactFocus('trophy-media-previous'),'previous native page available');__ps5ReactDispatch('confirm');frames();
 check(hasFocus('memory-PPSA00001-linked-4'),'previous cursor restores its last row');
 check(__qa.errors.length===0,'trophy detail has no runtime errors');
}
if(__case==="search-keyboard"){
 const frames=()=>{for(let i=0;i<25;i++){NativeUI.tick(16);__ps5ReactFrame(16);NativeUI.commit();}};
 const hasFocus=(id)=>JSON.parse(__ps5ReactInspect()).some(n=>n.focused&&n.focusKey===id);
 const blue=0x0864F7;
 check(__ps5ReactFocus('nav-home'),'home navigation reachable');frames();
 const homeTab=JSON.parse(__ps5ReactInspect()).find(n=>n.focusKey==='nav-home'&&n.focused);
 check(homeTab&&__renderedPixel(homeTab.x+Math.floor(homeTab.width/2),homeTab.y+50)===blue,'the native underline is painted under the focused tab');
 check(__ps5ReactFocus('nav-search'),'search remains reachable');__ps5ReactDispatch('confirm');frames();
 const before=__qa.animations.length;
 check(hasFocus('search-key-27'),'numeric row starts with 1');
 check(__renderedPixel(313,339)===blue&&__renderedPixel(345,339)===blue,'the native plate covers the focused number');
 __ps5ReactDispatch('right');frames();check(hasFocus('search-key-28'),'right selects 2');
 check(__renderedPixel(387,339)===blue&&__renderedPixel(313,339)!==blue,'the plate moves to the next key and clears the old one');
 __ps5ReactDispatch('down');frames();check(hasFocus('search-key-22'),'down selects W');
 check(__qa.animations.length===before,'keyboard highlight snaps deterministically without tween lag');
 check(__ps5ReactFocus('search-key-space'),'space key reachable');frames();
 check(__renderedPixel(350,622)===blue&&__renderedPixel(980,622)===blue,'the plate reaches both ends of the native spacebar');
}
if(__case==="update-ui"){
 const tickMs=ms=>{const steps=Math.ceil(ms/16);for(let i=0;i<steps;i++){NativeUI.tick(16);__ps5ReactFrame(16);NativeUI.commit();}};
 tickMs(4200);
 check(__qa.updateCalls===0,'startup never polls updater bridge');
 check(!textExists('Atualização disponível')&&!textExists('Nova versão')&&!textExists('v0.3.49'),'stale v0.3.49 update popup and badge never appear');
 __ps5ReactDispatch('touchpad');tickMs(320);
 check(!__ps5ReactFocus('settings-update')&&!textExists('Atualização')&&!textExists('Nova versão')&&!textExists('v0.3.49'),'settings Updates tab is completely removed');
 for(const id of ['settings-language','settings-web','settings-controller','settings-interface','settings-layout','settings-hidden','settings-github','settings-diagnostics']){
  check(__ps5ReactFocus(id),'settings tab reachable without Updates: '+id);
 }
 tickMs(320);
 check(textExists('Made with ❤ by flamer')&&textExists('github.com/flamer-xo/PlayHub-PS5'),'GitHub tab and flamer byline stay intact');
 check([...__qa.nodes.values()].some(n=>/^v0\.1$/.test(n.text??'')),'settings version stays v0.1');
 check(__qa.updateCalls===0&&__qa.updateExited===false,'Play Hub stays offline and never invokes updater');
 if(__qa.errors.length>0)console.log('UPDATE_UI_ERRORS',JSON.stringify(__qa.errors));
 check(__qa.errors.length===0,'offline settings flow has no runtime errors');
}
if(__case==="gallery-polish"){
 const frames=(n=25)=>{for(let i=0;i<n;i++){NativeUI.tick(16);__ps5ReactFrame(16);NativeUI.commit();}};
 const press=a=>{__ps5ReactDispatch(a);frames();};
 const focus=k=>{check(__ps5ReactFocus(k),"focus "+k);frames();};
 const inspect=()=>JSON.parse(__ps5ReactInspect());
 check(__qa.warmed?.length===games.length,"prewarm entire library after Home");
 focus("nav-gallery");press("confirm");
 check(textExists("Scroll")&&!textExists("Rolar"),"English scroll footer");
 check(textExists("0:29")&&!textExists("Game clip")&&!textExists("Screenshot"),"duration, no captions");
 const pills=inspect().filter(n=>n.focusKey?.startsWith("gallery-filter-"));
 check(pills.length===3&&pills.every(n=>n.x>=900&&n.x+n.width<=1520),"header pills stay in TV safe area");
 check(inspect().filter(n=>n.focusKey?.startsWith("memory-")).every(n=>n.width===336&&n.height===189),"default 3x3 exact 16:9 grid");
 // Strict sidebar vs grid D-pad isolation: Down inside grid NEVER switches games.
 focus("gallery-album-PPSA00001");press("right");
 check(inspect().some(n=>n.focused&&n.focusKey?.startsWith("memory-PPSA00001-")),"Right enters current game grid");
 press("down");press("down");press("down");
 check(inspect().some(n=>n.focused&&n.focusKey?.startsWith("memory-PPSA00001-")),"Down in grid stays locked to PPSA00001 (never switches games)");
 press("back");
 check(inspect().some(n=>n.focused&&n.focusKey==="gallery-album-PPSA00001"),"Back returns cleanly to sidebar on same game");
 // Smart filter reset + zero post-boot tween/ambient animations.
 press("triangle");press("triangle");
 check(inspect().filter(n=>n.focusKey?.startsWith("memory-")).length===2,"videos filter active");
 press("down");
 check(inspect().some(n=>n.focusKey==="memory-PPSA00002-1.png"),"photo-only album resets videos filter");
 check(__qa.transitions.length===0&&!__qa.animations.some(a=>a.duration===250),"zero post-boot fade transitions and zero ambient wash");
 // Speculative 4K pre-decode + neighbor lookahead + safe-area lightbox HUD.
 focus("gallery-album-PPSA00001");press("right");
 focus("memory-PPSA00001-1.png");frames(10);
 check(__qa.prefetchedPhotos.includes("PPSA00001-1.png"),"speculative 4K pre-decode on grid focus");
 __qa.prefetchedThumbs=[];
 __qa.delayedPhoto="PPSA00001-1.png";
 press("confirm");
 check(!__qa.photo&&![...__qa.nodes.values()].some(n=>n.imageName==="pc-thumb-PPSA00001-1.png"&&n.width===1600),"no stretched thumbnail while waiting for 4K");
 __qa.completedPhoto=__qa.delayedPhoto;__qa.delayedPhoto="";frames(6);
 check(__qa.photo===__qa.completedPhoto,"resolved 4K is presented directly");
 __qa.completedPhoto="";
 check(__qa.livePhotos.size===1&&!__qa.hud&&!textExists("Slideshow"),"photo opens directly edge-to-edge with HUD OFF");
 check(__qa.prefetchedPhotos.includes("PPSA00001-2.png"),"256 MiB arena warms the next original");
 // L1/R1 full-screen switching without backing out keeps HUD OFF.
 press("r1");check(__qa.photo==="PPSA00001-2.png"&&!__qa.hud&&!textExists("Slideshow"),"R1 advances straight to next item with HUD OFF");
 press("l1");check(__qa.photo==="PPSA00001-1.png"&&!__qa.hud&&!textExists("Slideshow"),"L1 returns straight to previous item with HUD OFF");
 press("square");check(__qa.hud&&textExists("Slideshow")&&[...__qa.nodes.values()].some(n=>n.text?.includes("3840 × 2160")),"Square toggles HUD ON with resolution and controls");
 press("square");check(!__qa.hud&&!textExists("Slideshow"),"Square toggles HUD back OFF");
 press("triangle");frames(320);
 check(__qa.photo==="PPSA00001-2.png"&&__qa.transitions.length===0&&__qa.livePhotos.size===1,"5s photo-only slideshow with zero cross-fade");
 press("back");frames(40);
 check(__qa.dismissed&&!__qa.photo&&!__qa.livePhotos.size,"circle clears slideshow and photo");
 // Both WebM and MP4 auto-play natively with HUD OFF by default, controls & cleanup.
 focus("memory-PPSA00001-3.webm");press("confirm");check(!__qa.hud,"WebM opens with HUD OFF");press("confirm");press("confirm");press("left");press("right");press("square");check(__qa.hud,"Square toggles video HUD ON");press("back");
 check(__qa.videos.includes("PPSA00001-3.webm")&&__qa.commands.join(",")==="pause,resume,rewind,forward,stop","WebM native controls and cleanup");
 __qa.commands=[];
 focus("memory-PPSA00001-3.mp4");press("confirm");check(!__qa.hud,"MP4 opens with HUD OFF");press("confirm");press("confirm");press("left");press("right");press("square");press("back");
 check(__qa.videos.includes("PPSA00001-3.mp4")&&__qa.commands.join(",")==="pause,resume,rewind,forward,stop","MP4 native controls and cleanup");
 // Verify instant coalesced +/-10s seek UI updates and zero snap-back on stale seeking progress.
 __qa.progress={positionMs:5000,durationMs:45000,paused:false,playing:true,seeking:true};
 focus("memory-PPSA00001-3.mp4");press("confirm");press("square");frames(12);
 check(textExists("0:05 / 0:45"),"initial MP4 timestamp renders on HUD");
 press("right");check(textExists("0:15 / 0:45"),"single +10s seek updates timestamp immediately");
 press("right");press("right");check(textExists("0:35 / 0:45"),"rapid +10s x3 coalesces to +30s");
 press("right");check(textExists("0:45 / 0:45"),"+10s seek clamps to clip duration");
 press("left");check(textExists("0:35 / 0:45"),"-10s seek updates immediately from coalesced target");
 frames(20);
 check(textExists("0:35 / 0:45"),"stale pre-seek progress while seeking never snaps back");
 __qa.progress={positionMs:35000,durationMs:45000,paused:false,playing:true,seeking:false};
 frames(20);
 check(textExists("0:35 / 0:45"),"hands back cleanly once seeking completes");
 __qa.progress={positionMs:36000,durationMs:45000,paused:false,playing:true,seeking:false};
 frames(20);
 check(textExists("0:36 / 0:45"),"live clock advances after seek settles");
 __qa.progress=null;
 press("back");
 check(!__qa.errors.length,"polished gallery runs without errors");
}
if(layoutStress){
 const frames=(n=8)=>{for(let i=0;i<n;i++){NativeUI.tick(16);__ps5ReactFrame(16);NativeUI.commit();}};
 const press=a=>{__ps5ReactDispatch(a);frames();};
 const focus=k=>{check(__ps5ReactFocus(k),"focus "+k);frames(3);};
 const inspect=()=>JSON.parse(__ps5ReactInspect());
 const layouts=["classic_grid","ps5_horizon","steam_poster","xbox_bento","switch_rail","cinematic_wide","cover_flow","art_wall","split_hero","monolith_cases","compact_vault"];
 for(const layout of layouts){
  if(layout!=="classic_grid"){
   press("touchpad");focus("settings-layout");focus("settings-library-layout-next");press("confirm");
   press("back");
  }
  check(__qa.layout===layout,"stored layout "+layout);
  focus("nav-games");press("confirm");
  for(const filter of ["ps5","ps4","platinum","in_progress","all"]){
   focus("library-"+filter);press("confirm");
   const cards=inspect().filter(n=>n.focusKey?.startsWith("library-cover-"));
   if(filter==="all")check(!!cards.length===!!count,"catalog retained "+layout);
   check(cards.length<=18&&cards.every(n=>Number.isFinite(n.x)&&Number.isFinite(n.y)&&Number(n.focusKey.slice(14))<count),"finite window "+layout);
   if(cards.length){focus(cards[0].focusKey);press("right");press("down");press("r2");press("l2");}
  }
  check(!__qa.errors.length&&!textExists("Código: UI:RENDER"),"no boundary "+layout);
 }
 if(count){
  focus("nav-gallery");press("confirm");frames(30);
  const card="memory-PPSA00001-3.webm";
  check(__qa.thumbs.has("PPSA00001-3.webm")&&__qa.thumbs.has("PPSA00001-1.png"),"visible thumbnails loaded");
  focus("gallery-album-PPSA00001");press("right");
  focus(card);press("confirm");check(__qa.videos.includes("PPSA00001-3.webm")&&!__qa.hud,"clip playing");
  press("back");frames(20);
  check(__qa.dismissed&&inspect().some(n=>n.focused&&n.focusKey===card),"return to exact Gallery card");
  focus("nav-games");press("confirm");
  check(inspect().some(n=>n.focusKey?.startsWith("library-cover-")),"games still loaded");
 }
 check(!__qa.errors.length,"clean layout cycle");
}
console.log(JSON.stringify({ test: __case, passed: __runtime_failed === 0, dateParse: typeof Date.parse, memoryLimitMiB: 24, metadataPages: __qa.requests, splashRemoved: !textExists("Cada jogo, uma história.") }));
