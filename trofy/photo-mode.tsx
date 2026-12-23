import {useEffect,useLayoutEffect,useRef,useState} from "react";
import {FocusScope,Image,Path,Svg,View,useFocus,useNavigationEvents} from "@ps5-react/core";
import type {Game} from "./model";
import type {Snapshot} from "./startup";
import {gameHours,percent} from "./model";
import {useCollectionPage} from "./collection-pages";
import {useOriginalArtState} from "./original-art";
import {photoHighlights} from "./photo-data";
import {adjustPhotoFrame,initialPhotoFraming,photoImageFrame} from "./photo-framing";
import {photoStyles} from "./preferences";
import {useExperience,useNavigationSound} from "./experience";
import {art} from "./art";
import {Box,Button,Icon,Label,Progress,TrophyArtwork,palettes} from "./ui";
import nightFade from "./assets/cinema-night-bottom.png";
import editorialFade from "./assets/photo-editorial-fade.png";

export function PhotoMode({game,s,background,close}:{game:Game;s:Snapshot;background?:string;close:()=>void}){
 const {preferences,update}=useExperience();const style=preferences.photoStyle;const light=style==="ceramic",editorial=style==="editorial";
 const [editing,setEditing]=useState(false);
 const [frames,setFrames]=useState({ceramic:{...initialPhotoFraming},cinematic:{...initialPhotoFraming},editorial:{...initialPhotoFraming}});
 const committed=useRef({ceramic:{...initialPhotoFraming},cinematic:{...initialPhotoFraming},editorial:{...initialPhotoFraming}});
 const framing=frames[style];const {focus,focusedKey}=useFocus();
 useNavigationSound(["photo-"],`${style}:${editing}`,!editing,true);
 function change(action:string){setFrames(old=>({...old,[style]:adjustPhotoFrame(old[style],action)}));}
 function toggleEditing(){if(!editing&&original.pending)return;if(editing)committed.current[style]={...framing};setEditing(!editing);}
 function cancel(){if(editing){setFrames(old=>({...old,[style]:{...committed.current[style]}}));setEditing(false);}else close();}
 function switchStyle(){update({photoStyle:photoStyles[(photoStyles.indexOf(style)+1)%photoStyles.length]});}
 useLayoutEffect(()=>{focus(editing?"photo-edit":"photo-stage");},[editing,focus]);
 useNavigationEvents(e=>{if(editing&&focusedKey?.startsWith("photo-")&&(e.type==="move"||e.type==="blocked")&&e.direction)change(e.direction);});
 const page=useCollectionPage("game",game.id,"",s.mode==="live"&&(!game.custom||game.hasTrophies===true)&&game.detailLoaded===false);
 const found=page.value?.games.find(g=>g.id===game.id);
 const value=found?{...game,...found,minutes:game.minutes,timeKnown:game.timeKnown}:game;
 const {medals,platinum,complete}=photoHighlights(value,page.value?.trophies??s.trophies);
 const localTitle=/^(PPSA|CUSA|CUST)\d{5}$/.test(game.id);
 const bundledBackground=art[`${game.id}_hero` as keyof typeof art];
 const original=useOriginalArtState("background",game.id,!background&&!bundledBackground&&localTitle&&(!game.custom||game.hasBackground!==false));
 const wallpaperSource=background??original.source??bundledBackground;
 const awaitingBackground=!wallpaperSource&&!!original.pending;
 const cover=useOriginalArtState("cover",game.id,!wallpaperSource&&!awaitingBackground&&localTitle);
 const source=wallpaperSource??(awaitingBackground?undefined:cover.source??game.cover??art[`${game.id}_cover` as keyof typeof art]);
 const photoTrophyCount=value.total>0?`${value.earned} / ${value.total}`:"—";
 const [blur]=useState(()=>{try{return globalThis.__trofyArtwork?.blurBackdrop?.()??undefined;}catch{return undefined;}});
 useEffect(()=>()=>{try{globalThis.__trofyArtwork?.clearBackdrop?.();}catch{}},[]);
 const p=light?palettes.blue:palettes.night;
 const wallpaper=!!wallpaperSource;
 const imageWidth=wallpaper?(original.width??800):(cover.width??512),imageHeight=wallpaper?(original.height??450):(cover.height??512);
 const imageAreaHeight=light?530:800;
 const imageFrame=photoImageFrame(imageWidth,imageHeight,450,imageAreaHeight,framing);
 const headline=platinum?"PLATINADO":complete?"COLEÇÃO COMPLETA":"MINHA JORNADA";
 return <Box w={1600} h={900} style={{zIndex:60}}>
  {blur?<Image source={blur} resizeMode="stretch" style={{position:"absolute",left:0,top:0,width:1600,height:900}}/>:null}
  <Box w={1600} h={900} c="#071426B8" style={typeof window!=="undefined"?{backdropFilter:"blur(16px)"}:{}}/>
  <FocusScope autoFocus trap onBack={()=>{cancel();return true;}} onAction={(a:string)=>{
   if(a==="square"){switchStyle();return true;}if(a==="triangle"){toggleEditing();return true;}
   if(editing&&["left","right","up","down","l2","r2"].includes(a)){change(a);return true;}
   return ["confirm","l1","r1","l2","r2","touchpad"].includes(a);
  }}>
   {editing&&source?<>
    <Box w={1600} h={900} style={{overflow:"hidden"}}><Image source={source} resizeMode="stretch" style={{position:"absolute",...imageFrame,left:575+imageFrame.left,top:50+imageFrame.top}}/></Box>
    <Box w={1600} h={900} c="#071426B3"/>
   </>:null}

   <Box x={575} y={50} w={450} h={800} c={light?"#FFFFFF":"#071426"} style={{borderRadius:18,overflow:"hidden"}}>
    {source?<Box w={450} h={imageAreaHeight} style={{overflow:"hidden"}}><Image source={source} resizeMode="stretch" style={{position:"absolute",...imageFrame}}/></Box>:<Box w={450} h={light?530:800} c="#172C43"><Box x={193} y={210}><Icon name="game" size={64} color="#B7C9DD"/></Box></Box>}
    {editorial?<>
     <Image source={editorialFade} resizeMode="stretch" style={{position:"absolute",left:0,top:510,width:450,height:290}}/>
     <Box x={27} y={621} w={306}>
      <View style={{flexDirection:"row",alignItems:"center",gap:11}}>
       <View style={{width:3,height:21,backgroundColor:"#0864F7"}}/>
       <Label size={14} color="#FFFFFF" lines={1} style={{maxWidth:290,letterSpacing:1.5}}>
        {platinum?"PLATINA CONQUISTADA":complete?"COLEÇÃO COMPLETA":"MINHA JORNADA"}
       </Label>
      </View>
     </Box>
     <Box x={27} y={651} w={315}>
      <Label translate={false} size={value.title.length>27?24:34} bold color="#FFFFFF" lines={2}
       style={{width:315,lineHeight:32}}>{value.title}</Label>
     </Box>
     <Box x={27} y={721} w={305}>
      <Label size={16} color="#DCE7F5" lines={1}>
       {photoTrophyCount} troféus · {gameHours(value, preferences.playtimeFormat)}
      </Label>
     </Box>
     <Box x={355} y={668} w={78}>
      <Label size={27} color="#FFFFFF" lines={1} style={{textAlign:"right"}}>
       {value.total>0?`${percent(value)}%`:"—"}
      </Label>
      {value.total>0?<View style={{width:78,height:4,marginTop:10,borderRadius:2,backgroundColor:"#26354B",overflow:"hidden"}}>
       <View style={{width:Math.round(78*percent(value)/100),height:4,borderRadius:2,backgroundColor:"#0864F7"}}/>
      </View>:null}
     </Box>
    </>:light?<>
     <Box y={452} w={450} h={125}><Svg width={450} height={125} viewBox="0 0 450 125"><Path d="M0 0 Q225 158 450 0 V125 H0Z" fill="#FFFFFF"/></Svg></Box>
     <Box y={548} w={450} h={252} c="#FFFFFF"/>
     <Box x={174} y={463} w={102} h={102} c="#FFFFFF" style={{borderRadius:51,alignItems:"center",justifyContent:"center",borderWidth:2,borderColor:"#DFE9F7"}}>
      {platinum?<TrophyArtwork trophy={medals.find(t=>t.tier==="platinum")!} p={p} size={88}/>:<Icon name={complete?"trophy":"game"} color={p.accent} size={56}/>}
     </Box>
     <Box x={20} y={577} w={410}><Label size={platinum||complete?30:39} bold color="#102947" lines={1} style={{textAlign:"center",lineHeight:42}}>{headline}</Label></Box>
     <Box x={22} y={630} w={406}><Label translate={false} size={value.title.length>27?20:24} bold color={p.ink} lines={2} style={{textAlign:"center",lineHeight:27}}>{value.title}</Label></Box>
     <Box x={20} y={692} w={410}><Label size={15} color={p.muted} lines={1} style={{textAlign:"center"}}>{photoTrophyCount} troféus · {gameHours(value, preferences.playtimeFormat)}</Label></Box>
    </>:<>
     <Image source={nightFade} resizeMode="stretch" style={{position:"absolute",left:0,top:290,width:450,height:510}}/>
     <Box x={0} y={0} w={450} h={800}><Svg width={450} height={800} viewBox="0 0 450 800"><Path d="M424 0 H450 V800 H432 Q386 671 420 469 Q465 232 424 0Z" fill="#FFFFFF"/></Svg></Box>
     <Box x={30} y={480} w={370}><Label size={14} color="#C9D9ED" style={{letterSpacing:2}}>{platinum?"PLATINA CONQUISTADA":complete?"COLEÇÃO COMPLETA":"EM JOGO"}</Label><Label translate={false} size={value.title.length>27?24:30} bold color="#FFFFFF" lines={2} style={{lineHeight:36,marginTop:12}}>{value.title}</Label></Box>
     <Box x={30} y={594}><Label size={68} bold color="#FFFFFF" style={{lineHeight:74}}>{value.total?`${percent(value)}%`:"—"}</Label></Box>
     <Box x={30} y={680} w={350}><Progress p={palettes.night} value={percent(value)} width={350}/><Label size={15} color="#DCE7F5" lines={1} style={{marginTop:10}}>{photoTrophyCount} troféus · {gameHours(value, preferences.playtimeFormat)}</Label></Box>
    </>}
    <Box x={light?145:30} y={editorial?754:light?726:730} w={180}><View style={{flexDirection:"row",gap:12,alignItems:"center"}}>{medals.map(t=><TrophyArtwork key={t.id} trophy={t} p={p} size={light?44:38}/>)}</View></Box>
    <Box x={22} y={772} w={406}><View style={{flexDirection:"row",justifyContent:"space-between",alignItems:"center"}}><Label translate={false} size={12} color={light?p.muted:"#DCE7F5"} lines={1} style={{width:250}}>{editorial?"":s.profile}</Label><Label size={17} bold color={light?"#102947":"#FFFFFF"}>Trofy</Label></View></Box>
   </Box>
   <View focusable focusKey={editing?"photo-edit":"photo-stage"} nextFocusLeft={editing?"photo-edit":"photo-stage"} nextFocusRight={editing?"photo-edit":"photo-stage"} nextFocusUp={editing?"photo-edit":"photo-stage"} nextFocusDown={editing?"photo-edit":"photo-stage"} accessibilityLabel="Modo foto: triângulo ajusta ou fixa a imagem" style={{position:"absolute",left:575,top:50,width:450,height:800,...(editorial&&typeof window!=="undefined"?{outline:"none"}:{})}}/>
   <Box x={1088} y={814} w={448}>
    <Label size={16} color="#CFDEEE" lines={1} style={{textAlign:"right"}}>Compartilhe no X com #trofy</Label>
   </Box>
   <Box x={64} y={590} w={350} h={252}>
    <Label size={24} bold color="#FFFFFF">Modo foto</Label>
    <Label size={16} color="#CFDEEE" style={{marginTop:8,marginBottom:12}}>{editing?"Ajuste vendo o pôster no lugar":"Fotografe e compartilhe sua jornada"}</Label>
    {original.pending?<Label size={15} color="#CFDEEE">Preparando papel de parede…</Label>:null}
    <Button p={palettes.night} focusable={false} label="Alterar modelo do pôster" onPress={switchStyle} style={{height:38,padding:0,borderWidth:0,backgroundColor:"transparent"}}><Icon name="square" size={18} color="#FFFFFF"/><Label size={17} color="#FFFFFF">Alterar modelo</Label></Button>
    <Button p={palettes.night} focusable={false} label={editing?"Fixar enquadramento":"Ajustar imagem"} onPress={toggleEditing} style={{height:38,padding:0,borderWidth:0,backgroundColor:"transparent"}}><Label size={17} color="#FFFFFF">△ {editing?"Fixar enquadramento":"Ajustar imagem"}</Label></Button>
    {editing?<><Label size={16} color="#CFDEEE">↑ ↓ ← → Mover · L2 / R2 Zoom</Label><Label size={16} color="#CFDEEE" style={{marginTop:6}}>Zoom {Math.round(framing.zoom*100)}% · 100–200%</Label></>:null}
    <Button p={palettes.night} focusable={false} focusKey="photo-close" label={editing?"Cancelar ajuste":"Fechar Modo foto"} onPress={cancel} style={{height:38,padding:0,borderWidth:0,backgroundColor:"transparent"}}><Label size={17} color="#FFFFFF">○ {editing?"Cancelar ajuste":"Voltar"}</Label></Button>
   </Box>
  </FocusScope>
 </Box>;
}

