// PC-only broker mock: no network or console.
#include "../native/persistent_store.hpp"
#include "../native/reader_broker.hpp"
#include "../native/catalog_merge.hpp"
#include <cassert>
#include <atomic>
#include <iostream>
#include <thread>
using J=trofy::CatalogJson;
std::atomic<int> calls{0},transient{0};bool succeed=true;std::string last;
namespace trofy {
std::string read_through_loader(unsigned profile,std::atomic<bool>& cancel,int budget,const PageRequest& page){
 assert(profile==1&&!cancel&&budget<=3000&&page.game.empty()&&page.kind=="preferences");
 last=page.cursor;++calls;if(transient>0){--transient;return "{}";}return succeed?"{\"stored\":true}":"{\"stored\":false}";
}
}
int main(){
 assert(!trofy::store_ready()&&!trofy::save_preferences(1,"{}"));
 J snapshot={{"mode","live"},{"games",J::array()},{"trophies",J::array()},{"memories",J::array()},{"diagnostics",J::array()},
 {"_store",{{"disk",true},{"preferences","{\"theme\":\"night\"}"}}}};
 snapshot["games"].push_back({{"id","CUST00001"},{"title","Local"}});
 trofy::update_catalog(1,snapshot.dump());
 auto unavailable=R"({"mode":"unavailable","games":[],"trophies":[],"memories":[],"diagnostics":["LOADER:SEND_ELF"]})";
 auto kept=J::parse(trofy::update_catalog(1,unavailable));
 assert(kept["fromCache"]==true&&kept["games"].at(0)["id"]=="CUST00001"&&kept["diagnostics"].at(0)=="LOADER:SEND_ELF");
 assert(!trofy::cached_catalog(1).empty()&&trofy::cached_catalog(2).empty());
 assert(trofy::store_ready()&&trofy::cached_preferences(1)=="{\"theme\":\"night\"}");
 assert(trofy::save_preferences(1,trofy::cached_preferences(1))&&calls==0);
 assert(!trofy::save_preferences(2,"{}")&&!trofy::save_preferences(1,"[]"));
 trofy::save_preferences(1,"{\"sound\":1}");trofy::save_preferences(1,"{\"sound\":3}");
 trofy::store_tick();assert(calls==0&&trofy::preferences_state()==1);
 std::this_thread::sleep_for(std::chrono::milliseconds(360));trofy::store_tick();
 for(int i=0;i<100&&trofy::preferences_state()==1;i++)std::this_thread::sleep_for(std::chrono::milliseconds(5));
 assert(calls==1&&last=="{\"sound\":3}"&&trofy::preferences_state()==2);
 const std::string full_prefs="{\"theme\":\"blue\",\"motion\":true,\"momentLimit\":3,\"haptic\":0,\"light\":true,\"vibration\":true,\"sound\":3,\"language\":\"auto\",\"updateAutoCheck\":true,\"dismissedUpdateVersion\":\"0.3.46\",\"hiddenGames\":[],\"photoStyle\":\"ceramic\",\"web\":{\"enabled\":true,\"automatic\":true,\"pin\":\"123456\"}}";
 trofy::save_preferences(1,full_prefs);
 for(int i=0;i<220&&trofy::preferences_state()==1;i++){trofy::store_tick();std::this_thread::sleep_for(std::chrono::milliseconds(5));}
 assert(calls==2&&last==full_prefs&&trofy::preferences_state()==2&&trofy::cached_preferences(1)==full_prefs);
 transient=1;trofy::save_preferences(1,"{\"motion\":false}");
 for(int i=0;i<220&&trofy::preferences_state()==1;i++){trofy::store_tick();std::this_thread::sleep_for(std::chrono::milliseconds(5));}
 assert(calls==4&&trofy::preferences_state()==2&&trofy::cached_preferences(1)=="{\"motion\":false}");
 succeed=false;trofy::save_preferences(1,"{}");trofy::store_stop();
 assert(calls==5&&trofy::preferences_state()==0&&trofy::cached_preferences(1)=="{\"motion\":false}");
 std::cout<<"PASS: hydration gate, profile isolation, debounced latest-only save, acknowledgment and failure fallback\n";
}
