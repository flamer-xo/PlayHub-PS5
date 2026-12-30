import {Slide} from "./selection";
import {translate as tr} from "./i18n";
import { useEffect, useState } from "react";
import { Image, View } from "@ps5-react/core";
import { Box, Button, Icon, Label } from "./ui";
import type { Colors } from "./ui";
import type { Page } from "./screens";
import type { Snapshot } from "./startup";
import { collectionMetrics } from "./home-data";
import { useExperience } from "./experience";
import { SantaHat } from "./seasonal-snow";
import { PlayHubMark } from "./brand";

declare global { var __trofyAvatarUpdated: (() => void) | undefined; }
const avatarListeners=new Set<()=>void>();
globalThis.__trofyAvatarUpdated=()=>{for(const notify of avatarListeners)notify();};
function useProfileAvatarSource(): string {
  const read = () => {
    try { return globalThis.__trofyArtwork?.avatar?.()?.source ?? ""; } catch { return ""; }
  };
  const [src, setSrc] = useState<string>(read);
  useEffect(() => {
    const refresh=()=>setSrc(read());
    avatarListeners.add(refresh);
    refresh();
    return ()=>{avatarListeners.delete(refresh);};
  }, []);
  return src;
}

export function CollectionMetrics({ s, p, width = 900 }: { s: Snapshot; p: Colors; width?: number }) {
  const { preferences } = useExperience();
  const items = collectionMetrics(s, preferences.playtimeFormat);
  const isHuman = preferences.playtimeFormat === "human";
  const widths = isHuman
    ? [Math.round(width * 0.16), Math.round(width * 0.48), Math.round(width * 0.19), width - Math.round(width * 0.16) - Math.round(width * 0.48) - Math.round(width * 0.19)]
    : [width / 4, width / 4, width / 4, width / 4];
  return <View style={{ flexDirection: "row", width }}>
    {items.map((item, i) => {
      const valLen = item.value.length;
      const valSize = isHuman && i === 1 ? (valLen > 24 ? 17 : valLen > 16 ? 19 : 22) : 26;
      return <View key={item.label} style={{ width: widths[i], flexDirection: "row", alignItems: "center", gap: isHuman ? 10 : 14, paddingLeft: i ? (isHuman ? 16 : 26) : 0, paddingRight: 6, borderLeftWidth: i ? 1 : 0, borderLeftColor: p.line }}>
        <Icon name={item.icon} size={isHuman ? 22 : 27} color={i === 3 ? "#6D91BA" : p.muted} />
        <View style={{ flex: 1, minWidth: 0 }}>
          <Label translate={false} size={valSize} bold color={p.ink} lines={1}>{item.value}</Label>
          <Label size={14} color={p.muted} lines={1}>{item.label}</Label>
        </View>
      </View>;
    })}
  </View>;
}

const tabs = [["home","Início",98],["games","Jogos",100],["trophies","Conquistas",146],["gallery","Galeria",106]] as const;
const icons = [["activity","activity","Atividade"],["stats","chart","Estatísticas"],["search","search","Buscar na coleção"]] as const;
const links = [...tabs.map(([id,,width])=>({id,width})),...icons.map(([id])=>({id,width:48}))];
const keyAt=(i:number)=>"nav-"+links[Math.max(0,Math.min(links.length-1,i))].id;
const navStart=(home:boolean)=>home?600:290;

export function HeaderUnderline({p,page,home,focusedKey}:{p:Colors;page:Page;home:boolean;focusedKey?:string|null}){
  const focused=links.findIndex(({id})=>focusedKey==="nav-"+id);
  const index=focused>=0?focused:links.findIndex(({id})=>id===page);
  if(index<0||page==="diagnostics")return null;
  const width=links[index].width;
  const x=links.slice(0,index).reduce((total,link)=>total+link.width+4,navStart(home));
  return <Slide rect={{x:x+14,y:74,width:width-28,height:4}} color={p.accent} layer={1}/>;
}

export function ConsoleHeader({p,s,page,home,go,search,library,libraryTarget,trophyFilter}:{
 p:Colors;s:Snapshot;page:Page;home:boolean;go:(page:Page)=>void;search:()=>void;library?:boolean;libraryTarget?:string;trophyFilter?:string;
}){
  const { preferences } = useExperience();
  const avatarSource = useProfileAvatarSource();
  return <>
    <Box x={36} y={20} w={62} h={62}>
      <View accessibilityLabel="Play Hub" style={{ width: 44, height: 44, borderRadius: 10, backgroundColor: "#0035A2", alignItems: "center", justifyContent: "center" }}>
        <PlayHubMark size={34} />
      </View>
    </Box>
    {preferences.holidayTheme ? <SantaHat /> : null}
    <Box x={navStart(home)} y={25} w={home ? 970 : 1280} h={60}>
      <View style={{ flexDirection: "row", alignItems: "center", gap: 4 }}>
        {tabs.map(([id,label,width],i)=><View key={id} focusable focusKey={"nav-"+id} accessibilityLabel={tr(label)}
          nextFocusLeft={keyAt(i-1)} nextFocusRight={keyAt(i+1)}
          nextFocusDown={id==="trophies"&&page==="trophies"?"trophy-filter-"+(trophyFilter??"Todas"):id==="games"&&library?(libraryTarget??"library-all"):undefined}
          onPress={()=>go(id)} style={{width,height:54,alignItems:"center",justifyContent:"center"}}>
          <Label size={19} color={p.ink}>{label}</Label>
        </View>)}
        {icons.map(([id,icon,label],i)=><View key={id} focusable focusKey={"nav-"+id} accessibilityLabel={tr(label)}
          nextFocusLeft={keyAt(i+3)} nextFocusRight={keyAt(i+5)} onPress={id==="search"?search:()=>go(id)}
          style={{width:48,height:50,alignItems:"center",justifyContent:"center"}}><Icon name={icon} size={22} color={p.muted}/></View>)}
        <View style={{ flex: 1 }} />
        <Button p={p} focusable={false} label="Configurações — touchpad" onPress={() => go("settings")} style={{width:38,height:54,flexDirection:"column",gap:0,justifyContent:"center",padding:2}}>
          <Icon name="touchpad" size={28} color={p.muted}/>
        </Button>
        <View style={{ width: 150, height: 54, padding: 4, gap: 8,flexDirection:"row",alignItems:"center" }}>
          <View style={{ width: 32, height: 32, borderRadius: 16, overflow: "hidden", backgroundColor: p.side, alignItems: "center", justifyContent: "center" }}>
            {avatarSource
              ? <Image source={avatarSource} resizeMode="cover" style={{ width: 32, height: 32, borderRadius: 16 }} />
              : <Label translate={false} size={16} color="#FFFFFF">{s.profile[0] ?? "J"}</Label>}
          </View>
          <View style={{ flex: 1 }}><Label translate={false} size={14} color={p.ink} lines={1}>{s.profile}</Label><Label size={12} color={p.muted}>Perfil local</Label></View>
        </View>

      </View>
    </Box>
  </>;
}
