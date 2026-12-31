#include "../native/persistent_store.hpp"
#include "../native/catalog_merge.hpp"
#include <cassert>
#include <filesystem>
#include <fstream>
#include <iostream>
const char* trofy_store_test_root=nullptr;
using J=trofy::CatalogJson;
J game(const char* id,const char* name,const char* date,int minutes){return {{"id",id},{"title",name},{"lastPlayed",date},{"minutes",minutes},{"timeKnown",true},{"earned",1},{"total",2},{"trophiesKnown",true},{"detailLoaded",true}};}
J snapshot(J games){return {{"mode","live"},{"games",games},{"trophies",J::array()},{"memories",J::array()},{"partial",false},{"diagnostics",J::array()}};}
int main(int argc,char**argv){assert(argc==2);trofy_store_test_root=argv[1];namespace fs=std::filesystem;auto root=fs::path(argv[1]);fs::create_directories(root);
 auto first=snapshot(J::array({game("PPSA00001","First","2026-10-18T10:00:00Z",60),game("PPSA00002","Old","2026-10-17T10:00:00Z",30)}));
 auto merged=J::parse(trofy::update_catalog(1,first.dump()));assert(merged["games"].size()==2);assert(!trofy::cached_catalog(1).empty());assert(trofy::cached_catalog(2).empty());
#ifdef TROFY_WEB_HELPER
 const auto revision=trofy::cached_catalog_revision(1);
 assert(!revision.empty()&&trofy::cached_catalog_revision(1)==revision&&trofy::cached_catalog_revision(2).empty());
#endif
 auto partial=snapshot(J::array({game("PPSA00002","PPSA00002","2026-10-16T10:00:00Z",2)}));partial["partial"]=true;auto second=J::parse(trofy::update_catalog(1,partial.dump()));assert(second["games"].size()==2&&second["games"][0]["id"]=="PPSA00001");assert(second["games"][1]["title"]=="Old"&&second["games"][1]["minutes"]==30);
#ifdef TROFY_WEB_HELPER
 assert(trofy::cached_catalog_revision(1)!=revision);
#endif
 assert(trofy::save_preferences(1,"{\"motion\":true}"));assert(trofy::cached_preferences(1)=="{\"motion\":true}");
 const std::string full_prefs="{\"theme\":\"blue\",\"motion\":true,\"momentLimit\":3,\"haptic\":0,\"light\":true,\"vibration\":true,\"sound\":3,\"language\":\"auto\",\"updateAutoCheck\":true,\"dismissedUpdateVersion\":\"0.3.46\",\"hiddenGames\":[],\"photoStyle\":\"ceramic\",\"web\":{\"enabled\":true,\"automatic\":true,\"pin\":\"123456\"}}";
 assert(trofy::save_preferences(1,full_prefs));assert(trofy::cached_preferences(1)==full_prefs);
 assert(trofy::save_preferences(1,"{\"motion\":true}"));assert(trofy::cached_preferences(1)=="{\"motion\":true}");
 auto filler=root/"playhub/00000001/quota-test";{std::ofstream file(filler);file<<"x";}fs::resize_file(filler,256*1024*1024);
 assert(!trofy::save_preferences(1,"{}"));assert(trofy::cached_preferences(1)=="{\"motion\":true}");fs::remove(filler);
 trofy::OriginalImage image;image.width=2;image.height=2;image.argb={0xff001122,0xff334455,0xff667788,0xff99aabb};image.opaque=true;
 assert(!trofy::save_artwork(1,"cover","../escape",image));assert(trofy::save_artwork(1,"cover","PPSA00001",image));trofy::OriginalImage copy;assert(trofy::cached_artwork(1,"cover","PPSA00001",copy,1024));assert(copy.argb==image.argb);assert(!trofy::cached_artwork(1,"cover","PPSA00001",copy,1));
 auto wallpaper=image;wallpaper.argb[0]=0xff654321;
 assert(trofy::save_artwork(1,"background","PPSA00001",wallpaper));
 assert(!trofy::cached_artwork(2,"background","PPSA00001",copy,1024));
 assert(trofy::cached_artwork(1,"background","PPSA00001",copy,1024)&&copy.argb==wallpaper.argb);
 assert(!trofy::save_artwork(1,"../background","PPSA00001",wallpaper));
 auto changed=first;changed["games"][0]["sourceRevision"]="new-param/state";trofy::update_catalog(1,changed.dump());assert(!trofy::cached_artwork(1,"cover","PPSA00001",copy,1024));assert(trofy::save_artwork(1,"cover","PPSA00001",image));assert(trofy::cached_artwork(1,"cover","PPSA00001",copy,1024));
 auto uninstalled=changed;uninstalled["games"][0]["sourceRevision"]="absent/state";uninstalled["games"][0]["historical"]=true;trofy::update_catalog(1,uninstalled.dump());assert(trofy::cached_artwork(1,"cover","PPSA00001",copy,1024));
 assert(trofy::cached_artwork(1,"background","PPSA00001",copy,1024)&&copy.argb==wallpaper.argb);
 auto demand=snapshot(J::array({changed["games"][1]}));auto after_demand=J::parse(trofy::update_catalog(1,demand.dump()));assert(after_demand["games"][0]["historical"]==true);assert(!after_demand["games"][1].value("historical",false));
 auto counters=first;changed["cacheProfile"]=1u;counters["games"][0]["detailLoaded"]=false;counters["games"][0]["earned"]=2;auto fresh_counters=trofy::merge_catalog(changed,counters,1);assert(fresh_counters["games"][0]["earned"]==2&&!fresh_counters["games"][0]["detailLoaded"].get<bool>());
 auto sentinel=root/"sentinel";{std::ofstream f(sentinel);f<<"untouched";}
 fs::create_symlink(sentinel,root/"playhub/00000001/preferences.json.tmp");assert(!trofy::save_preferences(1,"{}"));std::ifstream f(sentinel);std::string s;f>>s;assert(s=="untouched");
 fs::remove(root/"playhub/00000001/preferences.json.tmp");{std::ofstream broken(root/"playhub/00000001/index.json");broken<<"{\"cacheProfile\":\"wrong-type\",\"games\":[]}";}assert(trofy::cached_catalog(1).empty());
 auto bad=first;bad["games"][0]["minutes"]="bad";assert(!trofy::valid_catalog(bad));
 bad=first;bad["_activity"]={{"PPSA00001",{{"seconds",1e18},{"sessions",1},{"lastPlayed",""}}}};assert(!trofy::valid_catalog(bad));
 // Persisted recent moments survive full catalog merges and cap at 12 newest,
 // while single-game media demand pages return ONLY their own captures.
 trofy::update_catalog(1,first.dump());
 J idx_payload={{"mediaIndex",{{"PPSA00001",{{"memories",J::array()}}}}}};
 for(int i=0;i<15;i++){
     char buf[64];std::snprintf(buf,sizeof buf,"2026-10-18T10:%02d:00Z",i);
     idx_payload["mediaIndex"]["PPSA00001"]["memories"].push_back({
         {"id",std::string("photo/NPXS40087/PPSA00001/001/m")+std::to_string(i)+".png"},
         {"gameId","PPSA00001"},{"title","Shot"},{"kind","image"},{"format","png"},
         {"date",buf},{"durationMs",0}
     });
 }
 trofy::update_recent_memories(1,idx_payload.dump());
 auto reloaded=J::parse(trofy::cached_catalog(1));
 assert(reloaded["memories"].size()==12);
 assert(reloaded["memories"][0]["date"]=="2026-10-18T10:14:00Z");
 auto empty_refresh=trofy::merge_catalog(reloaded,first,1);
 assert(empty_refresh["memories"].size()==12);
 auto media_page=snapshot(J::array());
 media_page["mediaCursor"]="";media_page["mediaMore"]=false;media_page["mediaCountsComplete"]=true;
 media_page["memories"]=J::array({{{"id","photo/NPXS40087/PPSA00002/001/only.png"},{"gameId","PPSA00002"},{"title","Only"},{"kind","image"},{"format","png"},{"date","2026-10-19T10:00:00Z"},{"durationMs",0}}});
 auto page_reply=J::parse(trofy::update_catalog(1,media_page.dump()));
 assert(page_reply["memories"].size()==1&&page_reply["memories"][0]["gameId"]=="PPSA00002");
 auto reloaded2=J::parse(trofy::cached_catalog(1));
 assert(reloaded2["memories"].size()==12&&reloaded2["memories"][0]["gameId"]=="PPSA00002");
 for(const auto& item:fs::recursive_directory_iterator(root)){if(item.path()==sentinel)continue;assert(item.path().string().find((root/"playhub").string())==0);}
 std::cout<<"PASS: partial refresh preserves history, profile isolation, atomic store, cover quality/budget, path/symlink refusal, corrupt cache fallback\n";
}
