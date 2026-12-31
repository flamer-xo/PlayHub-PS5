import {Image,View,useFocus} from "@ps5-react/core";
import {useOriginalArtState} from "./original-art";
import {isVideoMemory,type Memory} from "./model";
import {art} from "./art";
import {Box,Label,Icon,type Colors} from "./ui";
import {captureTitle} from "./i18n";

export function GalleryCard({
 memory,
 p,
 width,
 onPress,
 onFocus,
 navigation,
 enabled=true,
 radius=14,
 focusRingPad=7,
 pillScale=1,
}:{
 memory:Memory;
 p:Colors;
 width:number;
 onPress:()=>void;
 onFocus?:()=>void;
 navigation?:Record<string,string>;
 enabled?:boolean;
 radius?:number;
 focusRingPad?:number;
 pillScale?:number;
}){
 const image=useOriginalArtState("mediaThumb",memory.id,enabled&&!memory.artKey);
 const source=image.source??art[memory.artKey as keyof typeof art];
 const {focusedKey}=useFocus();
 const key="memory-"+memory.id;
 const focused=focusedKey===key;
 const height=Math.round(width*9/16);
 const isVideo=isVideoMemory(memory);
 const sec=Math.floor((memory.durationMs??0)/1000);
 const duration=sec>0?Math.floor(sec/60)+":"+String(sec%60).padStart(2,"0"):"";
 const pillH=Math.max(24,Math.round(34*pillScale));
 const pillW=duration?Math.max(66,Math.round(96*pillScale)):Math.max(28,Math.round(40*pillScale));
 const pillPad=Math.max(8,Math.round(14*pillScale));
 const iconSize=Math.max(13,Math.round(17*pillScale));
 const fontSize=pillScale<0.82?12:pillScale<0.92?14:16;
 const innerPad=Math.max(2,Math.round(focusRingPad*0.43));
 return <View focusable focusKey={key} accessibilityLabel={captureTitle(memory.title)}
   onPress={onPress} onFocus={onFocus} {...navigation} style={{width,height}}>
  {focused?<Box x={-focusRingPad} y={-focusRingPad} w={width+focusRingPad*2} h={height+focusRingPad*2} c={p.accent+"36"} style={{borderRadius:radius+focusRingPad-1}}>
   <Box x={innerPad} y={innerPad} w={width+(focusRingPad-innerPad)*2} h={height+(focusRingPad-innerPad)*2} c={p.accent} style={{borderRadius:radius+focusRingPad-innerPad-1}}/>
  </Box>:null}
  {source?<Image source={source} resizeMode="cover" style={{width,height,borderRadius:radius}}/>:
    <Box w={width} h={height} c={p.soft} style={{alignItems:"center",justifyContent:"center",borderRadius:radius}}>
     <Icon name="image" color={p.muted} size={Math.max(24,Math.round(32*pillScale))}/>
    </Box>}
  {isVideo?<Box x={pillPad} y={height-pillH-pillPad} w={pillW} h={pillH} c="#09182DBA"
    style={{borderRadius:Math.round(pillH/2),borderWidth:1,borderColor:"#FFFFFF45",flexDirection:"row",alignItems:"center",justifyContent:"center",gap:Math.max(4,Math.round(6*pillScale))}}>
    <Icon name="play" color="#FFFFFF" size={iconSize}/>
    {duration?<Label translate={false} size={fontSize} bold color="#FFFFFF">{duration}</Label>:null}
  </Box>:null}
 </View>;
}
