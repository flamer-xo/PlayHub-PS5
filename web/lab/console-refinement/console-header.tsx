import {Slide} from "./selection";
import {translate as tr} from "../../../trofy/i18n";
import { View } from "@ps5-react/core";
import { Box, Button, Icon, Label } from "../../../trofy/ui";
import type { Colors } from "../../../trofy/ui";
import type { Page } from "./screens";
import type { Snapshot } from "../../../trofy/startup";
import { collectionMetrics } from "../../../trofy/home-data";

export function CollectionMetrics({ s, p, width = 900 }: { s: Snapshot; p: Colors; width?: number }) {
  return <View style={{ flexDirection: "row", width }}>
    {collectionMetrics(s).map((item, i) => <View key={item.label} style={{ width: width / 4, flexDirection: "row", alignItems: "center", gap: 14, paddingLeft: i ? 26 : 0, borderLeftWidth: i ? 1 : 0, borderLeftColor: p.line }}>
      <Icon name={item.icon} size={27} color={i === 3 ? "#6D91BA" : p.muted} />
      <View><Label size={26} bold color={p.ink}>{item.value}</Label><Label size={15} color={p.muted}>{item.label}</Label></View>
    </View>)}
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
  return <Slide rect={{x:x+14,y:74,width:width-28,height:3}} color={p.accent} layer={1}/>;
}

export function ConsoleHeader({p,s,page,home,go,search,library,trophyGame}:{
 p:Colors;s:Snapshot;page:Page;home:boolean;go:(page:Page)=>void;search:()=>void;library?:boolean;trophyGame?:string;
}){
  return <>
    <Box x={36} y={20} w={210} h={62}>
      <Label translate={false} size={35} bold color={p.ink}>Play Hub</Label>
    </Box>
    <Box x={navStart(home)} y={25} w={home ? 970 : 1280} h={60}>
      <View style={{ flexDirection: "row", alignItems: "center", gap: 4 }}>
        {tabs.map(([id,label,width],i)=><View key={id} focusable focusKey={"nav-"+id} accessibilityLabel={tr(label)}
          nextFocusLeft={keyAt(i-1)} nextFocusRight={keyAt(i+1)}
          nextFocusDown={id==="trophies"&&page==="trophies"?"trophy-game-"+(trophyGame??"all"):id==="games"&&library?"library-all":undefined}
          onPress={()=>go(id)} style={{width,height:54,alignItems:"center",justifyContent:"center"}}>
          <Label size={19} color={p.ink}>{label}</Label>
        </View>)}
        {icons.map(([id,icon,label],i)=><View key={id} focusable focusKey={"nav-"+id} accessibilityLabel={tr(label)}
          nextFocusLeft={keyAt(i+3)} nextFocusRight={keyAt(i+5)} onPress={id==="search"?search:()=>go(id)}
          style={{width:48,height:50,alignItems:"center",justifyContent:"center"}}><Icon name={icon} size={22} color={p.muted}/></View>)}
        <View style={{ flex: 1 }} />
        <Button p={p} focusable={false} label="Configurações — touchpad" onPress={() => go("settings")} style={{width:38,height:54,flexDirection:"column",gap:0,justifyContent:"center",padding:2}}><Icon name="touchpad" size={28} color={p.muted}/></Button>
        <View style={{ width: 150, height: 54, padding: 4, gap: 8,flexDirection:"row",alignItems:"center" }}>
          <View style={{ width: 32, height: 32, borderRadius: 16, backgroundColor: p.side, alignItems: "center", justifyContent: "center" }}><Label translate={false} size={16} color="#FFFFFF">{s.profile[0] ?? "J"}</Label></View>
          <View style={{ flex: 1 }}><Label translate={false} size={14} color={p.ink} lines={1}>{s.profile}</Label><Label size={12} color={p.muted}>Perfil local</Label></View>
        </View>

      </View>
    </Box>
  </>;
}
