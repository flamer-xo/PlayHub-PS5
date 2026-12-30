import { useEffect, useState } from "react";
import { View } from "@ps5-react/core";
import { artworkDetails, artworkDiagnostics, artworkHistory, artworkLimitMiB, artworkMemory } from "./original-art";
import { diagnosticReport } from "./diagnostic-report";
import { cue, isWebAddress, playSectionTone, playTone, useExperience, useNavigationSound } from "./experience";
import type { Preferences } from "./preferences";
import { Box, Button, Label } from "./ui";
import type { Colors } from "./ui";
import type { Snapshot } from "./startup";
import config from "./app.json";
import {language} from "./i18n";

function webDiagnosticState():string{
  const bridge=globalThis.__trofyWeb;
  if(!bridge)return "UNAVAILABLE";
  const raw=bridge.status();
  if(isWebAddress(raw))return "ONLINE";
  if(/^WEB:[A-Z0-9_]+$/.test(raw))return raw.slice(4);
  return "IDLE";
}
function sample(snapshot:Snapshot,preferences:Preferences){
  const report=diagnosticReport(snapshot,artworkDiagnostics(),artworkMemory(),artworkLimitMiB(),artworkDetails(),artworkHistory());
  const native=(globalThis as {__ps5ReactNative?:{systemLanguage?:number;languageReadStatus?:number}}).__ps5ReactNative;
  report.session.push(`EGL: ${globalThis.__trofyDisplay?.displayMode??"unknown"}`);
  report.session.push(`SYSTEM_LANG:${native?.systemLanguage??"?"}  LANG_STATUS:${native?.languageReadStatus??"?"}`);
  report.session.push(`WEB:${webDiagnosticState()}  SOUND:${preferences.soundEnabled?`ON(${preferences.soundVolume})`:"OFF"}  HOLIDAY:${preferences.holidayTheme?"ON":"OFF"}`);
  return report;
}
export function Diagnostics({ p, snapshot, close }: { p: Colors; snapshot: Snapshot; close: () => void }) {
  const { preferences } = useExperience();
  const [report,setReport]=useState(()=>sample(snapshot,preferences));
  const [paused,setPaused]=useState(false);
  useNavigationSound(["diagnostics-"], String(paused), true, true);
  useEffect(()=>{
    if(paused)return;
    let timer:ReturnType<typeof setTimeout>,active=true;
    const poll=()=>{if(!active)return;setReport(sample(snapshot,preferences));timer=setTimeout(poll,1000);};
    poll();return()=>{active=false;clearTimeout(timer);};
  },[paused,snapshot,preferences]);
  const section=(title:string,lines:string[],y:number,x:number,w=700)=><Box x={x} y={y} w={w}>
    <Label size={22} bold color={p.ink}>{title}</Label>
    {lines.map((line,i)=><Label key={i} size={17} color={p.ink} lines={1} style={{marginTop:4}}>{line}</Label>)}
  </Box>;
  return <Box w={1600} h={900} c={p.bg}>
    <Box x={52} y={32} w={1496}>
      <Label size={30} bold color={p.ink}>Play Hub · Diagnóstico de suporte</Label>
      <Label size={18} color={p.muted} style={{marginTop:8}}>APP:{config.version} · TITLE:{config.titleId} · LANG:{language()} · REPORT:1 · {paused?"PAUSADO PARA FOTO":"ATUALIZA A CADA 1s"}</Label>
      <Label size={17} color={p.muted} style={{marginTop:7}}>Firmware e carregador: não identificados automaticamente. Informe-os junto da foto.</Label>
    </Box>
    {section("SESSÃO / CATÁLOGO",report.session,140,52)}
    {section("CÓDIGOS DA COLETA / PERSISTÊNCIA",report.collection,385,52)}
    {section("IMAGENS / MEMÓRIA",report.images,140,816,732)}
    {section(`FALHAS ATUAIS: ${report.errorCount}`,report.errors.length?report.errors:["Nenhuma falha no cache atual."],410,816,732)}
    {section(`HISTÓRICO RETIDO: ${report.historyCount}`,report.history.length?report.history:["Nenhuma ocorrência retida."],620,816,732)}
    <Box x={52} y={820} w={1496}><View style={{flexDirection:"row",gap:22,alignItems:"center"}}>
      <Button p={p} focusKey="diagnostics-pause" onPress={()=>{playTone(cue.key);setPaused(!paused);}}><Label size={17} color={p.accent}>{paused?"Retomar atualização":"Pausar para fotografar"}</Label></Button>
      <Button p={p} focusKey="diagnostics-back" onPress={()=>{playSectionTone(cue.back);close();}}><Label size={17} color={p.accent}>○ Voltar</Label></Button>
    </View><Label size={15} color={p.muted} style={{marginTop:10}}>Fotografe a tela inteira. Histórico retido não indica falha atual. Sem nome de perfil ou caminhos pessoais.</Label></Box>
  </Box>;
}
