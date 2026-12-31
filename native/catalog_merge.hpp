#pragma once
#include "json.hpp"
#include <algorithm>
#include <cmath>
#include <map>
#include <set>
#include <string>
namespace trofy {
using CatalogJson=nlohmann::json;
inline CatalogJson parse_catalog(const std::string& bytes){
    if(bytes.empty()||bytes.size()>4*1024*1024)return {};
    bool valid=true;unsigned nodes=0;
    auto callback=[&](int depth,CatalogJson::parse_event_t,CatalogJson&){if(depth>24||++nodes>200000)valid=false;return valid;};
    auto value=CatalogJson::parse(bytes,callback,false);return valid&&!value.is_discarded()?value:CatalogJson{};
}
inline bool real_catalog_title(const std::string& id){return id.size()==9&&(id.substr(0,4)=="PPSA"||id.substr(0,4)=="CUSA")&&id.find_first_not_of("0123456789",4)==std::string::npos;}
inline bool custom_catalog_title(const std::string& id){return id.size()==9&&id.substr(0,4)=="CUST"&&id.find_first_not_of("0123456789",4)==std::string::npos;}
inline bool catalog_title(const std::string& id){return real_catalog_title(id)||custom_catalog_title(id);}
inline bool valid_custom_image_name(const std::string& name){
    if(name.size()<5||name.size()>80||name[0]=='.')return false;
    if(name.find('/')!=std::string::npos||name.find('\\')!=std::string::npos||name.find("..")!=std::string::npos)return false;
    for(unsigned char c:name){
        if(!((c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||c=='.'||c=='_'||c=='-'))return false;
    }
    auto dot=name.rfind('.');
    if(dot==std::string::npos||dot==0)return false;
    auto ext=name.substr(dot+1);
    for(auto& c:ext)if(c>='A'&&c<='Z')c=static_cast<char>(c-'A'+'a');
    return ext=="png"||ext=="jpg"||ext=="jpeg";
}
inline bool valid_catalog(const CatalogJson& value){
    if(!value.is_object()||!value.contains("games")||!value["games"].is_array()||value["games"].size()>1024||!value.contains("trophies")||!value["trophies"].is_array()||value["trophies"].size()>4096)return false;
    if(value.contains("cacheProfile")&&!value["cacheProfile"].is_number_unsigned())return false;
    if(value.contains("mode")&&!value["mode"].is_string())return false;
    for(auto key:{"partial","indexComplete","fromCache"})if(value.contains(key)&&!value[key].is_boolean())return false;
    if(value.contains("_activityRevision")&&!value["_activityRevision"].is_string())return false;
    if(value.contains("_activity")){
      if(!value["_activity"].is_object()||value["_activity"].size()>1024)return false;
      for(auto i=value["_activity"].begin();i!=value["_activity"].end();++i){const auto& a=i.value();if(!real_catalog_title(i.key())||!a.is_object()||!a.contains("seconds")||!a["seconds"].is_number_integer()||a["seconds"].get<double>()<0||a["seconds"].get<double>()>1e12||!a.contains("sessions")||!a["sessions"].is_number_integer()||a["sessions"].get<double>()<0||a["sessions"].get<double>()>1e7||!a.contains("lastPlayed")||!a["lastPlayed"].is_string())return false;}
    }
    if(value.contains("_sessions")){
      if(!value["_sessions"].is_object()||value["_sessions"].size()>4096)return false;
      for(const auto& a:value["_sessions"]){if(!a.is_object()||!a.contains("seconds")||!a["seconds"].is_number_integer()||a["seconds"].get<double>() < -1||a["seconds"].get<double>()>604800||!a.contains("lastPlayed")||!a["lastPlayed"].is_string())return false;}
    }
    for(const auto& g:value["games"]){
        if(!g.is_object()||!g.contains("id")||!g["id"].is_string()||!catalog_title(g["id"].get<std::string>()))return false;
        for(auto key:{"title","lastPlayed","sourceRevision","trophyBinding","coverFile","backgroundFile","trophyNpwrId","linked_npwr","linkedTitleId","linkedCaptureTitleId"})if(g.contains(key)&&(!g[key].is_string()||g[key].get_ref<const std::string&>().size()>800))return false;
        for(auto key:{"minutes","systemMinutes","earned","total","unknownTrophies","hiddenCount","order"})if(g.contains(key)&&(!g[key].is_number()||!std::isfinite(g[key].get<double>())||g[key].get<double>()<0||g[key].get<double>()>1e9))return false;
        for(auto key:{"timeKnown","trophiesKnown","detailLoaded","historical","customTitle","custom","hasBackground","playtimeOverridden","trophyDuplicate","hasTrophies","platinum"})if(g.contains(key)&&!g[key].is_boolean())return false;
        if(g.contains("trophyCounts")){
            const auto& tc=g["trophyCounts"];
            if(!tc.is_object())return false;
            for(auto k:{"platinum","gold","silver","bronze"})if(tc.contains(k)&&(!tc[k].is_number_integer()||tc[k].get<double>()<0||tc[k].get<double>()>1e6))return false;
        }
        // A known flag is a promise that merge can read the matching values.
        // Reject incomplete snapshots before they can become the old cache.
        if(g.value("timeKnown",false)&&!g.contains("minutes"))return false;
        if(g.value("trophiesKnown",false)&&(!g.contains("earned")||!g.contains("total")))return false;
        if(g.contains("earned")&&g.contains("total")&&g["earned"].get<double>()>g["total"].get<double>())return false;
    }
    for(const auto& t:value["trophies"])if(!t.is_object()||!t.contains("id")||!t["id"].is_string()||!t.contains("gameId")||!t["gameId"].is_string()||!catalog_title(t["gameId"].get<std::string>()))return false;
    return true;
}
inline std::string catalog_date(const CatalogJson& g){auto i=g.find("lastPlayed");if(i==g.end()||!i->is_string())return {};auto d=i->get<std::string>();return d.size()>=10&&d[4]=='-'&&d[7]=='-'?d:std::string{};}
inline bool valid_recent_memory(const CatalogJson& m){
    if(!m.is_object())return false;
    auto id_it=m.find("id"),gid_it=m.find("gameId");
    if(id_it==m.end()||!id_it->is_string()||gid_it==m.end()||!gid_it->is_string())return false;
    const auto& id=id_it->get_ref<const std::string&>();
    const auto& gid=gid_it->get_ref<const std::string&>();
    if(id.empty()||id.size()>240||id.find("..")!=std::string::npos||id.find('\\')!=std::string::npos)return false;
    if(!catalog_title(gid))return false;
    if(m.contains("date")&&(!m["date"].is_string()||m["date"].get_ref<const std::string&>().size()>48))return false;
    if(m.contains("title")&&(!m["title"].is_string()||m["title"].get_ref<const std::string&>().size()>200))return false;
    if(m.contains("kind")&&(!m["kind"].is_string()||(m["kind"]!="image"&&m["kind"]!="video")))return false;
    if(m.contains("format")&&(!m["format"].is_string()||m["format"].get_ref<const std::string&>().size()>16))return false;
    if(m.contains("durationMs")&&(!m["durationMs"].is_number()||m["durationMs"].get<double>()<0))return false;
    return true;
}
inline CatalogJson compact_recent_memory(const CatalogJson& m){
    CatalogJson out={
        {"id",m["id"]},
        {"gameId",m["gameId"]},
        {"title",m.value("title",std::string{})},
        {"kind",m.value("kind","image")},
        {"date",m.value("date",std::string{})},
        {"durationMs",m.value("durationMs",0)},
        {"trophyIds",CatalogJson::array()},
    };
    if(m.contains("format")&&m["format"].is_string())out["format"]=m["format"];
    if(m.contains("hdr")&&m["hdr"].is_boolean())out["hdr"]=m["hdr"];
    return out;
}
inline CatalogJson merge_recent_memories(const CatalogJson& old_mems,const CatalogJson& fresh_mems,
                                         const std::set<std::string>& allowed_games,std::size_t limit=12){
    std::map<std::string,CatalogJson> by_id;
    auto ingest=[&](const CatalogJson& list){
        if(!list.is_array())return;
        for(const auto& m:list){
            if(!valid_recent_memory(m))continue;
            const auto& gid=m["gameId"].get_ref<const std::string&>();
            if(!allowed_games.empty()&&!allowed_games.contains(gid))continue;
            const auto& id=m["id"].get_ref<const std::string&>();
            by_id[id]=compact_recent_memory(m);
        }
    };
    ingest(old_mems);
    ingest(fresh_mems);
    std::vector<CatalogJson> sorted;
    sorted.reserve(by_id.size());
    for(auto& pair:by_id)sorted.push_back(std::move(pair.second));
    std::sort(sorted.begin(),sorted.end(),[](const CatalogJson& a,const CatalogJson& b){
        const auto ad=a.value("date",std::string{}),bd=b.value("date",std::string{});
        return ad==bd?a.value("id",std::string{})>b.value("id",std::string{}):ad>bd;
    });
    CatalogJson out=CatalogJson::array();
    for(std::size_t i=0;i<sorted.size()&&i<limit;++i)out.push_back(std::move(sorted[i]));
    return out;
}
inline CatalogJson merge_catalog(const CatalogJson& old,const CatalogJson& fresh,unsigned profile){
    if(!valid_catalog(fresh))return valid_catalog(old)?old:CatalogJson{};
    CatalogJson result=fresh;
    bool valid_old=valid_catalog(old)&&old.value("cacheProfile",0u)==profile;
    std::map<std::string,CatalogJson> games;
    if(valid_old)for(auto g:old["games"]){if(!g.is_object()||!g.contains("id")||!g["id"].is_string())continue;auto id=g["id"].get<std::string>();if(custom_catalog_title(id)||g.value("custom",false))continue;if(real_catalog_title(id)){if(fresh.value("indexComplete",false))g["historical"]=true;games[id]=g;}}
    std::set<std::string> fresh_trophies;
    if(fresh.contains("trophies")&&fresh["trophies"].is_array())for(const auto& t:fresh["trophies"])
        if(t.is_object()&&t.contains("gameId")&&t["gameId"].is_string())fresh_trophies.insert(t["gameId"].get<std::string>());
    if(fresh.contains("games")&&fresh["games"].is_array())for(auto g:fresh["games"]){
        if(!g.is_object()||!g.contains("id")||!g["id"].is_string())continue;auto id=g["id"].get<std::string>();if(!catalog_title(id))continue;
        auto previous=games.find(id);
        if(g.value("detailLoaded",false))fresh_trophies.insert(id);
        if(previous!=games.end()){
            const auto& p=previous->second;
            if(g.value("title",id)==id&&p.contains("title")){g["title"]=p["title"];if(p.value("customTitle",false))g["customTitle"]=true;}
            if(catalog_date(p)>catalog_date(g)){g["lastPlayed"]=p["lastPlayed"];g["historyRetained"]=true;}
            if(!g.value("playtimeOverridden",false)&&!p.value("playtimeOverridden",false)&&(!g.value("timeKnown",false)||g.value("minutes",0.0)<p.value("minutes",0.0))&&p.value("timeKnown",false)){
                g["minutes"]=p.value("minutes",0.0);g["timeKnown"]=true;g["historyRetained"]=true;}
            if(!g.value("trophiesKnown",false)&&p.value("trophiesKnown",false)){
                for(auto key:{"earned","total","trophiesKnown","unknownTrophies"})if(p.contains(key))g[key]=p[key];
                g["detailLoaded"]=false;
                g["historyRetained"]=true;
            }
        }
        if(!g.contains("historical"))g["historical"]=false;
        games[id]=std::move(g);
    }
    result["games"]=CatalogJson::array();
    std::set<std::string> game_ids;
    for(auto& pair:games){if(result["games"].size()>=1024)break;game_ids.insert(pair.first);result["games"].push_back(pair.second);}
    std::sort(result["games"].begin(),result["games"].end(),[](const auto& a,const auto& b){auto ad=catalog_date(a),bd=catalog_date(b);return ad==bd?a.value("id","")<b.value("id",""):ad>bd;});
    std::map<std::string,CatalogJson> trophies;
    if(valid_old&&old.contains("trophies")&&old["trophies"].is_array())for(const auto& t:old["trophies"])
        if(t.is_object()&&t.contains("id")&&t["id"].is_string()&&t.contains("gameId")&&t["gameId"].is_string()&&!fresh_trophies.contains(t["gameId"].get<std::string>()))trophies[t["id"].get<std::string>()]=t;
    if(fresh.contains("trophies")&&fresh["trophies"].is_array())for(const auto& t:fresh["trophies"])
        if(t.is_object()&&t.contains("id")&&t["id"].is_string())trophies[t["id"].get<std::string>()]=t;
    result["trophies"]=CatalogJson::array();for(const auto& pair:trophies){if(result["trophies"].size()>=4096){result["partial"]=true;break;}result["trophies"].push_back(pair.second);}
    const bool is_media_page=fresh.contains("mediaCursor")||fresh.contains("mediaMore")||fresh.contains("mediaCountsComplete");
    if(!is_media_page){
        result["memories"]=merge_recent_memories(
            valid_old&&old.contains("memories")?old["memories"]:CatalogJson::array(),
            fresh.contains("memories")?fresh["memories"]:CatalogJson::array(),
            game_ids,12);
    }else if(!result.contains("memories")||!result["memories"].is_array()){
        result["memories"]=CatalogJson::array();
    }
    if(valid_old&&!result.contains("_activity")&&old.contains("_activity")){result["_activity"]=old["_activity"];result["_activityRevision"]=old.value("_activityRevision","");if(old.contains("_sessions"))result["_sessions"]=old["_sessions"];}
    if(!result["games"].empty())result["mode"]="live";
    result["cacheProfile"]=profile;result["cacheVersion"]=1;
    if(valid_old&&fresh.value("mode","")!="live")result["partial"]=true;
    if(!result.contains("diagnostics")||!result["diagnostics"].is_array())result["diagnostics"]=CatalogJson::array();
    result["diagnostics"].push_back(valid_old?"CACHE:MERGED":"CACHE:NEW");
    return result;
}
}
