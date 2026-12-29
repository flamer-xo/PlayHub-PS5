// Included only by persistent_store.cpp for the native title.
// No file symbols, directory operations or permission changes in this backend.
#include <mutex>
namespace trofy { namespace {
std::mutex session_mutex;
std::string session_catalog;
unsigned session_profile=0;
constexpr std::size_t session_limit=4*1024*1024;
}
const char* store_mode(){return "CACHE:SESSION_ONLY";}
bool initialize_store(unsigned){return false;}
bool store_ready(){return true;}
int preferences_state(){return 0;}
void store_startup_failed(){}
void store_tick(){}
void store_stop(){}
std::string cached_catalog(unsigned){return {};}
std::string public_catalog(const std::string& bytes){
 auto j=parse_catalog(bytes);if(!valid_catalog(j))return bytes;
 for(auto key:{"_activity","_activityRevision","_sessions"})j.erase(key);
 for(auto& game:j["games"]){game.erase("sourceRevision");game.erase("trophyBinding");}
 return j.dump();
}
std::string update_catalog(unsigned profile,const std::string& fresh){
 std::lock_guard<std::mutex> lock(session_mutex);
 if(session_profile!=profile){session_catalog.clear();session_profile=profile;}
 auto old=parse_catalog(session_catalog),value=parse_catalog(fresh);
 if(!valid_catalog(value)){
  if(!valid_catalog(old))return fresh;
  old["partial"]=true;old["diagnostics"]=CatalogJson::array({"CACHE:SESSION_ONLY","CACHE:REFRESH_INVALID"});return old.dump();
 }
 auto merged=merge_catalog(old,value,profile);
 merged["diagnostics"].push_back("CACHE:SESSION_ONLY");
 auto bytes=merged.dump();
 if(bytes.size()<=session_limit)session_catalog=bytes;
 else{merged["partial"]=true;merged["diagnostics"].push_back("CACHE:SESSION_LIMIT");bytes=merged.dump();}
 return bytes;
}
std::string cached_preferences(unsigned){return {};}
bool save_preferences(unsigned,const std::string&){return false;}
std::string load_custom_games_json(){return "{\"schemaVersion\":1,\"games\":[]}";}
std::string custom_games_revision(){return "absent";}
std::string load_playtime_overrides_json(){return "{\"schemaVersion\":1,\"overrides\":{}}";}
std::string playtime_overrides_revision(){return "absent";}
std::string load_ps4_progress_json(){return "{\"schemaVersion\":1,\"sets\":{}}";}
std::string ps4_progress_revision(){return "absent";}
int set_playtime_override(const std::string&,std::int64_t,bool,std::int64_t&){return 503;}
bool read_custom_media(const std::string&,std::vector<unsigned char>&,std::string&,std::string&){return false;}
std::string load_portable_catalog_json(){return "{\"schemaVersion\":2,\"games\":[]}";}
std::string portable_catalog_revision(){return "absent";}
std::string read_portable_trophies_json(const std::string&){return {};}
bool read_portable_cover(const std::string&,std::vector<unsigned char>&,std::string&,std::string&){return false;}
bool cached_artwork(unsigned,const std::string&,const std::string&,OriginalImage&,std::size_t){return false;}
bool save_artwork(unsigned,const std::string&,const std::string&,const OriginalImage&){return false;}
bool cached_thumb(const std::string&,OriginalImage&,std::size_t){return false;}
bool save_thumb(const std::string&,const OriginalImage&){return false;}
std::string profile_avatar_key(unsigned profile){constexpr char h[]="0123456789abcdef";char b[9]{};for(int i=7;i>=0;--i){b[i]=h[profile&15u];profile>>=4;}return b;}
bool valid_profile_key(const std::string&){return false;}
bool cached_cover_fast(const std::string&,const std::string&,OriginalImage&,std::size_t){return false;}
bool save_cover_fast(const std::string&,const std::string&,const OriginalImage&){return false;}
}

