import {memo,useEffect,useRef,useState} from "react";
import {FocusScope,Image,View,useFocus} from "@ps5-react/core";
import qrcode from "qrcode-generator";
import {cue,isWebAddress,playSectionTone,playTone,useExperience} from "./experience";
import {Box,Button,Icon,Label,Panel,type Colors} from "./ui";
import {TrofyMark} from "./brand";
import {language} from "./i18n";

const qrLifetimeMs=90_000;

const PairingCode=memo(function PairingCode({url,color}:{url:string;color:string}) {
 const [source,setSource]=useState<string|null>();
 useEffect(()=>{
  try{
   const qr=qrcode(0,"H");
   qr.addData(url);
   qr.make();
   const side=qr.getModuleCount();
   let modules="";
   for(let row=0;row<side;row++)for(let column=0;column<side;column++)modules+=qr.isDark(row,column)?"1":"0";
   setSource(globalThis.__trofyWeb?.qrImage(side,modules)??null);
  }catch{setSource(null);}
 },[url]);
 if(source===null)return <Label size={16} color={color}>QR indisponível. Use o endereço e o PIN.</Label>;
 return source?<View style={{width:390,height:390}}>
   <Image source={source} resizeMode="contain" style={{width:390,height:390}}/>
   <Box x={168} y={168} w={54} h={54} c="#FFFFFF" style={{alignItems:"center",justifyContent:"center",borderRadius:10}}>
    <View style={{width:44,height:44,alignItems:"center",justifyContent:"center",backgroundColor:"#0B2E82",borderRadius:8}}><TrofyMark size={37}/></View>
   </Box>
  </View>:null;
});

const padRows=[
 ["1","2","3"],
 ["4","5","6"],
 ["7","8","9"],
 ["clear","0","back"],
] as const;

export function PinEditorModal({p,close}:{p:Colors;close:()=>void}){
 const {preferences,update}=useExperience();
 const {focus,focusedKey}=useFocus();
 const web=preferences.web;
 const [pinDraft,setPinDraft]=useState(()=>web?.pin??"");
 const bridge=globalThis.__trofyWeb;

 useEffect(()=>{focus("pin-key-5");},[focus]);

 function closeModal(){
  playSectionTone(cue.back);
  close();
  focus("settings-web-pin");
 }
 function randomPin(){
  playTone(cue.key);
  const next=bridge?.pin();
  if(next&&/^[0-9]{6}$/.test(next)){setPinDraft(next);return;}
  setPinDraft(String(Math.floor(100000+Math.random()*900000)));
 }
 function savePin(){
  if(!/^[0-9]{6}$/.test(pinDraft))return;
  playTone(cue.record);
  update({web:{enabled:true,automatic:true,pin:pinDraft}});
  close();
  focus("settings-web-pin");
 }
 function pressPad(key:string){
  if(key==="clear"){playTone(cue.erase);setPinDraft("");return;}
  if(key==="back"){playTone(cue.erase);setPinDraft(v=>v.slice(0,-1));return;}
  playTone(cue.key);
  setPinDraft(v=>v.length<6?v+key:v);
 }

 const canSavePin=/^[0-9]{6}$/.test(pinDraft);

 return <Box w={1600} h={900} c="#0812249E" style={{zIndex:16}}>
  <FocusScope autoFocus trap onBack={()=>{closeModal();return true;}} onAction={()=>true}>
   <Box x={510} y={175} w={580} h={550} c={p.card} style={{borderRadius:16,borderWidth:1,borderColor:p.line,paddingTop:26,paddingBottom:26,paddingLeft:30,paddingRight:30,justifyContent:"space-between"}}>
    <View>
     <View style={{flexDirection:"row",alignItems:"center",gap:10}}>
      <View style={{width:26,height:26,borderRadius:7,backgroundColor:"#0B2E82",alignItems:"center",justifyContent:"center"}}><TrofyMark size={16}/></View>
      <View style={{flexDirection:"row",alignItems:"center",gap:6}}>
       <Label translate={false} size={12} bold color={p.muted} style={{letterSpacing:1.4}}>PLAY HUB</Label>
       <Label translate={false} size={12} bold color={p.muted}>·</Label>
       <Label size={12} bold color={p.muted} style={{letterSpacing:1.4}}>Acesso web</Label>
      </View>
     </View>
     <Label size={26} bold color={p.ink} style={{marginTop:12}}>Alterar PIN de acesso</Label>
     <Label size={15} color={p.muted} lines={2} style={{marginTop:4}}>Escolha 6 dígitos ou gere um novo PIN aleatório.</Label>
     <View style={{flexDirection:"row",gap:10,marginTop:16}}>
      {[0,1,2,3,4,5].map(i=>{
       const filled=i<pinDraft.length,current=i===pinDraft.length;
       return <View key={i} style={{flex:1,height:58,borderRadius:12,borderWidth:2,borderColor:current?p.accent:p.line,backgroundColor:current?p.banner:p.bg,alignItems:"center",justifyContent:"center"}}>
        <Label translate={false} size={28} bold color={filled?p.ink:p.muted}>{pinDraft[i]??"•"}</Label>
       </View>;
      })}
     </View>
     <View style={{gap:8,marginTop:14}}>
      {padRows.map((row,r)=><View key={r} style={{flexDirection:"row",gap:8}}>
       {row.map((key,c)=>{
        const id=`pin-key-${key}`;
        const isFocused=focusedKey===id;
        const up=r>0?`pin-key-${padRows[r-1][c]}`:id;
        const down=r<padRows.length-1?`pin-key-${padRows[r+1][c]}`:(c===0?"pin-action-random":c===1?"pin-action-cancel":"pin-action-save");
        const left=c>0?`pin-key-${row[c-1]}`:id;
        const right=c<row.length-1?`pin-key-${row[c+1]}`:id;
        const util=key==="clear"||key==="back";
        const text=key==="clear"?"Limpar":key==="back"?"Apagar":key;
        return <View key={key} style={{flex:1,borderRadius:11,borderWidth:2,borderColor:isFocused?"#082F6D":"transparent"}}>
         <Button p={p} focusKey={id} label={text} pressScale={.96} onPress={()=>pressPad(key)}
          nextFocusUp={up} nextFocusDown={down} nextFocusLeft={left} nextFocusRight={right}
          style={{height:44,paddingTop:0,paddingBottom:0,borderRadius:9,borderWidth:1,justifyContent:"center",backgroundColor:isFocused?p.accent:util?p.soft:p.card,borderColor:isFocused?p.accent:p.line}}>
          <Label translate={util} size={util?15:20} bold color={isFocused?"#FFFFFF":p.ink}>{text}</Label>
         </Button>
        </View>;
       })}
      </View>)}
     </View>
    </View>
    <View style={{flexDirection:"row",gap:10}}>
     {([
      ["pin-action-random","Gerar aleatório",randomPin,"pin-key-clear","pin-action-random","pin-action-cancel",true],
      ["pin-action-cancel","Cancelar",closeModal,"pin-key-0","pin-action-random","pin-action-save",true],
      ["pin-action-save","Salvar PIN",savePin,"pin-key-back","pin-action-cancel","pin-action-save",canSavePin],
     ] as const).map(([id,label,action,up,left,right,enabled])=>{
      const isFocused=focusedKey===id;
      return <View key={id} style={{flex:1,borderRadius:12,borderWidth:2,borderColor:isFocused?"#082F6D":"transparent"}}>
       <Button p={p} focusKey={id} label={label} pressScale={.97} onPress={enabled?action:()=>{}}
        nextFocusUp={up} nextFocusDown={id} nextFocusLeft={left} nextFocusRight={right}
        style={{height:46,paddingTop:0,paddingBottom:0,borderRadius:10,borderWidth:1,justifyContent:"center",opacity:enabled?1:0.45,backgroundColor:isFocused?p.accent:id==="pin-action-random"?p.soft:p.card,borderColor:isFocused?p.accent:p.line}}>
        <Label size={15} bold color={isFocused?"#FFFFFF":p.ink}>{label}</Label>
       </Button>
      </View>;
     })}
    </View>
   </Box>
  </FocusScope>
 </Box>;
}

export function WebSettings({p,onOpenPinEditor}:{p:Colors;onOpenPinEditor?:()=>void}){
 const {preferences,update,retrySave,stored,saving}=useExperience();
 const {focusedKey}=useFocus();
 const web=preferences.web;
 const [result,setResult]=useState("");
 const [now,setNow]=useState(Date.now);
 const initialValidTicket=web?.ticket&&web.expires&&Date.now()<web.expires-15_000?web.ticket:"";
 const [activeTicket,setActiveTicket]=useState(initialValidTicket);
 const displayedTicket=useRef(initialValidTicket);
 const lastPin=useRef(web?.pin??"");
 if(web?.pin&&web.pin!==lastPin.current){lastPin.current=web.pin;displayedTicket.current="";}
 const expiresRef=useRef(0);
 expiresRef.current=web?.expires??0;
 const bridge=globalThis.__trofyWeb;

 useEffect(()=>{
  const refresh=()=>{
   const next=bridge?.status()??"";
   setResult(prev=>prev===next?prev:next);
   const t=Date.now();
   if(!expiresRef.current||t>=expiresRef.current-15_000)setNow(t);
  };
  refresh();
  const timer=setInterval(refresh,500);
  return ()=>clearInterval(timer);
 },[bridge]);

 // If initial preference save failed during busy startup, retry automatically while this screen is open.
 useEffect(()=>{
  if(stored||saving||!web?.pin)return;
  const timer=setInterval(()=>retrySave(),2500);
  return ()=>clearInterval(timer);
 },[stored,saving,web?.pin,retrySave]);

 useEffect(()=>{
  if(!bridge||!stored||!web?.pin)return;
  if(!isWebAddress(bridge.status()))bridge.start();
  const timer=setInterval(()=>{if(!isWebAddress(bridge.status()))bridge.start();},4000);
  return ()=>clearInterval(timer);
 },[bridge,stored,web?.pin]);

 const address=isWebAddress(result)?result:"";
 const needsTicket=!web?.ticket||web.ticket!==displayedTicket.current||!web.expires||now>=web.expires-15_000;
 const currentTicket=web?.ticket&&web.ticket===displayedTicket.current?web.ticket:(displayedTicket.current||"");

 useEffect(()=>{
  if(!web||!stored||!address||!needsTicket||!bridge)return;
  const ticket=bridge.ticket();
  if(/^[a-f0-9]{32}$/.test(ticket)&&ticket!==displayedTicket.current){
   displayedTicket.current=ticket;
   update({web:{...web,ticket,expires:Date.now()+qrLifetimeMs}});
  }
 },[web,stored,address,needsTicket,bridge,update,now]);

 useEffect(()=>{
  if(!address){setActiveTicket("");return;}
  if(stored&&currentTicket&&web?.ticket===currentTicket){
   setActiveTicket(prev=>prev===currentTicket?prev:currentTicket);
  }
 },[address,stored,currentTicket,web?.ticket]);

 const webLanguage=language();
 const qr=address&&activeTicket?address+"/#pair="+activeTicket+"&lang="+webLanguage:"";
 const refreshFocused=focusedKey==="settings-web-refresh";
 const pinFocused=focusedKey==="settings-web-pin";
 const canRefresh=Boolean(bridge&&web?.pin);
 const status=address?"Na mesma rede, abra este endereço no navegador."
  :result==="WEB:RESTART_REQUIRED"?"Reinicie o PS5 para carregar o serviço atualizado."
  :result==="WEB:NO_LAN"?"Conecte o PS5 ao Wi-Fi ou à rede por cabo."
  :bridge?"Conectando à rede local…":"Acesso web indisponível nesta sessão.";

 return <>
  <Label size={30} bold color={p.ink}>Acesso web</Label>
  <Label size={16} color={p.muted} style={{marginTop:4}}>Abra sua coleção em outro aparelho na mesma rede local.</Label>
  <Panel y={72} w={424} h={500} p={p}>
   <Box x={24} y={24} w={376}>
    <Label size={21} bold color={p.ink}>Endereço na rede local</Label>
    <Label translate={false} size={30} bold color={p.accent} style={{marginTop:6}}>{address||"—"}</Label>
    <Label size={16} color={p.muted} style={{marginTop:6}}>{status}</Label>
    <Label size={21} bold color={p.ink} style={{marginTop:26}}>PIN de acesso</Label>
    <Label translate={false} size={44} bold color={p.ink} style={{marginTop:2}}>{web?.pin??"—"}</Label>
    <Label size={15} color={p.muted} style={{marginTop:4}}>{saving?"Salvando no perfil…":stored?"Este PIN permanece o mesmo ao reabrir o Play Hub.":"Aguardando o armazenamento do perfil."}</Label>
   </Box>
   <Box x={24} y={356} w={376} style={{gap:10}}>
    <View style={{borderRadius:12,borderWidth:2,borderColor:refreshFocused?"#082F6D":"transparent"}}>
     <Button p={p} focusKey="settings-web-refresh" label="Atualizar conexão" pressScale={.97}
      onPress={()=>{playTone(cue.key);if(!stored)retrySave();if(canRefresh)bridge?.start();}}
      nextFocusLeft="settings-web" nextFocusRight="settings-web-refresh" nextFocusUp="settings-web-refresh" nextFocusDown="settings-web-pin"
      style={{height:50,justifyContent:"center",borderRadius:10,borderWidth:1,backgroundColor:refreshFocused?p.accent:p.soft,borderColor:refreshFocused?p.accent:p.line}}>
      <Icon name="network" color={refreshFocused?"#FFFFFF":p.ink}/>
      <Label size={17} bold color={refreshFocused?"#FFFFFF":p.ink}>Atualizar conexão</Label>
     </Button>
    </View>
    <View style={{borderRadius:12,borderWidth:2,borderColor:pinFocused?"#082F6D":"transparent"}}>
     <Button p={p} focusKey="settings-web-pin" label="Alterar PIN" pressScale={.97}
      onPress={()=>{playSectionTone(cue.record);onOpenPinEditor?.();}}
      nextFocusLeft="settings-web" nextFocusRight="settings-web-pin" nextFocusUp="settings-web-refresh" nextFocusDown="settings-web-pin"
      style={{height:50,justifyContent:"center",borderRadius:10,borderWidth:1,backgroundColor:pinFocused?p.accent:p.soft,borderColor:pinFocused?p.accent:p.line}}>
      <Icon name="settings" color={pinFocused?"#FFFFFF":p.ink}/>
      <Label size={17} bold color={pinFocused?"#FFFFFF":p.ink}>Alterar PIN</Label>
     </Button>
    </View>
   </Box>
  </Panel>
  <Panel x={444} y={72} w={554} h={500} p={p}>
   <Box x={20} y={20} w={514} style={{alignItems:"center"}}>
    <Label size={22} bold color={p.ink}>Acesso pelo celular</Label>
    {qr?<View style={{marginTop:10,gap:8,alignItems:"center"}}>
      <PairingCode url={qr} color={p.muted}/>
      <Label size={15} color={p.muted}>Escaneie o QR Code para entrar direto.</Label>
     </View>
     :<Label size={17} color={p.muted} style={{marginTop:12}}>O QR Code aparece assim que a conexão estiver pronta.</Label>}
   </Box>
  </Panel>
 </>;
}
