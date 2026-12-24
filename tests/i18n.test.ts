import test from "node:test";
import assert from "node:assert/strict";
import {language,selectLanguage,translate,setLanguagePreference,generatedGameDescription} from "../trofy/i18n.ts";
import {messages} from "../trofy/locales.ts";
import {cjkMessages} from "../trofy/locales-cjk.ts";
import assets from "../trofy/assets.config.js";
test("system locale aliases map to ten languages; failure and unsupported locales use English",()=>{
 for(const tag of ["pt-BR","pt-PT","PT_pt","pt"])assert.equal(selectLanguage(tag),"pt-BR");
 for(const tag of ["es","es-ES","es-419","es-MX"])assert.equal(selectLanguage(tag),"es");
 for(const tag of ["fr","fr-FR","fr-CA"])assert.equal(selectLanguage(tag),"fr");
 for(const tag of ["de","de-DE","de-AT"])assert.equal(selectLanguage(tag),"de");
 for(const tag of ["it","it-IT","it-CH"])assert.equal(selectLanguage(tag),"it");
 for(const tag of ["ru","ru-RU"])assert.equal(selectLanguage(tag),"ru");
 for(const [tag,expected] of [["ja-JP","ja"],["ko-KR","ko"],["zh-CN","zh-CN"],["zh-Hans","zh-CN"]])assert.equal(selectLanguage(tag),expected);
 for(const tag of [undefined,null,17,"ar","","zz"])assert.equal(selectLanguage(tag),"en");
 const host=globalThis as typeof globalThis&{__ps5ReactNative?:{platform:string;language?:string}};
 host.__ps5ReactNative={platform:"ps5",language:"fr-CA"};assert.equal(language(),"fr");
 host.__ps5ReactNative={platform:"ps5"};assert.equal(language(),"en");
 host.__ps5ReactNative={platform:"ps5",get language(){throw Error('unavailable');}};assert.equal(language(),"en");delete host.__ps5ReactNative;
});
test("all catalog entries have seven nonempty translations and matching placeholders",()=>{
 const seen=new Set<string>();
 const extra=new Set(assets.fonts['Inter-Regular'].extraGlyphs);
 for(const row of messages){
  assert.equal(row.length,7,`unexpected column count for: ${row[0]}`);
  assert.ok(!seen.has(row[0]),`duplicate key: ${row[0]}`);seen.add(row[0]);
  for(const text of row){
   assert.ok(text.trim());
   assert.deepEqual(text.match(/\{\w+\}/g)?.sort()??[],row[0].match(/\{\w+\}/g)?.sort()??[]);
   for(const ch of text){const cp=ch.codePointAt(0)!;if(cp>126&&ch!=='\n')assert.ok(extra.has(ch),`Missing baked glyph '${ch}' in ${text}`);}
  }
 }
});
test("translation preserves technical codes and dynamic game names",()=>{
 assert.equal(translate("Configurações","en"),"Settings");
 assert.equal(translate("Jogos ocultos","es"),"Juegos ocultos");
 assert.equal(translate("Galeria","fr"),"Galerie");
 assert.equal(translate("Compartilhe no X com #playhub","pt-BR"),"Compartilhe no X com #playhub");
 assert.equal(translate("Compartilhe no X com #playhub","en"),"Share on X with #playhub");
 assert.equal(translate("Compartilhe no X com #playhub","es"),"Comparte en X con #playhub");
 assert.equal(translate("Compartilhe no X com #playhub","fr"),"Partagez sur X avec #playhub");
 assert.equal(translate("Ver registro: PRAGMATA","fr"),"Voir le suivi : PRAGMATA");
 assert.equal(translate("Página 3 de 12","en"),"Page 3 of 12");
 assert.equal(translate("Bronze · Conquistado","fr"),"Bronze · Obtenu");
 assert.equal(translate("ART:MEMORY_BUDGET","es"),"ART:MEMORY_BUDGET");
 assert.equal(translate("My game title","fr"),"My game title");
 assert.equal(translate("Jogos","pt-BR"),"Jogos");
});
test("localized action labels preserve dollar sequences in console-provided names",()=>{
 const title="Game $& $$ $' $`";
 assert.equal(translate(`Ver registro: ${title}`,"en"),`View record: ${title}`);
 assert.equal(translate(`Mostrar novamente ${title}`,"fr"),`Rétablir ${title}`);
});
test("baked font includes accented letters used by supported languages and local metadata",()=>{
 const required="áàâãæçèéêëíîïñóôõöøúùûüÿœ";
 for(const character of required+required.toUpperCase())assert.ok(assets.fonts['Inter-Regular'].extraGlyphs.includes(character),`Missing ${character}`);
});


test("manual language overrides the console and Automatic restores detection",()=>{
 const host=globalThis as typeof globalThis&{__ps5ReactNative?:{platform:string;language?:string}};
 host.__ps5ReactNative={platform:"ps5",language:"fr"};
 for(const choice of ["pt-BR","en","es","fr","de","it","ru","ja","ko","zh-CN"] as const){setLanguagePreference(choice);assert.equal(language(),choice);}
 setLanguagePreference("auto");assert.equal(language(),"fr");delete host.__ps5ReactNative;
});
test("every native UI message has CJK translations and baked glyph coverage",()=>{
 for(const row of messages)for(const [locale,family] of [["ko","TrofyCJKkr"],["zh-CN","TrofyCJKsc"],["ja","TrofyCJKjp"]] as const){
  const text=cjkMessages[row[0]]?.[locale];assert.ok(text,`${locale}: ${row[0]}`);
  assert.deepEqual(text.match(/\{\w+\}/g)?.sort()??[],row[0].match(/\{\w+\}/g)?.sort()??[]);
  assert.equal(translate(row[0],locale),text);
  const glyphs=new Set(assets.fonts[family].glyphs);
  for(const char of text)assert.ok(char==='\n'||glyphs.has(char.codePointAt(0)!),`${family} missing ${char}`);
 }
});
test("game overview phrases translate without translating source descriptions",()=>{
 setLanguagePreference("en");
 assert.equal(translate("18 h jogadas"),"18 h played");
 assert.equal(translate("PS5 · SUA JORNADA"),"PS5 · YOUR JOURNEY");
 assert.equal(generatedGameDescription("Dados locais do perfil. Horas baseadas nas sessões registradas."),"Local profile data. Playtime is based on recorded sessions.");
 assert.equal(generatedGameDescription("A real game description"),"A real game description");
 assert.equal(translate("Página 3 de 12"),"Page 3 of 12");
 setLanguagePreference("auto");
});
