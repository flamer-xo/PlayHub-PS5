import { createContext, useContext, useEffect, useRef, useState } from "react";
import {useFocus} from "@ps5-react/core";
import type { ReactNode } from "react";
import {normalizePreferences} from "./preferences";
import type {Preferences} from "./preferences";
import {setLanguagePreference} from "./i18n";
export const tones=["Plim","Toque","Clique","Estalo","Cristal"];
export const pulses=[{name:"Pluma",weak:6,ms:35,count:1},{name:"Toque",weak:9,ms:40,count:1},{name:"Pulso",weak:12,ms:45,count:1},{name:"Duplo",weak:10,ms:24,count:2},{name:"Trio",weak:14,ms:20,count:3}];
declare global {var __trofyFeedback:{tone(index:number):boolean;photoOpen?():boolean;refreshText?():void;pulse(index:number):boolean;vibration?(enabled:boolean):void;volume?(scale:number):void;music?(enabled:boolean):void;holiday?(enabled:boolean):void;takeShake?():number;light(title:string,enabled:boolean):boolean;readPreferences():string;savePreferences(value:string):boolean;storageReady?():boolean;preferencesState?():number;squareHold?(enabled:boolean,haptics?:boolean):void;squareHoldEnabled?():boolean;holdPulse?(progress:number):void}|undefined;}
declare global {var __trofyWeb:{start():void;prepare?():void;status():string;ticket():string;pin():string;qrImage(side:number,modules:string):string|null}|undefined;}
export const isWebAddress=(value:string)=>/^http:\/\/(\d{1,3}\.){3}\d{1,3}:9111$/.test(value);
const defaults=normalizePreferences(null);
function initial(){try{const raw=globalThis.__trofyFeedback?.readPreferences()??(typeof sessionStorage!=="undefined"?sessionStorage.getItem("trofy-experience"):null);return normalizePreferences(JSON.parse(raw??"null"));}catch{return normalizePreferences(null);}}
const Context=createContext<{preferences:Preferences;update:(p:Partial<Preferences>)=>void;retrySave:()=>void;hydrated:boolean;stored:boolean;saving:boolean}>({preferences:defaults,update:()=>{},retrySave:()=>{},hydrated:true,stored:false,saving:false});
export function ExperienceProvider({children}:{children:ReactNode}){
 const [preferences,setPreferences]=useState(initial);
 setLanguagePreference(preferences.language);
 const [hydrated,setHydrated]=useState(()=>globalThis.__trofyFeedback?.storageReady?.()??true);
 const [stored,setStored]=useState(false),[saving,setSaving]=useState(false),[saveAttempt,setSaveAttempt]=useState(0);
 useEffect(()=>{
  globalThis.__trofyFeedback?.refreshText?.();
  const settled=setTimeout(()=>globalThis.__trofyFeedback?.refreshText?.(),280);
  return ()=>clearTimeout(settled);
 },[preferences.language]);
 useEffect(()=>{
  globalThis.__trofyFeedback?.vibration?.(preferences.vibration);
  globalThis.__trofyFeedback?.volume?.(hydrated&&preferences.soundEnabled?0.25+preferences.soundVolume*0.22:0);
  const shouldPlayMusic=hydrated&&preferences.holidayTheme&&preferences.soundEnabled;
  if(shouldPlayMusic&&!holidayMusicStartedAt)holidayMusicStartedAt=Date.now();
  else if(!shouldPlayMusic)holidayMusicStartedAt=0;
  globalThis.__trofyFeedback?.music?.(shouldPlayMusic);
  globalThis.__trofyFeedback?.holiday?.(hydrated&&preferences.holidayTheme);
  if(!preferences.light)globalThis.__trofyFeedback?.light("",false);
 },[hydrated,preferences.vibration,preferences.soundEnabled,preferences.soundVolume,preferences.holidayTheme,preferences.light]);
 useEffect(()=>{
  if(hydrated)return;
  const timer=setInterval(()=>{if(globalThis.__trofyFeedback?.storageReady?.()??true){setPreferences(initial());setHydrated(true);}},25);
  return ()=>clearInterval(timer);
 },[hydrated]);
 useEffect(()=>{
  const bridge=globalThis.__trofyWeb;
  if(!hydrated||!bridge||preferences.web)return;
  bridge.prepare?.();
  let acquired=false;
  const acquire=()=>{
   if(acquired)return;
   const pin=bridge.pin();
   if(/^[0-9]{6}$/.test(pin)){
    acquired=true;
    setPreferences(value=>value.web?value:{...value,web:{enabled:true,automatic:true,pin}});
   }
  };
  acquire();
  if(acquired)return;
  const timer=setInterval(acquire,1200);
  return ()=>clearInterval(timer);
 },[hydrated,preferences.web?.pin]);
 useEffect(()=>{
  if(!hydrated)return;
  let timer:ReturnType<typeof setInterval>|undefined;
  try{
   const bytes=JSON.stringify(preferences),native=globalThis.__trofyFeedback;
   if(native){
    setStored(native.savePreferences(bytes));
    const refresh=()=>{const state=native.preferencesState?.()??0;setSaving(state===1);if(native.preferencesState)setStored(state===2);if(state!==1&&timer!==undefined)clearInterval(timer);return state;};
    if(refresh()===1)timer=setInterval(refresh,150);
   }else if(typeof sessionStorage!=="undefined"){sessionStorage.setItem("trofy-experience",bytes);setStored(false);}
  }catch{setStored(false);setSaving(false);}
  return ()=>{if(timer!==undefined)clearInterval(timer);};
 },[preferences,hydrated,saveAttempt]);
 useEffect(()=>{
  const bridge=globalThis.__trofyWeb;
  if(!hydrated||!stored||!preferences.web||!bridge)return;
  const ensureStarted=()=>{
   const status=bridge.status();
   if(!isWebAddress(status)&&status!=="WEB:RESTART_REQUIRED")bridge.start();
  };
  ensureStarted();

 },[hydrated,stored,preferences.web?.pin]);
 return <Context.Provider value={{preferences,hydrated,stored,saving,retrySave:()=>setSaveAttempt(v=>v+1),update:p=>setPreferences(value=>normalizePreferences({...value,...p}))}}>{children}</Context.Provider>;
}
export const useExperience=()=>useContext(Context);
export function setFeedbackVolume(enabled:boolean,level:number){try{globalThis.__trofyFeedback?.volume?.(enabled?0.25+Math.max(1,Math.min(10,level))*0.22:0);}catch{}}
export function playTone(index:number){try{if(index>=0)globalThis.__trofyFeedback?.tone(index);}catch{}}
export const cue={key:5,erase:6,keyboardOpen:7,keyboardClose:8,record:9,back:10} as const;
let sectionSoundAt=-Infinity;
let holidayMusicStartedAt=0;
export function getHolidayMusicStartedAt(){return holidayMusicStartedAt;}
export function playSectionTone(index:number){sectionSoundAt=Date.now();playTone(index);}
export function playIfQuiet(index:number){if(Date.now()-sectionSoundAt>=220)playSectionTone(index);}
export function playNavigationIfQuiet(index:number){if(Date.now()-sectionSoundAt>=220)playTone(index);}
export function markSectionSound(){sectionSoundAt=Date.now();}
export function playPhotoBlup(){sectionSoundAt=Date.now();try{if(globalThis.__trofyFeedback?.photoOpen)globalThis.__trofyFeedback.photoOpen();else playTone(1);}catch{}}
export function pulsePad(index:number){try{if(index>=0)globalThis.__trofyFeedback?.pulse(index);}catch{}}

// Sound follows the focused control or an explicit page/filter change, never
// image arrival. Other screens retain their own feedback behavior.
export function useNavigationSound(prefixes:string[],selection:string,enabled=true,haptic=false){
 const {focusedKey}=useFocus();const {preferences}=useExperience();
 const signature=(focusedKey??"")+"|"+selection;
 const previous=useRef(signature);
 useEffect(()=>{
  if(previous.current!==signature&&enabled&&Date.now()-sectionSoundAt>=220&&prefixes.some(p=>(focusedKey??"").startsWith(p))){
   playTone(preferences.sound);
   if(haptic&&preferences.vibration)pulsePad(preferences.haptic);
  }
  previous.current=signature;
 },[signature,enabled,haptic,preferences.sound,preferences.vibration,preferences.haptic]);
}
