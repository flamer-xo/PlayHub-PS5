import {translate} from "./i18n";
import type {ReactNode} from "react";
import {View,useFocus} from "@ps5-react/core";
import {Box,Label} from "./ui";
import type {Colors} from "./ui";

export type SelectionRect={x:number;y:number;width:number;height:number};
// The scene uses 1600 px, while Motion renderers take 1280-wide offsets.
export const motionOffset=(n:number)=>n*1280/1600;

// Deterministic 1:1 snap highlight: zero tweening or intermediate frames that
// could stall halfway between rows or straddle adjacent items on the compositor.
export function Slide({rect,radius=0,color,border,borderWidth=2,visible=true,layer=0}:{
 rect:SelectionRect;radius?:number;color:string;border?:boolean;borderWidth?:number;visible?:boolean;layer?:number;
}){
 const {x,y,width,height}=rect;
 if(!visible)return null;
 return <Box x={x} y={y} w={width} h={height} style={{pointerEvents:"none",zIndex:layer,borderRadius:radius,
  ...(border?{borderWidth,borderColor:color}:{backgroundColor:color})}}/>;
}

type Directional={nextFocusLeft?:string;nextFocusRight?:string;nextFocusUp?:string;nextFocusDown?:string};
export type Choice={id:string;label:string;width:number;literal?:boolean;activate:()=>void;onFocus?:()=>void;navigation?:Directional;render?:(ink:string,active:boolean)=>ReactNode};
export function SelectionRail({p,choices,selected,height=44,gap=8,radius=10,vertical=false,showConfirmed=false,focusOnly=false,distinctFocus=false}:{
 p:Colors;choices:Choice[];selected?:string;height?:number;gap?:number;radius?:number;vertical?:boolean;showConfirmed?:boolean;focusOnly?:boolean;distinctFocus?:boolean;
}){
 const {focusedKey}=useFocus();
 const focused=choices.find(c=>c.id===focusedKey);
 const active=focused??(focusOnly||distinctFocus?undefined:choices.find(c=>c.id===selected));
 let offset=0;
 const cells=choices.map(c=>{
  const rect={x:vertical?0:offset,y:vertical?offset:0,width:c.width,height};
  offset+=(vertical?height:c.width)+gap;
  return {...c,rect};
 });
 const target=cells.find(c=>c.id===active?.id);
 return <View style={{width:vertical?Math.max(0,...cells.map(c=>c.width)):Math.max(0,offset-gap),height:vertical?Math.max(0,offset-gap):height}}>
  {cells.map(({id,rect})=>{
   const inactiveSelected=distinctFocus&&!focused&&id===selected;
   return <Box key={id} x={rect.x} y={rect.y} w={rect.width} h={height} c={inactiveSelected?p.banner:p.soft} style={{borderRadius:radius,...(inactiveSelected?{borderWidth:1,borderColor:p.accent}:{})}}/>;
  })}
  {target?<Slide rect={target.rect} radius={radius} color={p.accent}/>:null}
  {cells.map((c,i)=>{
   const prev=cells[i-1]?.id??c.id,next=cells[i+1]?.id??c.id;
   const inactiveSelected=distinctFocus&&!focused&&c.id===selected;
   const ink=c.id===active?.id?"#FFFFFF":inactiveSelected?p.accent:p.ink;
   const defaultNavigation=vertical?{nextFocusUp:prev,nextFocusDown:next}:{nextFocusLeft:prev,nextFocusRight:next};
   return <View key={c.id} focusable focusKey={c.id} onFocus={c.onFocus} onPress={c.activate}
    accessibilityLabel={c.literal?c.label:translate(c.label)} {...defaultNavigation} {...c.navigation}
    style={{position:"absolute",left:c.rect.x,top:c.rect.y,width:c.width,height,paddingLeft:10,paddingRight:10,
     alignItems:"center",justifyContent:"center",backgroundColor:"transparent"}}>
    {showConfirmed&&c.id===selected?<Box x={c.width/2-12} y={height-6} w={24} h={3} c={c.id===active?.id?"#FFFFFF":p.accent} style={{borderRadius:2,pointerEvents:"none"}}/>:null}
    {c.render?c.render(ink,c.id===active?.id):<Label translate={!c.literal} size={16} bold={c.id===active?.id||inactiveSelected} color={ink} lines={1} style={{width:c.width-20,textAlign:"center"}}>{c.label}</Label>}
   </View>;
  })}
 </View>;
}
