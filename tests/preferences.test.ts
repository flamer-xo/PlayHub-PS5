import test from "node:test";
import assert from "node:assert/strict";
import {normalizePreferences} from "../trofy/preferences.ts";
import {themeIds} from "../trofy/themes.ts";
import {uiLayoutIds, galleryGridLayoutIds, galleryGridLayouts, getGalleryGridLayout} from "../trofy/ui-config.ts";
test("final defaults replace all experimental settings, preserving hidden games and photo model",()=>{
 const p=normalizePreferences({theme:"night",motion:false,momentLimit:12,haptic:4,light:false,sound:-1,hiddenGames:["PPSA00001","PPSA00001","../bad"],photoStyle:"cinematic"});
 assert.deepEqual(p,{theme:"blue",themeMode:"dark",uiLayout:"classic",playtimeFormat:"human",cardShape:"rounded",coverStatsMode:"always",galleryGridLayout:"3x3",libraryLayout:"classic_grid",motion:false,momentLimit:3,haptic:0,light:false,vibration:true,soundEnabled:true,soundVolume:8,sound:3,holidayTheme:true,holidayNoticeSeen:false,includeAllProfiles:true,language:"auto",updateAutoCheck:false,hiddenGames:["PPSA00001"],photoStyle:"cinematic"});
 assert.deepEqual(normalizePreferences({...p,sound:0,haptic:2,photoStyle:"ceramic"}),{...p,photoStyle:"ceramic"});
 assert.equal(normalizePreferences({photoStyle:"diagonal"}).photoStyle,"editorial");
 assert.equal(normalizePreferences({photoStyle:"editorial"}).photoStyle,"editorial");
 assert.equal(normalizePreferences({photoStyle:"unknown"}).photoStyle,"ceramic");
 assert.equal(normalizePreferences(null).motion,true);assert.equal(normalizePreferences(null).sound,3);assert.equal(normalizePreferences("invalid").haptic,0);
 assert.equal(normalizePreferences({includeAllProfiles:false}).includeAllProfiles,false);
 assert.equal(normalizePreferences({theme:"frost"}).themeMode,"light");
 assert.equal(normalizePreferences({theme:"blue",themeMode:"light"}).themeMode,"light");
 assert.equal(normalizePreferences({theme:"frost",themeMode:"dark"}).themeMode,"dark");
 for(const id of themeIds)assert.equal(normalizePreferences({theme:id}).theme,id);
 for(const layout of uiLayoutIds)assert.equal(normalizePreferences({uiLayout:layout}).uiLayout,layout);
 assert.equal(normalizePreferences({uiLayout:"unknown"}).uiLayout,"classic");
 assert.equal(normalizePreferences({playtimeFormat:"exact"}).playtimeFormat,"exact");
 assert.equal(normalizePreferences({playtimeFormat:"bad"}).playtimeFormat,"human");
 assert.equal(normalizePreferences({cardShape:"sharp"}).cardShape,"sharp");
 assert.equal(normalizePreferences({cardShape:"bad"}).cardShape,"rounded");
 assert.equal(normalizePreferences({coverStatsMode:"focus"}).coverStatsMode,"focus");
 assert.equal(normalizePreferences({coverStatsMode:"bad"}).coverStatsMode,"always");
 for(const g of galleryGridLayoutIds)assert.equal(normalizePreferences(JSON.parse(JSON.stringify(normalizePreferences({galleryGridLayout:g})))).galleryGridLayout,g);
 assert.equal(normalizePreferences({galleryGridLayout:"9x9"}).galleryGridLayout,"3x3");
 assert.equal(normalizePreferences(null).galleryGridLayout,"3x3");
 for(const preset of galleryGridLayouts){
  const resolved=getGalleryGridLayout(preset.id);
  assert.equal(resolved.perView,resolved.cols*resolved.rows);
  assert.equal(Math.round(resolved.cardW*9/16),resolved.cardH);
  assert.equal(resolved.cardW*9/16,resolved.cardH);
  const right=resolved.startX+resolved.cols*resolved.cardW+(resolved.cols-1)*resolved.gapX;
  const bottom=resolved.startY+resolved.rows*resolved.cardH+(resolved.rows-1)*resolved.gapY;
  assert.ok(right<=1116,`${preset.id} width ${right} exceeds 1116`);
  assert.ok(bottom<=654,`${preset.id} height ${bottom} exceeds 654`);
 }
});
test("controller effects default on and independently survive a save and reload",()=>{
 const stored=normalizePreferences(JSON.parse(JSON.stringify(normalizePreferences({vibration:false}))));
 assert.equal(stored.haptic,-1);assert.equal(stored.light,true);
 const lightsOff=normalizePreferences({...stored,vibration:true,light:false});
 assert.equal(lightsOff.haptic,0);assert.equal(lightsOff.light,false);
 const muted=normalizePreferences({soundEnabled:false,soundVolume:15});
 assert.equal(muted.sound,-1);assert.equal(muted.soundEnabled,false);assert.equal(muted.soundVolume,10);
 const soft=normalizePreferences({soundVolume:0});
 assert.equal(soft.soundVolume,1);assert.equal(soft.sound,3);
});


test("manual language persists while missing or invalid choices follow the console",()=>{
 for(const language of ["pt-BR","en","es","fr","de","it","ru","ko","zh-CN","ja"] as const)assert.equal(normalizePreferences(JSON.parse(JSON.stringify(normalizePreferences({language})))).language,language);
 for(const language of [undefined,"auto","ar",42])assert.equal(normalizePreferences({language}).language,"auto");
});
