// Run against the actual packaged entry. All servers and data are PC-local fixtures.
const assert=require('node:assert/strict');
const {createServer}=require('node:http');
const {readFile,readdir,mkdir}=require('node:fs/promises');
const {resolve}=require('node:path');
const {chromium}=require(process.env.TROFY_PLAYWRIGHT_MODULE||'playwright');
const delay=ms=>new Promise(done=>setTimeout(done,ms));
(async()=>{
 const root=resolve(process.env.TROFY_WEB_TEST_BUILD||'output/browser-web45');
 const assets=new Set(await readdir(root+'/assets'));
 const png=Buffer.from('iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfFcSJAAAADUlEQVQIHWP4z8DwHwAFgAI/ScLttAAAAABJRU5ErkJggg==','base64');
 const clip=await readFile('web/lab/trofy-web/mare-lunar-demo.mp4');
 const raw=Buffer.from('SYNTHETIC ORIGINAL JXR');
 const server=createServer(async(req,res)=>{try{
  const url=new URL(req.url,'http://127.0.0.1');
  const path=url.pathname;
  res.setHeader('Content-Security-Policy',"default-src 'self'; img-src 'self' data:; frame-ancestors 'none'; base-uri 'none'; form-action 'self'");
  if(path==='/fixture.png'||path.startsWith('/api/cover/')){res.setHeader('Content-Type','image/png');res.end(png);return;}
  if(path.startsWith('/api/download/')){const video=path.endsWith('c'.repeat(32));res.writeHead(200,{'Content-Type':video?'video/mp4':'application/octet-stream','Content-Disposition':'attachment; filename="'+(video?'clip.mp4':'capture.jxr')+'"'});res.end(video?clip:raw);return;}
  if(path==='/fixture.mp4'){
   const range=/bytes=(\d+)-(\d*)/.exec(req.headers.range||'');
   const start=range?Number(range[1]):0,end=range&&range[2]?Math.min(Number(range[2]),clip.length-1):clip.length-1;
   res.writeHead(range?206:200,{'Content-Type':'video/mp4','Accept-Ranges':'bytes','Content-Length':end-start+1,...(range?{'Content-Range':`bytes ${start}-${end}/${clip.length}`}:{})});
   res.end(clip.subarray(start,end+1));return;
  }
  const file=path==='/'?root+'/web/lab/trofy-web-paired.html':path.startsWith('/assets/')&&assets.has(path.slice(8))?root+path:null;
  if(!file){res.writeHead(404).end();return;}
  res.setHeader('Content-Type',({html:'text/html',js:'text/javascript',css:'text/css',png:'image/png',ttf:'font/ttf'})[file.split('.').pop()]);res.end(await readFile(file));
 }catch{res.writeHead(500).end();}});
 await new Promise(done=>server.listen(0,'127.0.0.1',done));
 const base='http://127.0.0.1:'+server.address().port;
 const browser=await chromium.launch({executablePath:process.env.TROFY_CHROMIUM||undefined});
 await mkdir('output/web44-tests',{recursive:true});
 try{
  const page=await browser.newPage({viewport:{width:390,height:844}});page.setDefaultTimeout(7000);
  const errors=[];page.on('pageerror',error=>errors.push(error.message));
  let navigations=0;page.on('framenavigated',frame=>{if(frame===page.mainFrame())navigations++;});
  await page.addInitScript(()=>{
   window.pinFlashes=0;
   new MutationObserver(()=>{if(document.querySelector('input[name=pin]'))window.pinFlashes++;}).observe(document,{childList:true,subtree:true});
  });
  const photo={id:'a'.repeat(32),gameId:'PPSA00001',kind:'photo',title:'Screenshot',date:'2026-11-18',preview:'/fixture.png',source:'/api/media/'+'a'.repeat(32),fileName:'capture.jxr',trophyIds:['t1']};
  const video={...photo,id:'c'.repeat(32),kind:'video',title:'Game clip',source:'/fixture.mp4',fileName:'clip.mp4'};
  const games=Array.from({length:85},(_,index)=>({id:'PPSA'+String(index+1).padStart(5,'0'),title:'Synthetic game '+String(index+1).padStart(2,'0'),art:index<2?'/api/cover/PPSA0000'+(index+1):'/fixture.png',hours:2.3,earned:1,total:2,platform:'PS5'}));
  const trophies=games.map((game,index)=>({id:'t'+(index+1),gameId:game.id,title:'Trophy '+(index+1),tier:'gold',earned:true,stateKnown:true,earnedAt:'2026-11-18T12:30:00Z',description:'Synthetic trophy description',icon:'/fixture.png'}));
  const catalog={games,trophies,captures:[photo,video]};
  let status=200,firstDelay=180,requests=0,albumRequests=0,holdLast=false,releaseLast;
  const coverRequests=[];
  await page.route('**/api/cover/**',async route=>{
   const url=new URL(route.request().url());coverRequests.push(url.pathname+url.search);
   if(url.pathname.endsWith('PPSA00002')&&!url.search){await route.fulfill({status:503});return;}
   await route.continue();
  });
  await page.route('**/api/catalog',async route=>{
   requests++;if(firstDelay){const ms=firstDelay;firstDelay=0;await delay(ms);}
   if(status!==200){await route.fulfill({status});return;}
   await route.fulfill({json:catalog});
  });
  await page.route('**/api/pair',route=>route.fulfill({status:204}));
  let ticketRequests=0;
  await page.route('**/api/download-ticket/**',route=>{ticketRequests++;return route.fulfill({status:500});});
  await page.route('**/api/game-media/**',async route=>{
   albumRequests++;const url=new URL(route.request().url());
   if(url.pathname.endsWith('PPSA00002')){await route.fulfill({status:503});return;}
   if(url.searchParams.has('after')){
    if(holdLast)await new Promise(done=>{releaseLast=done;});
    await route.fulfill({json:{captures:[],next:''}});return;
   }
   await route.fulfill({json:{captures:[photo,video],next:'next-page'}});
  });
  await page.clock.install();
  await page.goto(base+'/#biblioteca');await page.locator('.library-grid').waitFor();
  assert.equal(await page.evaluate(()=>window.pinFlashes),0,'valid bootstrap must not flash PIN');
  assert.equal(await page.locator('.game-card').count(),85);
  assert.equal(coverRequests[0],'/api/cover/PPSA00001','first cover requested during bootstrap');
  await page.clock.runFor(1400);
  await page.waitForFunction(()=>document.querySelector('.game-card:nth-child(2) img').naturalWidth>0);
  assert.ok(coverRequests.includes('/api/cover/PPSA00002?image_retry=1'));
  await page.getByRole('searchbox').fill('Synthetic');
  await page.locator('.game-card').nth(20).scrollIntoViewIfNeeded();
  const position=()=>page.evaluate(()=>{const main=document.querySelector('main');return getComputedStyle(main).overflowY==='auto'?main.scrollTop:document.scrollingElement.scrollTop;});
  const top=await position();assert.ok(top>500);
  status=503;await page.clock.fastForward(180_000);
  assert.equal(requests,1,'no background catalog requests while browsing');
  assert.ok(Math.abs(await position()-top)<3,'time passing preserves scroll');
  await page.locator('.game-card').nth(20).click();
  await page.locator('dialog[open]').waitFor();
  await page.locator('dialog').evaluate(node=>window.savedDialog=node);
  status=401;await page.evaluate(()=>window.dispatchEvent(new Event('online')));
  await page.clock.fastForward(180_000);
  assert.equal(requests,1,'network events must not reload the collection');
  assert.equal(await page.locator('dialog').evaluate(node=>node===window.savedDialog),true);
  assert.equal(await page.locator('input[name=pin]').count(),0);
  status=200;
  assert.equal(await page.locator('input[type=search]').inputValue(),'Synthetic');
  await page.locator('dialog .close').click();
  await page.evaluate(()=>location.hash='galeria');
  await page.locator('.capture-card').filter({hasText:'Screenshot'}).last().click();
  const beforeDownload=navigations;
  const downloadPromise=page.waitForEvent('download');await page.getByRole('link',{name:'Download photo',exact:true}).click();
  const download=await downloadPromise;
  assert.equal(download.suggestedFilename(),'capture.jxr');
  await download.saveAs('output/web44-tests/capture.jxr');assert.deepEqual(await readFile('output/web44-tests/capture.jxr'),raw);
  assert.equal(navigations,beforeDownload);assert.equal(await page.locator('dialog[open]').count(),1);
  assert.equal(ticketRequests,0);assert.equal(await page.locator('iframe').count(),0);
  await page.locator('dialog .close').click();
  await page.locator('.capture-card').filter({hasText:'Game clip'}).last().click();
  const clipDownload=page.waitForEvent('download');await page.getByRole('link',{name:'Download clip',exact:true}).click();
  const downloadedClip=await clipDownload;assert.equal(downloadedClip.suggestedFilename(),'clip.mp4');
  await downloadedClip.saveAs('output/web44-tests/clip.mp4');assert.deepEqual(await readFile('output/web44-tests/clip.mp4'),clip);
  await page.locator('dialog video').evaluate(video=>{window.savedPlayer=video;Object.defineProperty(video,'error',{configurable:true,value:{code:3}});video.dispatchEvent(new Event('error'));});
  await page.locator('.playback-error').waitFor();assert.match(await page.locator('.playback-error').innerText(),/MEDIA_3/);
  await page.getByRole('button',{name:'Retry playback',exact:true}).click();
  assert.equal(await page.locator('dialog video').evaluate(video=>video!==window.savedPlayer),true);
  assert.equal(await page.evaluate(()=>window.savedPlayer.getAttribute('src')),null,'old player releases its source');
  await page.locator('dialog video').evaluate(async video=>{await video.play();});
  await page.waitForFunction(()=>document.querySelector('dialog video').currentTime>.05);
  await page.locator('dialog video').evaluate(video=>window.savedPlayer=video);
  await page.clock.fastForward(30_000);assert.equal(await page.locator('dialog video').evaluate(video=>video===window.savedPlayer),true);
  // A deliberate pause must never turn into a timeout; a real no-progress wait must.
  await page.locator('dialog video').evaluate(video=>{video.pause();video.dispatchEvent(new Event('waiting'));});
  await page.clock.runFor(16_000);assert.equal(await page.locator('.playback-error').count(),0);
  await page.locator('dialog video').evaluate(video=>{video.dispatchEvent(new Event('play'));video.dispatchEvent(new Event('waiting'));});
  await page.clock.runFor(15_100);await page.locator('.playback-error').waitFor();
  assert.match(await page.locator('.playback-error').innerText(),/MEDIA_TIMEOUT/);
  await page.locator('dialog .close').click();
  holdLast=true;await page.evaluate(()=>location.hash='trofeu?id=t1');
  await page.locator('.trophy-clip video').waitFor();
  for(let i=0;i<100&&!releaseLast;i++)await delay(10);
  assert.ok(releaseLast,'second page is pending while first-page clip is visible');releaseLast();holdLast=false;await delay(100);
  await page.evaluate(()=>location.hash='trofeu?id=t2');await page.locator('.trophy-media-status [role=alert]').waitFor();
  assert.equal(await page.locator('.trophy-clip').count(),0,'failed album never inherits previous game');
  const count=albumRequests;await page.getByRole('button',{name:'Try again',exact:true}).click();
  for(let i=0;i<100&&albumRequests===count;i++)await delay(10);assert.ok(albumRequests>count);
  await page.evaluate(()=>location.hash='trofeu?id=t1');await page.locator('.trophy-clip video').waitFor();
  // An explicit reload checks the session; a transient error offers retry.
  status=503;await page.reload();await page.getByRole('button',{name:'Try again',exact:true}).waitFor();
  assert.equal(await page.locator('input[name=pin]').count(),0);
  status=401;await page.getByRole('button',{name:'Try again',exact:true}).click();await page.locator('input[name=pin]').waitFor();
  status=200;await page.locator('input[name=pin]').fill('123456');await page.locator('.pin-submit').click();
  await page.locator('.trophy-detail').waitFor();
  firstDelay=180;await page.reload();await page.locator('.trophy-detail').waitFor();
  assert.equal(await page.evaluate(()=>window.pinFlashes),0,'reload of valid session never renders PIN form');
  await page.evaluate(()=>location.hash='diagnostico');await page.locator('.diagnostics-page').waitFor();
  await page.getByRole('button',{name:'Disable diagnostics',exact:true}).waitFor();
  await page.evaluate(()=>window.dispatchEvent(new ErrorEvent('error',{message:'test pin=123456 http://127.0.0.1/private?ticket='+'b'.repeat(32)})));
  const logText=await page.locator('.diagnostics-events').innerText();assert.ok(!logText.includes('123456')&&!logText.includes('127.0.0.1')&&!logText.includes('b'.repeat(32)));
  await page.getByRole('button',{name:'Disable diagnostics',exact:true}).click();
  assert.equal(await page.locator('.diagnostics-events li').count(),0);
  await page.reload();await page.getByRole('button',{name:'Enable diagnostics',exact:true}).waitFor();
  await page.getByRole('button',{name:'Enable diagnostics',exact:true}).click();
  assert.ok((await page.locator('.web-footer').innerText()).includes('Made with 💛 flamer'));
  for(const language of ['en','pt-BR','es','fr','ko','zh-CN','ja']){
   await page.evaluate(language=>localStorage.setItem('trofy-web-language',language),language);
   await page.reload();await page.locator('.diagnostics-page').waitFor();
   for(const hash of ['biblioteca','trofeus','trofeu?id=t1','galeria','diagnostico']){
    await page.evaluate(hash=>location.hash=hash,hash);await delay(30);
    for(const width of [320,390,768,1440]){
     await page.setViewportSize({width,height:900});
     assert.ok(await page.evaluate(()=>document.documentElement.scrollWidth<=innerWidth),language+' '+width+' '+hash+' overflow');
    }
   }
  }
  await page.evaluate(()=>{localStorage.setItem('trofy-web-language','en');location.hash='trofeu?id=t1';});
  await page.reload();await page.locator('.trophy-detail').waitFor();await page.setViewportSize({width:390,height:844});
  await page.screenshot({path:'output/web44-tests/mobile-trophy.png',fullPage:true});
  await page.evaluate(()=>location.hash='diagnostico');await page.screenshot({path:'output/web44-tests/mobile-diagnostics.png',fullPage:true});
  await page.setViewportSize({width:1440,height:1000});await page.evaluate(()=>location.hash='biblioteca');
  await page.screenshot({path:'output/web44-tests/desktop-library.png',fullPage:true});
  assert.deepEqual(errors,[]);
  console.log('Packaged browser: bootstrap preloading, cover retry after 503, six minutes without background collection reloads, scroll/dialog/player preservation, direct JXR and video downloads by bytes, album paging, PIN and diagnostics passed.');
 }finally{await browser.close();server.closeAllConnections();await new Promise(done=>server.close(done));}
})().catch(error=>{console.error(error);process.exitCode=1;});
