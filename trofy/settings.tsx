import {SelectionRail,Slide} from "./selection";
import {FocusScope,Image,Path,Svg,View,useFocus,useNavigationEvents} from "@ps5-react/core";
import {useEffect,useLayoutEffect,useRef,useState} from "react";
import type {Game} from "./model";
import {Artwork,Box,Button,Icon,Label,Panel} from "./ui";
import type {Colors} from "./ui";
import {useExperience,cue,playTone,playSectionTone,setFeedbackVolume,useNavigationSound} from "./experience";
import type {LanguagePreference} from "./i18n";
import githubQr from "./assets/github-trofy.png";
import config from "./app.json";
import {WebSettings} from "./web-settings";
import {LanguageFlag} from "./language-flags";
import {getThemePalette, themeList} from "./themes";
import {LayoutWireframe} from "./layout-wireframe";
import {cardRadius, galleryGridLayouts, libraryLayouts, uiLayouts} from "./ui-config";
const appVersion=config.version.split(".").map(Number).join(".");
const displayVersion=appVersion.replace(/^(\d+\.\d+)\.0$/,"$1");
const sections=[["language","Idioma","globe"],["web","Acesso web","network"],["controller","Controle","game"],["interface","Interface","image"],["layout","UI Layout","chart"],["hidden","Jogos ocultos","eyeOff"],["github","GitHub","github"]] as const;
export type SettingsSection=(typeof sections)[number][0];

export function Settings({p,diagnostics,games=[],initialSection="language",onOpenPinEditor}:{p:Colors;diagnostics:()=>void;games?:Game[];initialSection?:SettingsSection;onOpenPinEditor?:()=>void}){
 const {preferences,update,stored,saving}=useExperience();
 const gridLanguages:[Exclude<LanguagePreference,"auto">,string,string][]=[
  ["pt-BR","Português (Brasil)","Brasil · Padrão"],
  ["en","English","Inglês"],
  ["es","Español","Espanhol"],
  ["fr","Français","Francês"],
  ["de","Deutsch","Alemão"],
  ["it","Italiano","Italiano"],
  ["ru","Русский","Russo"],
  ["ko","한국어","Coreano"],
  ["zh-CN","简体中文","Chinês simplificado"],
  ["ja","日本語","Japonês"],
 ];
 const [hiddenPage,setHiddenPage]=useState(0);
 const [section,setSection]=useState<SettingsSection>(initialSection);
 useEffect(()=>{setSection(initialSection);},[initialSection]);
 const {focus,focusedKey}=useFocus();
 useNavigationSound(["settings-","restore-"],section,true,true);
 const hidden=[...preferences.hiddenGames].reverse(),count=Math.max(1,Math.ceil(hidden.length/4));
 const page=Math.min(hiddenPage,count-1),shown=hidden.slice(page*4,page*4+4);
 const pendingHiddenFocus=useRef<string|null>(null);
 useLayoutEffect(()=>{
  if(section!=="hidden"){pendingHiddenFocus.current=null;return;}
  if(!pendingHiddenFocus.current)return;
  if(focus(pendingHiddenFocus.current))pendingHiddenFocus.current=null;
 },[section,page,shown.join(","),focus]);
 const restoreKey=(id:string)=>`restore-${id}`;
 const hiddenPager=page>0?"settings-hidden-previous":count>1?"settings-hidden-next":undefined;
 const right={web:"settings-web-refresh",language:`settings-language-${preferences.language}`,controller:"settings-vibration",interface:"settings-reduced-motion",layout:`settings-layout-${preferences.uiLayout}`,hidden:shown[0]?`restore-${shown[0]}`:"settings-hidden",github:"settings-github"};
 const lastVolumeStep=useRef(0);
 const stepVolume=(delta:number)=>{
  const now=Date.now();
  if(now-lastVolumeStep.current<60)return;
  lastVolumeStep.current=now;
  const next=Math.max(1,Math.min(10,preferences.soundVolume+delta));
  setFeedbackVolume(true,next);
  if(next!==preferences.soundVolume)update({soundVolume:next});
  playSectionTone(3);
 };
 useNavigationEvents(event=>{
  if(focusedKey!=="settings-volume"||!preferences.soundEnabled)return;
  if(event.type!=="blocked"&&event.type!=="move")return;
  if(event.direction==="left")stepVolume(-1);
  else if(event.direction==="right")stepVolume(1);
 });
 return <FocusScope onBack={()=>{
  if(!focusedKey||sections.some(([id])=>focusedKey===`settings-${id}`)||focusedKey==="settings-diagnostics")return false;
  playSectionTone(cue.back);
  return focus(`settings-${section}`);
 }} onAction={(a:string)=>{
  if(focusedKey==="settings-volume"&&preferences.soundEnabled){
   if(a==="left"){stepVolume(-1);return true;}
   if(a==="right"){stepVolume(1);return true;}
  }
  return false;
 }}>
  <View style={{flexDirection:"row",alignItems:"center",gap:12}}>
  <Label size={32} bold color={p.ink}>Configurações</Label>
    <Label size={16} color={p.muted} translate={false}>v{displayVersion}</Label>
  </View>
  <Panel y={60} w={268} h={585} p={p}>
   <Box x={14} y={14} w={240}>
    <SelectionRail p={p} vertical height={48} gap={4} selected={"settings-"+section} choices={sections.map(([id,title,icon],index)=>({
      id:"settings-"+id,label:title,width:240,onFocus:()=>setSection(id),activate:()=>{if(right[id]!=="settings-"+id)playSectionTone(cue.record);focus(right[id]);},
      navigation:{nextFocusLeft:"settings-"+id,nextFocusRight:right[id],nextFocusDown:index+1<sections.length?"settings-"+sections[index+1][0]:"settings-diagnostics"},
      render:(ink,active)=><View style={{width:216,flexDirection:"row",alignItems:"center",gap:10}}>
       <Icon name={icon} color={active?"#FFFFFF":p.muted}/><Label size={18} bold={active} color={ink} style={{flex:1}}>{title}</Label>
       {active&&id!=="github"?<Icon name="right" size={16} color={ink}/>:null}
      </View>
    }))}/>
   </Box>
   <Box x={14} y={506} w={240}>
    <Button p={p} focusKey="settings-diagnostics" label="Diagnóstico de leitura" onPress={()=>{playSectionTone(cue.record);diagnostics();}}
     nextFocusUp="settings-github" nextFocusLeft="settings-diagnostics" nextFocusDown="settings-diagnostics" nextFocusRight="settings-diagnostics" style={{height:61}}>
     <Icon name="activity" color={p.muted}/><Label size={17} color={p.ink}>Diagnóstico de leitura</Label>
    </Button>
   </Box>
  </Panel>
  <Box x={292} y={60} w={998} h={585}>
  {section==="web"&&<WebSettings p={p} onOpenPinEditor={onOpenPinEditor}/>}
  {section==="language"&&<Panel w={998} h={585} p={p}><Box x={28} y={24} w={942}>
   <View style={{flexDirection:"row",justifyContent:"space-between",alignItems:"flex-start"}}>
    <View>
     <Label size={27} bold color={p.ink}>Idioma</Label>
     <Label size={15} color={p.muted} style={{marginTop:4}}>Escolha o idioma usado no Play Hub.</Label>
    </View>
    <Button p={p} focusKey="settings-language-auto" label="Automático" onPress={()=>{playTone(cue.key);update({language:"auto"});}}
     nextFocusLeft="settings-language" nextFocusRight="settings-language-auto" nextFocusUp="settings-language-auto" nextFocusDown="settings-language-en"
     style={{
      height:44,
      paddingTop:0,
      paddingBottom:0,
      paddingLeft:16,
      paddingRight:16,
      borderRadius:10,
      gap:8,
      backgroundColor:focusedKey==="settings-language-auto"?p.accent:p.soft,
      borderColor:focusedKey==="settings-language-auto"?"#082F6D":preferences.language==="auto"?p.accent:p.line,
     }}>
     <Icon name="globe" size={18} color={focusedKey==="settings-language-auto"?"#FFFFFF":p.accent}/>
     <Label size={15} bold color={focusedKey==="settings-language-auto"?"#FFFFFF":preferences.language==="auto"?p.accent:p.ink}>Automático</Label>
     {preferences.language==="auto"?<Icon name="check" size={16} color={focusedKey==="settings-language-auto"?"#FFFFFF":p.accent}/>:null}
    </Button>
   </View>
   <View style={{marginTop:20,position:"relative",width:942,height:5*66+4*12}}>
    {gridLanguages.map(([value],index)=>{
     const row=Math.floor(index/2),col=index%2,chosen=preferences.language===value;
     return <Box key={"bg-"+value} x={col*479} y={row*78} w={463} h={66} c={chosen?p.soft:p.bg}
      style={{borderRadius:12,borderWidth:1,borderColor:chosen?p.accent:p.line}}/>;
    })}
    {(()=>{
     const focusedIdx=gridLanguages.findIndex(([value])=>focusedKey==="settings-language-"+value);
     return <Slide rect={{x:(focusedIdx>=0?focusedIdx%2:0)*479,y:Math.floor(Math.max(0,focusedIdx)/2)*78,width:463,height:66}} radius={12} color={p.accent} layer={1} visible={focusedIdx>=0}/>;
    })()}
    {gridLanguages.map(([value,nativeName,subtitle],index)=>{
     const row=Math.floor(index/2),col=index%2;
     const id="settings-language-"+value;
     const active=focusedKey===id;
     const chosen=preferences.language===value;
     return <Box key={value} x={col*479} y={row*78} w={463} h={66} style={{zIndex:2}}>
      <Button p={p} focusKey={id} label={nativeName} onPress={()=>{playTone(cue.key);update({language:value});}}
       nextFocusLeft={col===1?"settings-language-"+gridLanguages[index-1][0]:"settings-language"}
       nextFocusRight={col===0?"settings-language-"+gridLanguages[index+1][0]:id}
       nextFocusUp={row>0?"settings-language-"+gridLanguages[index-2][0]:"settings-language-auto"}
       nextFocusDown={row<4?"settings-language-"+gridLanguages[index+2][0]:id}
       style={{
        width:463,
        height:66,
        paddingTop:0,
        paddingBottom:0,
        paddingLeft:14,
        paddingRight:16,
        borderRadius:12,
        gap:14,
        backgroundColor:"transparent",
        borderWidth:0,
       }}>
       <LanguageFlag language={value} size={38}/>
       <View style={{flex:1,gap:2}}>
        <Label translate={false} size={17} bold={active||chosen} color={active?"#FFFFFF":p.ink}>{nativeName}</Label>
        <Label size={13} color={active?"#DCE8FF":chosen?p.accent:p.muted}>{subtitle}</Label>
       </View>
       {chosen?<Icon name="check" color={active?"#FFFFFF":p.accent} size={18}/>:null}
      </Button>
     </Box>;
    })}
   </View>
   <Label size={14} color={p.muted} style={{marginTop:18}}>{saving?"Salvando alterações...":stored?"Alterações salvas nesta instalação":"Alterações apenas nesta sessão"}</Label>
  </Box></Panel>}
  {section==="controller"&&<Panel w={998} h={585} p={p}>
   <Box x={26} y={24} w={946}>
    <Label size={27} bold color={p.ink}>Controle</Label>
    <Label size={16} color={p.muted} style={{marginTop:5}}>Personalize a resposta do controle durante a navegação.</Label>
    <View style={{marginTop:24,gap:12}}>
     {[0,116].map(y=><Box key={y} y={y} w={946} h={104} c={p.bg} style={{borderRadius:10,borderWidth:1,borderColor:p.line}}/>)}
     <Slide rect={{x:0,y:focusedKey==="settings-light"?116:0,width:946,height:104}} radius={10} color={p.accent} layer={1} visible={focusedKey==="settings-light"||focusedKey==="settings-vibration"}/>
     <SettingToggle p={p} id="settings-vibration" icon="activity" title="Vibração" description="Pequenos pulsos ao navegar pela coleção e confirmar ações."
      enabled={preferences.vibration} change={()=>update({vibration:!preferences.vibration})} section="controller" down="settings-light"/>
     <SettingToggle p={p} id="settings-light" icon="game" title="Luz do controle" description="Acompanha a cor da capa quando o controle oferece suporte."
      enabled={preferences.light} change={()=>update({light:!preferences.light})} section="controller" up="settings-vibration"/>
    </View>
   </Box>
  </Panel>}
   {section==="interface"&&<Panel w={998} h={585} p={p}>
    <Box x={26} y={18} w={946}>
     <View style={{flexDirection:"row",alignItems:"center",justifyContent:"space-between"}}>
      <View>
       <Label size={26} bold color={p.ink}>Interface</Label>
       <Label size={14} color={p.muted} style={{marginTop:4}}>Tema</Label>
      </View>
      <View style={{flexDirection:"row",alignItems:"center",gap:8}}>
       <Label size={14} color={p.muted}>Modo</Label>
       {(["dark","light"] as const).map((m)=>{
        const id="settings-mode-"+m;
        const chosen=preferences.themeMode===m;
        const active=focusedKey===id;
        return <Button key={m} p={p} focusKey={id} label={m==="dark"?"Escuro":"Claro"}
         onPress={()=>{playTone(cue.key);update({themeMode:m});}}
         nextFocusLeft={m==="dark"?"settings-interface":"settings-mode-dark"}
         nextFocusRight={m==="dark"?"settings-mode-light":id}
         nextFocusUp={id}
         nextFocusDown={m==="dark"?"settings-theme-gold":"settings-theme-cyber"}
         style={{
          height:38,paddingTop:0,paddingBottom:0,paddingLeft:16,paddingRight:16,
          borderRadius:10,gap:6,
          backgroundColor:active?p.accent:chosen?p.soft:p.bg,
          borderWidth:chosen||active?2:1,
          borderColor:active?p.ink:chosen?p.accent:p.line,
         }}>
         <Label size={14} bold={active||chosen} color={active?p.onAccent:chosen?p.accent:p.ink}>{m==="dark"?"Escuro":"Claro"}</Label>
         {chosen?<Icon name="check" size={14} color={active?p.onAccent:p.accent}/>:null}
        </Button>;
       })}
      </View>
     </View>
     <View style={{position:"relative",width:946,height:98,marginTop:8}}>
      {themeList.map((theme,index)=>{
       const row=Math.floor(index/5),col=index%5;
       const swatch=getThemePalette(theme.id,preferences.themeMode);
       const chosen=preferences.theme===theme.id;
       const id="settings-theme-"+theme.id;
       const active=focusedKey===id;
       const up=row>0?"settings-theme-"+themeList[index-5].id:(col>=3?"settings-mode-light":"settings-mode-dark");
       const down=row===0?"settings-theme-"+themeList[index+5].id:"settings-reduced-motion";
       const left=col>0?"settings-theme-"+themeList[index-1].id:"settings-interface";
       const right=col<4?"settings-theme-"+themeList[index+1].id:id;
       return <Box key={theme.id} x={col*191} y={row*52} w={182} h={44}>
        <Button p={p} focusKey={id} label={theme.name} onPress={()=>{playTone(cue.key);update({theme:theme.id});}}
         nextFocusLeft={left} nextFocusRight={right} nextFocusUp={up} nextFocusDown={down}
         style={{
          width:182,height:44,paddingTop:0,paddingBottom:0,paddingLeft:10,paddingRight:8,
          borderRadius:10,gap:8,
          backgroundColor:active?p.accent:chosen?p.soft:p.bg,
          borderWidth:chosen||active?2:1,
          borderColor:active?p.ink:chosen?p.accent:p.line,
         }}>
         <View style={{width:18,height:18,borderRadius:9,backgroundColor:swatch.accent,borderWidth:2,borderColor:swatch.bg}}/>
         <Label translate={false} size={13} bold={active||chosen} color={active?p.onAccent:p.ink} lines={1} style={{flex:1}}>{theme.name}</Label>
         {chosen?<Icon name="check" size={14} color={active?p.onAccent:p.accent}/>:null}
        </Button>
       </Box>;
      })}
     </View>
    {(()=>{
     const rowH=68,stride=76;
     const rows=preferences.soundEnabled
      ?["settings-reduced-motion","settings-sound","settings-volume","settings-holiday","settings-all-profiles"]
      :["settings-reduced-motion","settings-sound","settings-holiday","settings-all-profiles"];
     const focusedIdx=rows.indexOf(focusedKey??"");
     return <View style={{marginTop:14,gap:8,position:"relative"}}>
      {rows.map((r,i)=><Box key={r} y={i*stride} w={946} h={rowH} c={p.bg} style={{borderRadius:10,borderWidth:1,borderColor:p.line}}/>)}
      <Slide rect={{x:0,y:Math.max(0,focusedIdx)*stride,width:946,height:rowH}} radius={10} color={p.accent} layer={1} visible={focusedIdx>=0}/>
      <SettingToggle p={p} id="settings-reduced-motion" icon="image" title="Reduzir animações" description="Diminui o movimento do teclado e da tela de abertura."
       enabled={!preferences.motion} change={()=>update({motion:!preferences.motion})} section="interface" up="settings-theme-ps2" down="settings-sound" rowHeight={rowH}/>
      <SettingToggle p={p} id="settings-sound" icon="activity" title="Sons do aplicativo" description="Retorno sonoro ao navegar, abrir e voltar no aplicativo."
       enabled={preferences.soundEnabled} change={()=>{
        const next=!preferences.soundEnabled;
        setFeedbackVolume(next,preferences.soundVolume);
        update({soundEnabled:next});
        if(next)playSectionTone(3);
       }} section="interface" up="settings-reduced-motion" down={preferences.soundEnabled?"settings-volume":"settings-holiday"} rowHeight={rowH}/>
      {preferences.soundEnabled?<VolumeRow p={p} level={preferences.soundVolume} onPress={()=>playSectionTone(3)} rowHeight={rowH}/>:null}
      <SettingToggle p={p} id="settings-holiday" icon="bookmark" title="Tema de Natal" description="Neve caindo e gorro de Papai Noel na tela inicial."
       enabled={preferences.holidayTheme} change={()=>update({holidayTheme:!preferences.holidayTheme,holidayNoticeSeen:true})} section="interface" up={preferences.soundEnabled?"settings-volume":"settings-sound"} down="settings-all-profiles" rowHeight={rowH}/>
      <SettingToggle p={p} id="settings-all-profiles" icon="globe" title="Include captures & trophies from all local profiles" description="Scan hidden captures and read-only PS4 trophy DBs across local users."
       enabled={preferences.includeAllProfiles} change={()=>update({includeAllProfiles:!preferences.includeAllProfiles})} section="interface" up="settings-holiday" down="settings-all-profiles" rowHeight={rowH}/>
     </View>;
    })()}
   </Box>
  </Panel>}
  {section==="layout"&&<Panel w={998} h={585} p={p}>
   <Box x={26} y={18} w={946}>
    <View style={{flexDirection:"row",alignItems:"center",justifyContent:"space-between"}}>
     <View>
      <Label translate={false} size={26} bold color={p.ink}>UI Layout</Label>
      <Label translate={false} size={14} color={p.muted} style={{marginTop:2}}>Pick one of 10 gaming layouts. Changes apply live across Home &amp; Library.</Label>
     </View>
     <View style={{paddingLeft:12,paddingRight:12,paddingTop:4,paddingBottom:4,borderRadius:cardRadius(preferences.cardShape,10),backgroundColor:p.soft,borderWidth:1,borderColor:p.line}}>
      <Label translate={false} size={13} bold color={p.accent}>{uiLayouts.find(l=>l.id===preferences.uiLayout)?.name??"Play Hub Classic"}</Label>
     </View>
    </View>
    <View style={{position:"relative",width:946,height:212,marginTop:8}}>
     {uiLayouts.map((layout,idx)=>{
      const row=Math.floor(idx/5),col=idx%5;
      const id=`settings-layout-${layout.id}`;
      const chosen=preferences.uiLayout===layout.id;
      const active=focusedKey===id;
      const left=col>0?`settings-layout-${uiLayouts[idx-1].id}`:"settings-layout";
      const rightNav=col<4&&idx+1<uiLayouts.length?`settings-layout-${uiLayouts[idx+1].id}`:id;
      const up=row>0?`settings-layout-${uiLayouts[idx-5].id}`:id;
      const down=row===0&&idx+5<uiLayouts.length?`settings-layout-${uiLayouts[idx+5].id}`:(col<2?"settings-playtime-human":"settings-playtime-exact");
      return <Box key={layout.id} x={col*191} y={row*108} w={182} h={102}>
       <Button p={p} focusKey={id} label={layout.name} onPress={()=>{playTone(cue.key);update({uiLayout:layout.id});}}
        nextFocusLeft={left} nextFocusRight={rightNav} nextFocusUp={up} nextFocusDown={down}
        style={{
         width:182,height:102,padding:6,borderRadius:cardRadius(preferences.cardShape,12),
         flexDirection:"column",alignItems:"center",justifyContent:"space-between",gap:3,
         backgroundColor:active?p.accent:chosen?p.soft:p.bg,
         borderWidth:chosen||active?2:1,
         borderColor:active?p.ink:chosen?p.accent:p.line,
        }}>
        <LayoutWireframe id={layout.id} p={p} active={active} width={162} height={56}/>
        <View style={{width:162,flexDirection:"row",alignItems:"center",justifyContent:"space-between"}}>
         <Label translate={false} size={13} bold={active||chosen} color={active?p.onAccent:p.ink} lines={1} style={{flex:1}}>{layout.shortName}</Label>
         {chosen?<Icon name="check" size={14} color={active?p.onAccent:p.accent}/>:null}
        </View>
       </Button>
      </Box>;
     })}
    </View>
    <View style={{height:1,backgroundColor:p.line,marginTop:6,marginBottom:8}}/>
    <View style={{gap:7}}>
     <View style={{flexDirection:"row",alignItems:"center",justifyContent:"space-between",gap:16}}>
      <View style={{width:320}}>
       <Label translate={false} size={15} bold color={p.ink}>Playtime Format</Label>
       <Label translate={false} size={11} color={p.muted}>Days &amp; Months drops minutes across TV &amp; Web.</Label>
      </View>
      <View style={{flexDirection:"row",gap:10}}>
       {([["human","Days & Months","settings-playtime-human"],["exact","Exact","settings-playtime-exact"]] as const).map(([val,lbl,key])=>{
        const chosen=preferences.playtimeFormat===val,active=focusedKey===key;
        return <Button key={val} p={p} focusKey={key} label={lbl} onPress={()=>{playTone(cue.key);update({playtimeFormat:val});}}
         nextFocusLeft={val==="human"?"settings-layout":"settings-playtime-human"}
         nextFocusRight={val==="human"?"settings-playtime-exact":key}
         nextFocusUp="settings-layout-bento" nextFocusDown={val==="human"?"settings-shape-rounded":"settings-shape-sharp"}
         style={{height:38,width:186,justifyContent:"center",borderRadius:cardRadius(preferences.cardShape,10),backgroundColor:active?p.accent:chosen?p.soft:p.bg,borderWidth:chosen||active?2:1,borderColor:active?p.ink:chosen?p.accent:p.line,gap:6}}>
         <Label translate={false} size={13} bold={chosen||active} color={active?p.onAccent:chosen?p.accent:p.ink}>{lbl}</Label>
         {chosen?<Icon name="check" size={14} color={active?p.onAccent:p.accent}/>:null}
        </Button>;
       })}
      </View>
     </View>
     <View style={{flexDirection:"row",alignItems:"center",justifyContent:"space-between",gap:16}}>
      <View style={{width:320}}>
       <Label translate={false} size={15} bold color={p.ink}>Card Shape</Label>
       <Label translate={false} size={11} color={p.muted}>Applies rounded or sharp corners globally.</Label>
      </View>
      <View style={{flexDirection:"row",gap:10}}>
       {([["rounded","Rounded","settings-shape-rounded"],["sharp","Sharp","settings-shape-sharp"]] as const).map(([val,lbl,key])=>{
        const chosen=preferences.cardShape===val,active=focusedKey===key;
        return <Button key={val} p={p} focusKey={key} label={lbl} onPress={()=>{playTone(cue.key);update({cardShape:val});}}
         nextFocusLeft={val==="rounded"?"settings-layout":"settings-shape-rounded"}
         nextFocusRight={val==="rounded"?"settings-shape-sharp":key}
         nextFocusUp={val==="rounded"?"settings-playtime-human":"settings-playtime-exact"}
         nextFocusDown={val==="rounded"?"settings-coverstats-always":"settings-coverstats-focus"}
         style={{height:38,width:186,justifyContent:"center",borderRadius:cardRadius(preferences.cardShape,10),backgroundColor:active?p.accent:chosen?p.soft:p.bg,borderWidth:chosen||active?2:1,borderColor:active?p.ink:chosen?p.accent:p.line,gap:6}}>
         <Label translate={false} size={13} bold={chosen||active} color={active?p.onAccent:chosen?p.accent:p.ink}>{lbl}</Label>
         {chosen?<Icon name="check" size={14} color={active?p.onAccent:p.accent}/>:null}
        </Button>;
       })}
      </View>
     </View>
     <View style={{flexDirection:"row",alignItems:"center",justifyContent:"space-between",gap:16}}>
      <View style={{width:320}}>
       <Label translate={false} size={15} bold color={p.ink}>Library Tile Stats</Label>
       <Label translate={false} size={11} color={p.muted}>Show text/bars always or only on focused cover.</Label>
      </View>
      <View style={{flexDirection:"row",gap:10}}>
       {([["always","Always Show","settings-coverstats-always"],["focus","Focus Only","settings-coverstats-focus"]] as const).map(([val,lbl,key])=>{
        const chosen=preferences.coverStatsMode===val,active=focusedKey===key;
        return <Button key={val} p={p} focusKey={key} label={lbl} onPress={()=>{playTone(cue.key);update({coverStatsMode:val});}}
         nextFocusLeft={val==="always"?"settings-layout":"settings-coverstats-always"}
         nextFocusRight={val==="always"?"settings-coverstats-focus":key}
         nextFocusUp={val==="always"?"settings-shape-rounded":"settings-shape-sharp"}
         nextFocusDown={val==="always"?"settings-gallery-grid-2x2":"settings-gallery-grid-4x3"}
         style={{height:38,width:186,justifyContent:"center",borderRadius:cardRadius(preferences.cardShape,10),backgroundColor:active?p.accent:chosen?p.soft:p.bg,borderWidth:chosen||active?2:1,borderColor:active?p.ink:chosen?p.accent:p.line,gap:6}}>
         <Label translate={false} size={13} bold={chosen||active} color={active?p.onAccent:chosen?p.accent:p.ink}>{lbl}</Label>
         {chosen?<Icon name="check" size={14} color={active?p.onAccent:p.accent}/>:null}
        </Button>;
       })}
      </View>
     </View>
     <View style={{flexDirection:"row",alignItems:"center",justifyContent:"space-between",gap:16}}>
      <View style={{width:320}}>
       <Label translate={false} size={15} bold color={p.ink}>Gallery Grid Layout</Label>
       <Label translate={false} size={11} color={p.muted}>Media cards per screen. Applies immediately.</Label>
      </View>
      <View style={{flexDirection:"row",gap:8}}>
       {galleryGridLayouts.map((preset,gi)=>{
        const key=`settings-gallery-grid-${preset.id}`;
        const chosen=preferences.galleryGridLayout===preset.id,active=focusedKey===key;
        return <Button key={preset.id} p={p} focusKey={key} label={`Gallery grid ${preset.label}`} onPress={()=>{playTone(cue.key);update({galleryGridLayout:preset.id});}}
         nextFocusLeft={gi===0?"settings-layout":`settings-gallery-grid-${galleryGridLayouts[gi-1].id}`}
         nextFocusRight={gi===galleryGridLayouts.length-1?key:`settings-gallery-grid-${galleryGridLayouts[gi+1].id}`}
         nextFocusUp={gi<2?"settings-coverstats-always":"settings-coverstats-focus"}
         nextFocusDown={gi<2?"settings-library-layout-prev":"settings-library-layout-next"}
         style={{height:38,width:89,paddingLeft:4,paddingRight:4,justifyContent:"center",borderRadius:cardRadius(preferences.cardShape,10),backgroundColor:active?p.accent:chosen?p.soft:p.bg,borderWidth:chosen||active?2:1,borderColor:active?p.ink:chosen?p.accent:p.line,gap:4}}>
         <Label translate={false} size={13} bold={chosen||active} color={active?p.onAccent:chosen?p.accent:p.ink}>{preset.label}</Label>
        </Button>;
       })}
      </View>
     </View>
     {(()=>{
      const libIdx=Math.max(0,libraryLayouts.findIndex(l=>l.id===preferences.libraryLayout));
      const libCur=libraryLayouts[libIdx];
      const stepLib=(delta:number)=>{
       playTone(cue.key);
       const next=libraryLayouts[(libIdx+delta+libraryLayouts.length)%libraryLayouts.length];
       update({libraryLayout:next.id});
      };
      const prevActive=focusedKey==="settings-library-layout-prev";
      const nextActive=focusedKey==="settings-library-layout-next";
      return <View style={{flexDirection:"row",alignItems:"center",justifyContent:"space-between",gap:16}}>
       <View style={{width:320}}>
        <Label translate={false} size={15} bold color={p.ink}>Library Layout</Label>
        <Label translate={false} size={11} color={p.muted}>{libCur.subtitle} · {libIdx+1} / {libraryLayouts.length}</Label>
       </View>
       <View style={{flexDirection:"row",alignItems:"center",gap:8,width:382}}>
        <Button p={p} focusKey="settings-library-layout-prev" label="Previous library layout" onPress={()=>stepLib(-1)}
         nextFocusLeft="settings-layout" nextFocusRight="settings-library-layout-next" nextFocusUp="settings-gallery-grid-2x2" nextFocusDown="settings-library-layout-prev"
         style={{height:38,width:46,paddingLeft:0,paddingRight:0,justifyContent:"center",borderRadius:cardRadius(preferences.cardShape,10),backgroundColor:prevActive?p.accent:p.bg,borderWidth:prevActive?2:1,borderColor:prevActive?p.ink:p.line}}>
         <Icon name="left" size={16} color={prevActive?p.onAccent:p.ink}/>
        </Button>
        <View style={{flex:1,height:38,borderRadius:cardRadius(preferences.cardShape,10),backgroundColor:p.soft,borderWidth:1,borderColor:p.accent,alignItems:"center",justifyContent:"center",paddingLeft:8,paddingRight:8}}>
         <Label translate={false} size={13} bold color={p.accent} lines={1}>{libCur.name}</Label>
        </View>
        <Button p={p} focusKey="settings-library-layout-next" label="Next library layout" onPress={()=>stepLib(1)}
         nextFocusLeft="settings-library-layout-prev" nextFocusRight="settings-library-layout-next" nextFocusUp="settings-gallery-grid-4x4" nextFocusDown="settings-library-layout-next"
         style={{height:38,width:46,paddingLeft:0,paddingRight:0,justifyContent:"center",borderRadius:cardRadius(preferences.cardShape,10),backgroundColor:nextActive?p.accent:p.bg,borderWidth:nextActive?2:1,borderColor:nextActive?p.ink:p.line}}>
         <Icon name="right" size={16} color={nextActive?p.onAccent:p.ink}/>
        </Button>
       </View>
      </View>;
     })()}
    </View>
   </Box>
  </Panel>}
  {section==="github"&&<Panel w={998} h={585} p={p}>
   <Box x={26} y={23} w={946}><Label size={30} bold color={p.ink}>GitHub</Label></Box>
   <Panel x={24} y={77} w={414} h={484} p={p}>
    <Box x={24} y={30} w={366}>
     <Label size={25} bold color={p.ink}>Play Hub no GitHub</Label>
     <Label size={18} color={p.muted} style={{lineHeight:28,marginTop:12}}>Encontre o código-fonte, baixe novas versões e relate problemas.</Label>
     <Label translate={false} size={16} bold color={p.accent} style={{marginTop:24}}>flamer-xo/PlayHub-PS5</Label>
     <Label translate={false} size={15} color={p.muted} style={{marginTop:8}}>Made with ❤ by flamer</Label>
    </Box>
   </Panel>
   <Panel x={454} y={77} w={520} h={484} p={p}>
    <Box x={22} y={16} w={476}><Label size={20} bold color={p.ink} style={{textAlign:"center"}}>Escaneie para abrir</Label></Box>
    <Box x={75} y={54} w={370} h={370} c="#FFFFFF" style={{borderRadius:14,overflow:"hidden"}}>
     <Image source={githubQr} resizeMode="contain" style={{width:370,height:370}}/>
    </Box>
    <Box x={22} y={434} w={476}><Label translate={false} size={18} bold color={p.accent} style={{textAlign:"center"}}>github.com/flamer-xo/PlayHub-PS5</Label></Box>
   </Panel>
  </Panel>}
  {section==="hidden"&&<Panel w={998} h={585} p={p}>
   <Box x={24} y={22} w={950}>
    <Label size={23} bold color={p.ink}>Jogos ocultos</Label>
    <Label size={15} color={p.muted} style={{marginTop:4}}>Ficam fora da coleção, das estatísticas e das memórias. Restaure para mostrar novamente.</Label>
   </Box>
   {shown.map((id,i)=><Box key={"bg-"+id} x={24} y={98+i*90} w={950} h={80} c={p.bg} style={{borderRadius:12,borderWidth:1,borderColor:p.line}}/>)}
   {(()=>{
    const focusedHidden=shown.findIndex(id=>focusedKey===restoreKey(id));
    return <Slide rect={{x:24,y:98+Math.max(0,focusedHidden)*90,width:950,height:80}} radius={12} color={p.accent} layer={1} visible={focusedHidden>=0}/>;
   })()}
   {shown.map((id,i)=>{
    const game=games.find(g=>g.id===id);
    const key=restoreKey(id);
    const active=focusedKey===key;
    return <Box key={id} x={24} y={98+i*90} w={950} h={80} style={{zIndex:2}}>
     <Button p={p} focusKey={key} label={`Mostrar novamente ${game?.title??id}`} nextFocusLeft="settings-hidden" nextFocusRight={key}
      nextFocusUp={i>0?restoreKey(shown[i-1]):key} nextFocusDown={i+1<shown.length?restoreKey(shown[i+1]):hiddenPager??key}
      onPress={()=>{
       const nextHidden=hidden.filter(item=>item!==id);
       if(!nextHidden.length){
        pendingHiddenFocus.current="settings-hidden";
        setHiddenPage(0);
       }else{
        const globalTarget=Math.min(page*4+i,nextHidden.length-1);
        const nextPage=Math.floor(globalTarget/4);
        pendingHiddenFocus.current=restoreKey(nextHidden[globalTarget]);
        if(nextPage!==hiddenPage)setHiddenPage(nextPage);
       }
       playSectionTone(cue.record);
       update({hiddenGames:preferences.hiddenGames.filter(item=>item!==id)});
      }} style={{height:80,width:950,padding:8,gap:16,backgroundColor:"transparent",borderWidth:0}}>
      {game?<Artwork game={game} width={64} height={64}/>:<View style={{width:64,height:64,borderRadius:10,backgroundColor:"#293A50",alignItems:"center",justifyContent:"center"}}><Icon name="game" color="#B7C9DD" size={36}/></View>}
      <View style={{flex:1,gap:5}}><Label translate={false} size={18} bold color={active?"#FFFFFF":p.ink} lines={2}>{game?.title??id}</Label></View>
      <View style={{flexDirection:"row",gap:8,alignItems:"center",paddingRight:12}}><Label size={16} bold color={active?"#FFFFFF":p.accent}>Restaurar</Label><Icon name="right" color={active?"#FFFFFF":p.accent} size={17}/></View>
     </Button>
    </Box>;
   })}
   {!hidden.length?<Box x={24} y={106} w={950} h={146} c={p.bg} style={{borderColor:p.line,borderWidth:1,borderRadius:14,padding:22,gap:10}}><Icon name="bookmark" color={p.accent} size={24}/><Label size={21} bold color={p.ink}>Nenhum jogo oculto.</Label></Box>:null}
   {count>1?<Box x={24} y={475} w={950}><View style={{flexDirection:"row",alignItems:"center",gap:16}}>
    <Button p={p} focusKey="settings-hidden-previous" focusable={page>0} label="Jogos ocultos anteriores"
     nextFocusLeft="settings-hidden" nextFocusRight={page<count-1?"settings-hidden-next":"settings-hidden-previous"} nextFocusUp={restoreKey(shown[shown.length-1])} nextFocusDown="settings-hidden-previous"
     onPress={()=>{if(page>0){if(page===1)focus("settings-hidden");setHiddenPage(page-1);}}}><Icon name="left" size={20} color={page>0?p.accent:p.muted}/></Button>
    <Label size={15} color={p.muted}>{page+1}/{count}</Label>
    <Button p={p} focusKey="settings-hidden-next" focusable={page<count-1} label="Próximos jogos ocultos"
     nextFocusLeft={page>0?"settings-hidden-previous":"settings-hidden"} nextFocusRight="settings-hidden-next" nextFocusUp={restoreKey(shown[shown.length-1])} nextFocusDown="settings-hidden-next"
     onPress={()=>{if(page<count-1){if(page===count-2)focus("settings-hidden");setHiddenPage(page+1);}}}><Icon name="right" size={20} color={page<count-1?p.accent:p.muted}/></Button>
   </View></Box>:null}
  </Panel>}
  </Box>
     <Box x={292} y={651} w={998}>
      <View style={{flexDirection:"row",alignItems:"center",justifyContent:"flex-end",gap:5}}>
       <Label translate={false} size={16} color={p.muted}>Made with ❤ by flamer</Label>
      </View>
     </Box>
 </FocusScope>;
}

function VolumeRow({p,level,onPress,rowHeight=104}:{p:Colors;level:number;onPress:()=>void;rowHeight?:number}){
 const {focusedKey}=useFocus();
 const active=focusedKey==="settings-volume";
 const ink=active?"#FFFFFF":p.ink,muted=active?"#E9F2FF":p.muted;
 return <Button p={p} focusKey="settings-volume" label="Volume" onPress={onPress}
  nextFocusLeft="settings-volume" nextFocusRight="settings-volume" nextFocusUp="settings-sound" nextFocusDown="settings-holiday"
  style={{height:rowHeight,paddingLeft:18,paddingRight:18,gap:16,backgroundColor:"transparent",borderWidth:0,zIndex:2}}>
  <View style={{width:50,height:50,borderRadius:12,backgroundColor:p.soft,alignItems:"center",justifyContent:"center"}}><Icon name="activity" size={25} color={p.accent}/></View>
  <View style={{flex:1,gap:6}}>
   <Label size={21} bold color={ink}>Volume</Label>
   <Label size={16} color={muted} lines={2}>Use ← e → para ajustar a intensidade dos sons.</Label>
  </View>
  <View style={{flexDirection:"row",alignItems:"center",gap:10}}>
   <Icon name="left" size={18} color={level>1?(active?"#FFFFFF":p.accent):(active?"#FFFFFF55":p.line)}/>
   <View style={{flexDirection:"row",alignItems:"center",gap:5}}>
    {[1,2,3,4,5,6,7,8,9,10].map(step=>{
     const filled=step<=level;
     return <View key={step} style={{
      width:14,
      height:12+step*2,
      borderRadius:4,
      backgroundColor:filled?(active?"#FFFFFF":p.accent):(active?"#FFFFFF3D":p.soft),
     }}/>;
    })}
   </View>
   <Icon name="right" size={18} color={level<10?(active?"#FFFFFF":p.accent):(active?"#FFFFFF55":p.line)}/>
  </View>
 </Button>;
}

function SettingToggle({p,id,icon,title,description,enabled,change,section,up=id,down=id,rowHeight=104}:{
 p:Colors;id:string;icon:string;title:string;description:string;enabled:boolean;change:()=>void;section:string;up?:string;down?:string;rowHeight?:number;
}){
 const {focusedKey}=useFocus();
 const active=focusedKey===id;
 const ink=active?"#FFFFFF":p.ink,muted=active?"#E9F2FF":p.muted;
 const state=enabled?"Ativada":"Desativada";
 return <Button p={p} focusKey={id} label={title+" · "+state} onPress={change}
  nextFocusLeft={`settings-${section}`} nextFocusRight={id} nextFocusUp={up} nextFocusDown={down}
  style={{height:rowHeight,paddingLeft:18,paddingRight:18,gap:16,backgroundColor:"transparent",borderWidth:0,zIndex:2}}>
  <View style={{width:50,height:50,borderRadius:12,backgroundColor:p.soft,alignItems:"center",justifyContent:"center"}}><Icon name={icon} size={25} color={p.accent}/></View>
  <View style={{flex:1,gap:6}}>
   <Label size={21} bold color={ink}>{title}</Label>
   <Label size={16} color={muted} lines={2}>{description}</Label>
  </View>
  <Label size={15} color={active?ink:enabled?p.accent:muted}>{state}</Label>
  <View style={{width:54,height:30,backgroundColor:active?(enabled?"#164B9A":"#FFFFFF42"):enabled?p.accent:p.soft,borderRadius:15,borderWidth:1,borderColor:active?"#FFFFFFC8":enabled?p.accent:p.line}}>
   <Box x={enabled?26:4} y={4} w={20} h={20} c={enabled||active?"#FFFFFF":p.muted} style={{borderRadius:10}}/>
  </View>
 </Button>;
}
