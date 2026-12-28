import {useEffect,useLayoutEffect,useRef,useState} from "react";
import {motion} from "@ps5-react/core";
import type {Colors} from "./ui";

declare global {
  var __trofyDisplay: {
    transition(ms:number):void;
    photo(key:string,hud:boolean):void;
    video(key:string):boolean;
    control(action:"pause"|"resume"|"rewind"|"forward"|"stop"|"dismiss"):void;
    playing():boolean;
  } | undefined;
}

// Native takes a snapshot of the previous frame before commit. No inactive
// screens, duplicate focus scopes or old full-size photo leases stay mounted.
export function useSceneFade(key:string,enabled:boolean,ms=160){
  const previous=useRef(key);
  useLayoutEffect(()=>{
    if(previous.current!==key&&enabled)globalThis.__trofyDisplay?.transition(ms);
    previous.current=key;
  },[key,enabled,ms]);
}

// Retire the outgoing row (including its artwork leases) after the 160 ms
// tween. Rapid repeat input is bounded to one extra row at all times.
export function useOutgoingRow(start:number,columns:number,moving:boolean){
  const [settled,setSettled]=useState(start);
  useEffect(()=>{
    if(settled===start)return;
    const timer=setTimeout(()=>setSettled(start),moving?170:0);
    return ()=>clearTimeout(timer);
  },[start,settled,moving]);
  return moving&&settled<start?Math.max(0,start-columns):start;
}

export function Ambient({id,p,moving}:{id:string;p:Colors;moving:boolean}){
  const [color,setColor]=useState(p.accent);
  const [last,setLast]=useState(p.accent);
  useEffect(()=>{
    let timer:ReturnType<typeof setTimeout>|undefined;
    let attempts=0;
    const read=()=>{
      const art=globalThis.__trofyArtwork?.peek?.("cover",id);
      if(!art?.source&&!art?.accent&&!art?.error&&globalThis.__trofyArtwork?.peek&&attempts++<80){
        timer=setTimeout(read,50);
        return;
      }
      const next=art?.accent?"#"+art.accent.toString(16).padStart(6,"0"):p.accent;
      if(next!==color){setLast(color);setColor(next);}
    };
    if(id)read();
    return ()=>clearTimeout(timer);
  },[id,p.accent]);
  const wash=(rgb:string,enter:boolean)=><motion.View key={rgb} initial={{opacity:enter?0:1}}
    animate={{opacity:enter?1:0}} transition={{type:"tween",duration:moving?.25:0,ease:"easeOut"}}
    style={{position:"absolute",top:-340,left:-350,width:1480,height:1150,pointerEvents:"none",
      backgroundGradient:{type:"radial",stops:[{color:rgb+(p.isLight?"19":"32")},{color:rgb+"00",offset:.8}]}}}/>;
  return <>{last!==color&&moving?wash(last,false):null}{wash(color,true)}</>;
}
