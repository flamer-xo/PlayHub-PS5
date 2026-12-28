import {Image,View,motion,useFocus} from "@ps5-react/core";
import {useExperience} from "./experience";
import {useOriginalArtState} from "./original-art";
import type {Memory} from "./model";
import {art} from "./art";
import {Box,Label,Icon,type Colors} from "./ui";
import {captureTitle} from "./i18n";

export function GalleryCard({memory,p,width,onPress,onFocus,navigation,enabled=true}:{
 memory:Memory;p:Colors;width:number;onPress:()=>void;onFocus?:()=>void;navigation?:Record<string,string>;enabled?:boolean;
}){
 const image=useOriginalArtState("mediaThumb",memory.id,enabled&&!memory.artKey);
 const source=image.source??art[memory.artKey as keyof typeof art];
 const {focusedKey}=useFocus(),{preferences}=useExperience();
 const key="memory-"+memory.id,focused=focusedKey===key,height=width*9/16;
 const sec=Math.floor((memory.durationMs??0)/1000);
 const duration=sec>0?Math.floor(sec/60)+":"+String(sec%60).padStart(2,"0"):"";
 return <View focusable focusKey={key} accessibilityLabel={captureTitle(memory.title)}
   onPress={onPress} onFocus={onFocus} {...navigation} style={{width,height}}>
   <motion.View initial={false} animate={{scale:focused?1.018:1}}
     transition={{type:"tween",duration:preferences.motion?.16:0,ease:"easeOut"}} style={{width,height}}>
    {focused?<Box x={-7} y={-7} w={width+14} h={height+14} c={p.accent+"36"} style={{borderRadius:20}}>
     <Box x={3} y={3} w={width+8} h={height+8} c={p.accent} style={{borderRadius:17}}/>
    </Box>:null}
    {source?<Image source={source} resizeMode="cover" style={{width,height,borderRadius:14}}/>:
      <Box w={width} h={height} c={p.soft} style={{alignItems:"center",justifyContent:"center",borderRadius:14}}>
       <Icon name="image" color={p.muted} size={32}/>
      </Box>}
    {memory.kind==="video"?<Box x={14} y={height-48} w={duration?96:40} h={34} c="#09182DBA"
      style={{borderRadius:17,borderWidth:1,borderColor:"#FFFFFF45",flexDirection:"row",alignItems:"center",justifyContent:"center",gap:6}}>
      <Icon name="play" color="#FFFFFF" size={17}/>
      {duration?<Label translate={false} size={16} bold color="#FFFFFF">{duration}</Label>:null}
    </Box>:null}
   </motion.View>
 </View>;
}
