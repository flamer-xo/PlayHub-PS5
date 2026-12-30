// Native title: RAM and bounded foreground IPC only. All disk access is in
// the existing one-shot helper's descriptor-confined owned-store module.
#include "reader_broker.hpp"
#include <mutex>
#include <chrono>
#include <pthread.h>
namespace trofy { namespace {
std::mutex remote_mutex;
std::string remote_catalog,remote_preferences,pending_preferences;
unsigned remote_profile=0;
bool remote_ready=false,remote_disk=false,pref_running=false,pref_joinable=false;
int pref_state=0;
unsigned pref_retries=0;
pthread_t pref_thread{};
std::atomic<bool> pref_cancel{false};
auto pref_due=std::chrono::steady_clock::time_point{};
void* persist_preferences(void*) {
 unsigned profile;std::string value;
 {std::lock_guard<std::mutex> lock(remote_mutex);profile=remote_profile;value=pending_preferences;}
 auto response=read_through_loader(profile,pref_cancel,3000,{"","preferences",value});
 auto ack=parse_catalog(response);
 bool ok=ack.is_object()&&ack.contains("stored")&&ack["stored"].is_boolean()&&ack["stored"].get<bool>();
 {std::lock_guard<std::mutex> lock(remote_mutex);
  if(profile==remote_profile){
   if(ok)remote_preferences=value;
   if(pending_preferences==value){
    if(!ok&&!ack.contains("stored")&&pref_retries++<2&&!pref_cancel){pref_due=std::chrono::steady_clock::now()+std::chrono::milliseconds(350);pref_state=1;}
    else{pending_preferences.clear();pref_state=ok?2:0;}
   }
  }
  pref_running=false;
 }
 return nullptr;
}
}
bool initialize_store(unsigned){return false;}
const char* store_mode(){std::lock_guard<std::mutex> lock(remote_mutex);return remote_disk?"CACHE:DISK":"CACHE:SESSION_ONLY";}
bool store_ready(){std::lock_guard<std::mutex> lock(remote_mutex);return remote_ready;}
int preferences_state(){std::lock_guard<std::mutex> lock(remote_mutex);return pref_state;}
void store_startup_failed(){std::lock_guard<std::mutex> lock(remote_mutex);if(!remote_ready){remote_ready=true;remote_disk=false;}}
std::string cached_catalog(unsigned profile){
 std::lock_guard<std::mutex> lock(remote_mutex);
 return remote_profile==profile?remote_catalog:std::string{};
}
std::string cached_preferences(unsigned profile){std::lock_guard<std::mutex> lock(remote_mutex);return remote_profile==profile?remote_preferences:std::string{};}
bool save_preferences(unsigned profile,const std::string& value){
 if(value.empty()||value.size()>4096)return false;
 auto j=parse_catalog(value);if(!j.is_object()||j.size()>32)return false;
 std::lock_guard<std::mutex> lock(remote_mutex);
 if(!remote_ready||!remote_disk||profile!=remote_profile)return false;
 if(value==remote_preferences&&pending_preferences.empty()){pref_state=2;return true;}
 if(value!=pending_preferences){pending_preferences=value;pref_retries=0;pref_due=std::chrono::steady_clock::now()+std::chrono::milliseconds(350);}
 pref_state=1;return false;
}
void store_tick(){
 std::unique_lock<std::mutex> lock(remote_mutex);
 if(pref_running)return;
 if(pref_joinable){auto thread=pref_thread;pref_joinable=false;lock.unlock();pthread_join(thread,nullptr);lock.lock();}
 if(pending_preferences.empty()||pref_cancel||std::chrono::steady_clock::now()<pref_due)return;
 pthread_attr_t attr;int rc=pthread_attr_init(&attr);
 if(!rc){rc=pthread_attr_setstacksize(&attr,1024*1024);if(!rc){pref_running=true;rc=pthread_create(&pref_thread,&attr,persist_preferences,nullptr);if(rc)pref_running=false;}pthread_attr_destroy(&attr);}
 if(rc){pending_preferences.clear();pref_state=0;}else pref_joinable=true;
}
void store_stop(){
 {std::lock_guard<std::mutex> lock(remote_mutex);pref_due={};}
 store_tick();
 pthread_t thread{};bool join=false;
 {std::lock_guard<std::mutex> lock(remote_mutex);if(pref_joinable){thread=pref_thread;pref_joinable=false;join=true;}}
 if(join)pthread_join(thread,nullptr);
 // A change queued while the prior value was being written is flushed once.
 {std::lock_guard<std::mutex> lock(remote_mutex);pref_due={};}
 store_tick();
 {std::lock_guard<std::mutex> lock(remote_mutex);if(pref_joinable){thread=pref_thread;pref_joinable=false;join=true;}else join=false;}
 if(join)pthread_join(thread,nullptr);
 {std::lock_guard<std::mutex> lock(remote_mutex);if(!pending_preferences.empty()){pending_preferences.clear();pref_state=0;}}
 pref_cancel=true;
}
std::string public_catalog(const std::string& bytes){
 auto j=parse_catalog(bytes);if(!valid_catalog(j))return bytes;
 for(auto key:{"_activity","_activityRevision","_sessions","_store"})j.erase(key);
 for(auto& game:j["games"]){game.erase("sourceRevision");game.erase("trophyBinding");}
 return j.dump();
}
std::string update_catalog(unsigned profile,const std::string& fresh){
 auto value=parse_catalog(fresh);
 std::lock_guard<std::mutex> lock(remote_mutex);
 if(remote_profile!=profile){remote_catalog.clear();remote_preferences.clear();pending_preferences.clear();pref_state=0;remote_profile=profile;remote_ready=false;remote_disk=false;}
 if(!remote_ready||(!remote_disk&&value.contains("_store"))){
  remote_ready=true;
  auto store=value.find("_store");
  if(store!=value.end()&&store->is_object()){
   auto disk=store->find("disk"),prefs=store->find("preferences");
   remote_disk=disk!=store->end()&&disk->is_boolean()&&disk->get<bool>();
   if(prefs!=store->end()&&prefs->is_string()&&prefs->get_ref<const std::string&>().size()<=4096)remote_preferences=prefs->get<std::string>();
   pref_state=remote_disk?2:0;
  }
 }
 auto old=parse_catalog(remote_catalog);
 if(!valid_catalog(value)||value.value("mode","")=="unavailable"){
  if(!valid_catalog(old))return fresh;
  old["partial"]=true;old["fromCache"]=true;
  old["diagnostics"]=value.is_object()&&value.contains("diagnostics")&&value["diagnostics"].is_array()?value["diagnostics"]:CatalogJson::array();
  old["diagnostics"].push_back("CACHE:REFRESH_INVALID");return old.dump();
 }
 value.erase("_store");
 auto merged=merge_catalog(old,value,profile);
 if(!remote_disk)merged["diagnostics"].push_back("CACHE:SESSION_ONLY");
 auto bytes=merged.dump();if(bytes.size()<=4*1024*1024)remote_catalog=bytes;
 return bytes;
}
std::string load_custom_games_json(){return "{\"schemaVersion\":1,\"games\":[]}";}
std::string custom_games_revision(){return "absent";}
std::string load_playtime_overrides_json(){return "{\"schemaVersion\":1,\"overrides\":{}}";}
std::string playtime_overrides_revision(){return "absent";}
std::string load_ps4_progress_json(){return "{\"schemaVersion\":1,\"sets\":{}}";}
std::string ps4_progress_revision(){return "absent";}
int set_playtime_override(const std::string&,std::int64_t,bool,std::int64_t&){return 503;}
bool read_custom_media(const std::string&,std::vector<unsigned char>&,std::string&,std::string&){return false;}
bool cached_artwork(unsigned,const std::string&,const std::string&,OriginalImage&,std::size_t){return false;}
bool save_artwork(unsigned,const std::string&,const std::string&,const OriginalImage&){return false;}
bool cached_thumb(const std::string&,OriginalImage&,std::size_t){return false;}
bool save_thumb(const std::string&,const OriginalImage&){return false;}
std::string profile_avatar_key(unsigned profile){constexpr char h[]="0123456789abcdef";char b[9]{};for(int i=7;i>=0;--i){b[i]=h[profile&15u];profile>>=4;}return b;}
bool valid_profile_key(const std::string&){return false;}
bool cached_cover_fast(const std::string&,const std::string&,OriginalImage&,std::size_t){return false;}
bool save_cover_fast(const std::string&,const std::string&,const OriginalImage&){return false;}
}

