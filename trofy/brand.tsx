import {Circle,Path,Svg,View,motion} from "@ps5-react/core";
import {Label} from "./ui";

export function TrofyMark({size=128}:{size?:number}){
 return <Svg width={size} height={size} viewBox="0 0 64 64">
  <Circle cx={32} cy={22} r={14} fill="#0B5ED7"/>
  <Circle cx={32} cy={22} r={11.5} fill="#2196F3"/>
  <Circle cx={28} cy={17} r={3.2} fill="#90E0FF"/>
  <Path d="M24 16H30V22H24Z" fill="none" stroke="#FFFFFF" strokeWidth={1.7} strokeLinejoin="round"/>
  <Path d="M37 15.5L40.6 22H33.4Z" fill="none" stroke="#FFFFFF" strokeWidth={1.7} strokeLinejoin="round"/>
  <Path d="M24.2 25L29.8 30.6M29.8 25L24.2 30.6" fill="none" stroke="#FFFFFF" strokeWidth={1.7} strokeLinecap="round"/>
  <Circle cx={37} cy={27.8} r={2.9} fill="none" stroke="#FFFFFF" strokeWidth={1.7}/>
  <Path d="M13 18C12 31 19 37 26.5 44.5L26.5 52L22 52C19.5 45 14 39 11 26Z" fill="#CBD5E1"/>
  <Path d="M51 18C52 31 45 37 37.5 44.5L37.5 52L42 52C44.5 45 50 39 53 26Z" fill="#94A3B8"/>
  <Path d="M16 26C16.5 34 22 39 28.5 46L28.5 52L25 52C22 45.5 17 40 14 29Z" fill="#E2E8F0"/>
  <Path d="M48 26C47.5 34 42 39 35.5 46L35.5 52L39 52C42 45.5 47 40 50 29Z" fill="#CBD5E1"/>
  <Path d="M28.5 37C30.8 39 33.2 39 35.5 37L34.2 52L29.8 52Z" fill="#7DD3FC"/>
  <Path d="M21 52H43L46 57.5H18Z" fill="#CBD5E1"/>
  <Path d="M19 56H45L46 58.5H18Z" fill="#64748B"/>
 </Svg>;
}
export const PlayHubMark = TrofyMark;
function LoadingRay({side,index,enabled}:{side:number;index:number;enabled:boolean}){
 const angle=(index-1)*28*Math.PI/180;
 const x=side*Math.cos(angle),y=Math.sin(angle);
 const anchor=side<0?673:928;
 return <motion.View
  initial={enabled?{x:-12*x,y:-12*y,opacity:1}:false}
  animate={enabled?{x:84*x,y:84*y,opacity:0}:{x:0,y:0,opacity:.65}}
  transition={{type:"tween",duration:.57,ease:"easeOut"}}
  style={{position:"absolute",left:anchor-60,top:208+index*90,width:120,height:72}}>
   <Svg width={120} height={72} viewBox="0 0 120 72">
    <Path d={`M60 36L${60+52*x} ${36+52*y}`} fill="none" stroke="#FFFFFF" strokeWidth={2} strokeLinecap="round"/>
   </Svg>
 </motion.View>;
}
export function Opening({ready,motionEnabled,showSlogan=true}:{ready:boolean;motionEnabled:boolean;showSlogan?:boolean}){
 return <motion.View initial={{opacity:1}} animate={{opacity:ready?0:1}}
  transition={{type:"tween",duration:motionEnabled?.28:.08,delay:motionEnabled?.57:0}}
  style={{position:"absolute",left:0,top:0,width:1600,height:900,backgroundColor:"#001E63",zIndex:20}}>
  <Svg width={1600} height={900} viewBox="0 0 1600 900" style={{position:"absolute",left:0,top:0}}>
   <Circle cx={800} cy={340} r={900} fill="#00297A"/>
   <Circle cx={800} cy={340} r={660} fill="#00359C"/>
   <Circle cx={800} cy={340} r={460} fill="#0044BD"/>
   <Circle cx={800} cy={340} r={290} fill="#0A58DA"/>
  </Svg>
  {/* Static while data is read. Mount the six one-shot rays only at ready. */}
  {ready&&motionEnabled?[-1,1].flatMap(side=>[0,1,2].map(index=><LoadingRay key={`${side}:${index}`} side={side} index={index} enabled/>)):null}
  <motion.View initial={{scale:1}} animate={{scale:ready&&motionEnabled?1.045:1}}
   transition={{type:"tween",duration:.3,ease:"easeOut"}}
   style={{position:"absolute",left:640,top:174,width:320,height:320}}>
   <PlayHubMark size={320}/>
  </motion.View>
  <View style={{position:"absolute",left:0,top:530,width:1600,alignItems:"center",gap:12}}>
   <Label size={48} bold color="#FFFFFF">Play Hub</Label>
   {showSlogan?<Label size={18} color="#BED0EE">Cada jogo, uma história.</Label>:null}
  </View>
 </motion.View>;
}
