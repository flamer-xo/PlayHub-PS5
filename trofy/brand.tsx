import {Circle,Path,Svg} from "@ps5-react/core";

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
// Compatibility stub kept for web/lab/console-refinement; PS5 TV UI boots directly to Home.
export function Opening(_props:{ready:boolean;motionEnabled:boolean;showSlogan?:boolean}){return null;}

