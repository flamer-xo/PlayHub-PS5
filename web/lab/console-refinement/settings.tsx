import {SelectionRail,Slide} from "./selection";
import {FocusScope,View,useFocus} from "@ps5-react/core";
import {useState} from "react";
import type {Game} from "../../../trofy/model";
import {Artwork,Box,Button,Icon,Label,Panel} from "../../../trofy/ui";
import type {Colors} from "../../../trofy/ui";
import {useExperience} from "../../../trofy/experience";
import type {LanguagePreference} from "../../../trofy/i18n";
import {WebSettings} from "../../../trofy/web-settings";
const sections=[["language","Idioma","settings"],["web","Acesso web","network"],["controller","Controle","game"],["interface","Interface","image"],["hidden","Jogos ocultos","bookmark"]] as const;

export function Settings({p,diagnostics,games=[]}:{p:Colors;diagnostics:()=>void;games?:Game[]}){
 const {preferences,update,stored,saving}=useExperience();
 const languages:[LanguagePreference,string][]=[["auto","Automático"],["pt-BR","Português (Brasil)"],["en","English"],["es","Español"],["fr","Français"]];
 const [hiddenPage,setHiddenPage]=useState(0);
 const [section,setSection]=useState<(typeof sections)[number][0]>("language");
 const {focus,focusedKey}=useFocus();
 const hidden=preferences.hiddenGames,count=Math.max(1,Math.ceil(hidden.length/4));
 const page=Math.min(hiddenPage,count-1),shown=hidden.slice(page*4,page*4+4);
 const restoreKey=(id:string)=>`restore-${id}`;
 const hiddenPager=page>0?"settings-hidden-previous":count>1?"settings-hidden-next":undefined;
 const right={language:`settings-language-${preferences.language}`,web:"settings-web-refresh",controller:"settings-vibration",interface:"settings-reduced-motion",hidden:shown[0]?`restore-${shown[0]}`:"settings-hidden"};
 return <FocusScope onBack={()=>{
  if(!focusedKey||sections.some(([id])=>focusedKey===`settings-${id}`)||focusedKey==="settings-diagnostics")return false;
  return focus(`settings-${section}`);
 }}>
  <Label size={32} bold color={p.ink}>Configurações</Label>
  <Panel y={60} w={268} h={585} p={p}>
   <Box x={14} y={14} w={240}>
    <SelectionRail p={p} vertical height={62} selected={"settings-"+section} choices={sections.map(([id,title,icon],index)=>({
      id:"settings-"+id,label:title,width:240,onFocus:()=>setSection(id),activate:()=>focus(right[id]),
      navigation:{nextFocusLeft:"settings-"+id,nextFocusRight:right[id],nextFocusDown:index+1<sections.length?"settings-"+sections[index+1][0]:"settings-diagnostics"},
      render:(ink,active)=><View style={{width:216,flexDirection:"row",alignItems:"center",gap:10}}>
       <Icon name={icon} color={active?"#FFFFFF":p.muted}/><Label size={19} bold={active} color={ink} style={{flex:1}}>{title}</Label>
       {active?<Icon name="right" size={16} color={ink}/>:null}
      </View>
    }))}/>
   </Box>
   <Box x={14} y={506} w={240}>
    <Button p={p} focusKey="settings-diagnostics" label="Diagnóstico de leitura" onPress={diagnostics}
     nextFocusUp="settings-hidden" nextFocusLeft="settings-diagnostics" nextFocusDown="settings-diagnostics" nextFocusRight="settings-diagnostics" style={{height:61}}>
     <Icon name="activity" color={p.muted}/><Label size={17} color={p.ink}>Diagnóstico de leitura</Label>
    </Button>
   </Box>
  </Panel>
  <Box x={292} y={60} w={998} h={585}>
  {section==="language"&&<Panel w={998} h={585} p={p}><Box x={26} y={22} w={946}>
   <Label size={27} bold color={p.ink}>Idioma</Label>
   <Label size={16} color={p.muted} style={{marginTop:5}}>Escolha o idioma usado no Play Hub.</Label>
   <View style={{marginTop:22}}>
    <SelectionRail p={p} vertical height={62} selected={"settings-language-"+preferences.language} choices={languages.map(([value,title])=>({
      id:"settings-language-"+value,label:title,width:946,activate:()=>update({language:value}),
      navigation:{nextFocusLeft:"settings-language",nextFocusRight:"settings-language-"+value},
      render:(ink,active)=><View style={{width:910,flexDirection:"row",justifyContent:"space-between",alignItems:"center"}}>
       <Label translate={value==="auto"} size={19} bold={active} color={ink}>{title}</Label>
       {preferences.language===value?<Icon name="check" color={ink} size={20}/>:null}
      </View>
    }))}/>
   </View>
   <Label size={14} color={p.muted} style={{marginTop:26}}>{saving?"Salvando alterações...":stored?"Alterações salvas nesta instalação":"Alterações apenas nesta sessão"}</Label>
  </Box></Panel>}
  {section==="web"&&<WebSettings p={p}/>}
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
   <Box x={26} y={24} w={946}>
    <Label size={27} bold color={p.ink}>Interface</Label>
    <View style={{marginTop:24}}>
     <Box w={946} h={104} c={p.bg} style={{borderRadius:10,borderWidth:1,borderColor:p.line}}/>
     <Slide rect={{x:0,y:0,width:946,height:104}} radius={10} color={p.accent} layer={1} visible={focusedKey==="settings-reduced-motion"}/>
     <SettingToggle p={p} id="settings-reduced-motion" icon="image" title="Reduzir animações" description="Diminui o movimento do teclado e da tela de abertura."
      enabled={!preferences.motion} change={()=>update({motion:!preferences.motion})} section="interface"/>
    </View>
   </Box>
  </Panel>}
  {section==="hidden"&&<Panel w={998} h={585} p={p}>
   <Box x={24} y={22} w={950}>
    <Label size={23} bold color={p.ink}>Jogos ocultos</Label>
    <Label size={15} color={p.muted} style={{marginTop:4}}>Ficam fora da coleção, das estatísticas e das memórias. Restaure para mostrar novamente.</Label>
   </Box>
   {shown.map((id,i)=>{
    const game=games.find(g=>g.id===id);
    const key=restoreKey(id);
    return <Box key={id} x={24} y={98+i*90} w={950} h={80}>
     <Button p={p} focusKey={key} label={`Mostrar novamente ${game?.title??id}`} nextFocusLeft="settings-hidden" nextFocusRight={key}
      nextFocusUp={i>0?restoreKey(shown[i-1]):key} nextFocusDown={i+1<shown.length?restoreKey(shown[i+1]):hiddenPager??key}
      onPress={()=>{focus("settings-hidden");update({hiddenGames:hidden.filter(item=>item!==id)});}} style={{height:80,width:950,padding:8,gap:16,backgroundColor:p.bg,borderColor:p.line}}>
      {game?<Artwork game={game} width={64} height={64}/>:<View style={{width:64,height:64,borderRadius:10,backgroundColor:"#293A50",alignItems:"center",justifyContent:"center"}}><Icon name="game" color="#B7C9DD" size={36}/></View>}
      <View style={{flex:1,gap:5}}><Label translate={false} size={18} bold color={p.ink} lines={2}>{game?.title??id}</Label></View>
      <View style={{flexDirection:"row",gap:8,alignItems:"center",paddingRight:12}}><Label size={16} bold color={p.accent}>Restaurar</Label><Icon name="right" color={p.accent} size={17}/></View>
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
 </FocusScope>;
}

function SettingToggle({p,id,icon,title,description,enabled,change,section,up=id,down=id}:{
 p:Colors;id:string;icon:string;title:string;description:string;enabled:boolean;change:()=>void;section:string;up?:string;down?:string;
}){
 const {focusedKey}=useFocus();
 const active=focusedKey===id;
 const ink=active?"#FFFFFF":p.ink,muted=active?"#E9F2FF":p.muted;
 const state=enabled?"Ativada":"Desativada";
 return <Button p={p} focusKey={id} label={title+" · "+state} onPress={change}
  nextFocusLeft={`settings-${section}`} nextFocusRight={id} nextFocusUp={up} nextFocusDown={down}
  style={{height:104,paddingLeft:18,paddingRight:18,gap:16,backgroundColor:"transparent",borderWidth:0,zIndex:2}}>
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
