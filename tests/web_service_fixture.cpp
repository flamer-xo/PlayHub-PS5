// GPL-3.0-or-later. Network test adapter. No console paths are used.
#include "../native/web_service.hpp"
#include "../native/artwork.hpp"
#include "../native/persistent_store.hpp"
#include <arpa/inet.h>
#include <fcntl.h>
#include <fstream>
#include <ifaddrs.h>
#include <iostream>
#include <net/if.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

namespace {
std::string directory;
unsigned test_port;
std::string contents(const std::string& name) {
    std::ifstream file(directory+"/"+name,std::ios::binary);
    return {std::istreambuf_iterator<char>(file),std::istreambuf_iterator<char>()};
}
}
extern "C" int sceUserServiceGetForegroundUser(int* user){if(contents("profile")=="unavailable")return -1;*user=contents("profile")=="other"?8:7;return 0;}
extern "C" int __real_bind(int,const sockaddr*,socklen_t);
extern "C" int __real_connect(int,const sockaddr*,socklen_t);
extern "C" int __wrap_connect(int fd,const sockaddr*,socklen_t){
    sockaddr_in addr{};addr.sin_family=AF_INET;addr.sin_port=htons(test_port);addr.sin_addr.s_addr=htonl(INADDR_LOOPBACK);
    return __real_connect(fd,reinterpret_cast<sockaddr*>(&addr),sizeof addr);
}
extern "C" int __wrap_bind(int fd,const sockaddr*,socklen_t){
    sockaddr_in addr{};addr.sin_family=AF_INET;addr.sin_port=htons(test_port);addr.sin_addr.s_addr=htonl(INADDR_LOOPBACK);
    return __real_bind(fd,reinterpret_cast<sockaddr*>(&addr),sizeof addr);
}
extern "C" int __wrap_getifaddrs(ifaddrs** list){
    const auto network=contents("network");
    if(network=="offline"){*list=nullptr;return 0;}
    static sockaddr_in addr{};addr.sin_family=AF_INET;
    inet_pton(AF_INET,network=="changed"?"192.168.43.9":"192.168.42.7",&addr.sin_addr);
    static ifaddrs iface{};iface.ifa_flags=IFF_UP;iface.ifa_addr=reinterpret_cast<sockaddr*>(&addr);*list=&iface;return 0;
}
extern "C" void __wrap_freeifaddrs(ifaddrs*){}
namespace trofy {
const WebAsset web_assets[]={{"/","text/html",reinterpret_cast<const unsigned char*>("fixture"),7}};
const std::size_t web_asset_count=1;
std::string cached_preferences(unsigned profile){return profile==7?contents("prefs.json"):"";}
int web_profile_lease(unsigned){return open((directory+"/prefs.json").c_str(),O_RDONLY);}
std::string cached_catalog(unsigned profile){return profile==7?contents("index.json"):"";}
std::string cached_catalog_revision(unsigned profile){return profile==7?contents("index.json"):"";}
ArtSource read_original_source(const Roots&,unsigned,const ArtRequest& art,std::atomic<bool>&,int){
    if(art.kind!="cover")return {};
    if(contents("slow-images")=="yes"){
        std::ofstream(directory+"/cover-started")<<"yes";
        for(int i=0;i<500&&contents("release-images")!="yes";i++)usleep(10000);
    }
    auto data=contents("cover");return {"png",{data.begin(),data.end()}};
}
std::string web_capture_page(const Roots&,unsigned profile,const std::string& game,const std::string& cursor,
                             const std::string&,const std::string&){
    if(profile!=7||game!="PPSA12345")return {};
    if(!cursor.empty())return R"({"memories":[],"mediaMore":false})";
    return R"({"memories":[{"id":"video/NPXS40087/PPSA12345/123/from-page.mp4","gameId":"PPSA12345","title":"On demand"}],"mediaMore":true,"mediaCursor":"20261023_000000_00000000/video/123"})";
}
std::string web_recent_captures(const Roots&,unsigned,const std::vector<std::string>&,
                                const std::map<std::string,std::string>&,
                                const std::string&,std::size_t){
    return R"({"memories":[],"mediaMore":false,"mediaCursor":""})";
}
std::string web_unlinked_captures(const Roots&,unsigned,const std::set<std::string>&,
                                  const std::string&,std::size_t){
    return R"({"memories":[],"mediaMore":false,"mediaCursor":""})";
}
bool cached_artwork(unsigned,const std::string&,const std::string&,OriginalImage&,std::size_t){return false;}
int rename_game_title(unsigned,const std::string&,const std::string& title,std::string& out_title){out_title=title;return 200;}
std::string load_custom_games_json(){auto raw=contents("custom_games.json");return raw.empty()?"{\"schemaVersion\":1,\"games\":[]}":raw;}
std::string custom_games_revision(){auto raw=contents("custom_games.json");return raw.empty()?"absent":std::to_string(raw.size());}
int create_custom_game(const std::string& body,std::string& out_game){out_game=body;return 201;}
int update_custom_game(const std::string&,const std::string& body,std::string& out_game){out_game=body;return 200;}
int delete_custom_game(const std::string&){return 200;}
int reorder_custom_games(const std::string& body,std::string& out_list){out_list=body;return 200;}
std::string load_playtime_overrides_json(){auto raw=contents("playtime_overrides.json");return raw.empty()?"{\"schemaVersion\":1,\"overrides\":{}}":raw;}
std::string playtime_overrides_revision(){auto raw=contents("playtime_overrides.json");return raw.empty()?"absent":std::to_string(raw.size());}
int set_playtime_override(const std::string&,std::int64_t minutes,bool reset,std::int64_t& out_minutes){out_minutes=reset?0:minutes;return 200;}
bool initialize_store(unsigned){return true;}
std::string load_portable_catalog_json(){return "{\"schemaVersion\":1,\"games\":[]}";}
std::string portable_catalog_revision(){return "absent";}
std::string read_portable_trophies_json(const std::string&){return "{}";}
bool read_portable_cover(const std::string&,std::vector<unsigned char>&,std::string&,std::string&){return false;}
std::string load_ps4_progress_json(){return "{\"schemaVersion\":1,\"sets\":{}}";}
std::string ps4_progress_revision(){return "absent";}
int save_ps4_progress_set(const std::string&,const std::string& body,std::string& out_json){out_json=body;return 200;}
int write_ps4_import_temp(const unsigned char*,std::size_t,std::string& out_path){out_path=directory+"/ps4_import.db";return 200;}
void remove_ps4_import_temp(){}
std::string web_parse_uploaded_ps4_db(const Roots&,unsigned,const std::string&,const std::string&){return "{\"ok\":true,\"sets\":[]}";}
std::string web_trophy_sets(const Roots&,unsigned){return "{\"sets\":[],\"partial\":false}";}
std::string web_linked_trophies(const Roots&,unsigned,const std::string&,const std::string&){return "{}";}
std::string web_console_titles(const Roots&,unsigned){return "{\"titles\":[],\"partial\":false}";}
std::string web_custom_gallery(const Roots&,unsigned,const std::string&,std::size_t){return "{\"memories\":[]}";}
std::string web_linked_capture_page(const Roots&,unsigned,const std::string&,const std::string&,const std::string&,const std::string&,const std::string&,const std::string&){return "{\"memories\":[],\"mediaMore\":false}";}
std::string web_trophy_state_stamp(const Roots&,unsigned,const std::vector<std::string>&){return "";}
int save_custom_media(const std::string& id,const std::string& kind,const unsigned char*,std::size_t size,std::string& out_filename){
    if(size>2*1024*1024)return 413;
    out_filename=id+(kind=="cover"?"_cover.png":"_bg.jpg");
    return 200;
}
int save_custom_gallery_image(const std::string&,const unsigned char*,std::size_t,std::string& out_filename){
    out_filename="shot_1_001.png";
    return 200;
}
std::string load_global_preferences_json(){return "{\"theme\":\"blue\",\"includeAllProfiles\":true}";}
int save_global_preferences(unsigned,const std::string& body,std::string& out_json){out_json=body;return 200;}
std::string load_wrapped_profile_json(){return "{\"displayName\":\"\",\"avatarFile\":\"\"}";}
int save_wrapped_profile(const std::string& body,std::string& out_json){out_json=body;return 200;}
int save_wrapped_avatar(const unsigned char*,std::size_t,std::string& out_filename){out_filename="wrapped_avatar.png";return 200;}
bool read_wrapped_avatar(std::vector<unsigned char>&,std::string&,std::string&){return false;}
std::string profile_avatar_key(unsigned profile){char b[9]{};std::snprintf(b,sizeof b,"%08x",profile);return b;}
bool valid_profile_key(const std::string& key){
    if(key.empty()||key.size()>32||key[0]=='.'||key=="."||key=="..")return false;
    for(unsigned char c:key)if(!((c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||c=='_'||c=='-'))return false;
    return true;
}
int save_profile_avatar(const std::string& key,const unsigned char* bytes,std::size_t size,std::string& out_filename,std::string& out_rev){
    if(!valid_profile_key(key)||!bytes||!size)return 400;
    const bool jpg=size>=3&&bytes[0]==0xff&&bytes[1]==0xd8&&bytes[2]==0xff;
    const bool png=size>=8&&bytes[0]==0x89&&bytes[1]=='P'&&bytes[2]=='N'&&bytes[3]=='G';
    if(!jpg&&!png)return 415;
    out_filename=key+(jpg?".jpg":".png");
    out_rev=out_filename+"|"+std::to_string(size);
    std::ofstream out(directory+"/profile_avatar_"+key+".bin",std::ios::binary|std::ios::trunc);
    out.write(reinterpret_cast<const char*>(bytes),static_cast<std::streamsize>(size));
    std::ofstream meta(directory+"/profile_avatar_"+key+".rev",std::ios::trunc);
    meta<<out_rev;
    return 200;
}
bool read_profile_avatar(const std::string& key,std::vector<unsigned char>& out_bytes,std::string& out_format,std::string& out_rev){
    auto raw=contents("profile_avatar_"+key+".bin");
    if(raw.empty())return false;
    out_bytes.assign(raw.begin(),raw.end());
    out_format=(out_bytes.size()>=3&&out_bytes[0]==0xff&&out_bytes[1]==0xd8)?"jpg":"png";
    out_rev=contents("profile_avatar_"+key+".rev");
    return true;
}
int delete_profile_avatar(const std::string& key){
    unlink((directory+"/profile_avatar_"+key+".bin").c_str());
    unlink((directory+"/profile_avatar_"+key+".rev").c_str());
    return 200;
}
std::string profile_avatar_revision(const std::string& key){return contents("profile_avatar_"+key+".rev");}
bool collect_backup_files(unsigned,std::vector<BackupFileEntry>& out_files){out_files.clear();return true;}
int apply_backup_files(unsigned,const std::vector<BackupFileEntry>&,bool replace_mode,std::string& out_summary_json){
    out_summary_json=std::string("{\"ok\":true,\"mode\":\"")+(replace_mode?"replace":"merge")+"\",\"addedGames\":0,\"addedOverrides\":0,\"restoredFiles\":0,\"skippedFiles\":0,\"snapshotSaved\":true}";
    return 200;
}
bool original_jxr(const std::vector<unsigned char>& bytes,OriginalImage& image,std::size_t,std::size_t*){
    if(bytes!=std::vector<unsigned char>{'J','X','R'})return false;
    image={2,2,{0xffff0000u,0xff00ff00u,0xff0000ffu,0xffffffffu},true};
    return true;
}
bool original_raster(const std::vector<unsigned char>&,OriginalImage&,std::size_t,std::size_t*){return false;}
int open_web_capture(const Roots&,unsigned profile,const std::string& key,std::uint64_t& size){
    if(profile!=7||(!key.starts_with("video/")&&!key.ends_with(".jxr")))return -1;
    int fd=open((directory+(key.ends_with(".jxr")?"/photo":"/clip")).c_str(),O_RDONLY);struct stat file{};
    if(fd<0||fstat(fd,&file)){if(fd>=0)close(fd);return -1;}
    size=file.st_size;return fd;
}
}
int main(int argc,char** argv){
    if(argc!=3)return 1;
    directory=argv[1];test_port=static_cast<unsigned>(std::stoi(argv[2]));
    trofy::serve_web(7,{},[](const std::string& value){std::cout<<value<<std::endl;return true;},STDIN_FILENO);
}
