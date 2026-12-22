#include "persistent_store.hpp"
#ifdef TROFY_WEB_HELPER
#include <sys/file.h>
#endif
#include "catalog_merge.hpp"
#if defined(PROSPERO) && !defined(TROFY_STORE_SESSION_ONLY) && !defined(TROFY_DISK_HELPER)
#error Native title storage must use the reviewed session-only backend until a compatible descriptor-relative disk API is validated.
#endif
#ifdef TROFY_STORE_SESSION_ONLY
#ifdef TROFY_REMOTE_STORE
#include "store_remote.hpp"
#else
#include "store_session.hpp"
#endif
#else
#include <algorithm>
#include <cerrno>
#include <cstring>
#include <cstdio>
#include <ctime>
#include <fcntl.h>
#include <mutex>
#include <set>
#include <sys/stat.h>
#include <unistd.h>
#include <dirent.h>
#include <vector>
// The only bypass of write barriers: fixed basenames under a verified directory
// descriptor rooted at /data/trofy. No API exposes paths or descriptors to JS.
#ifdef TROFY_STORE_TEST
#define real_open open
#ifdef TROFY_STORE_TEST_WRAPPED
extern "C" int __real_open(const char*,int,...);
#undef real_open
#define real_open __real_open
extern "C" ssize_t __real_write(int,const void*,size_t);
extern "C" int __real_openat(int,const char*,int,...);
extern "C" int __real_mkdirat(int,const char*,mode_t);
extern "C" int __real_fstatat(int,const char*,struct stat*,int);
extern "C" int __real_unlinkat(int,const char*,int);
extern "C" int __real_renameat(int,const char*,int,const char*);
#define real_write __real_write
#define openat __real_openat
#define mkdirat __real_mkdirat
#define fstatat __real_fstatat
#define unlinkat __real_unlinkat
#define renameat __real_renameat
#else
#define real_write write
#endif
extern const char* trofy_store_test_root;
#else
extern "C" int __real_open(const char*,int,...);
extern "C" ssize_t __real_write(int,const void*,size_t);
extern "C" int __real_openat(int,const char*,int,...);
extern "C" int __real_mkdirat(int,const char*,mode_t);
extern "C" int __real_fstatat(int,const char*,struct stat*,int);
extern "C" int __real_unlinkat(int,const char*,int);
extern "C" int __real_renameat(int,const char*,int,const char*);
#define real_open __real_open
#define real_write __real_write
extern "C" int trofy_store_openat(int,const char*,int,...);
extern "C" int trofy_store_mkdirat(int,const char*,mode_t);
extern "C" int trofy_store_fstatat(int,const char*,struct stat*,int);
extern "C" int trofy_store_unlinkat(int,const char*,int);
extern "C" int trofy_store_renameat(int,const char*,int,const char*);
extern "C" int trofy_store_dup(int);
#define openat trofy_store_openat
#define mkdirat trofy_store_mkdirat
#define fstatat trofy_store_fstatat
#define unlinkat trofy_store_unlinkat
#define renameat trofy_store_renameat
#define dup trofy_store_dup
#endif
namespace trofy { namespace {
std::mutex store_mutex;
std::map<unsigned,std::map<std::string,std::uint64_t>> artwork_revisions;
void remember_revisions(unsigned profile,const CatalogJson& j){
 auto& values=artwork_revisions[profile];values.clear();
 if(!j.is_object()||!j.contains("games"))return;
 for(const auto& g:j["games"]){auto revision=g.value("sourceRevision","");revision=revision.substr(0,revision.find('/'));std::uint64_t hash=1469598103934665603ULL;
  if(g.value("historical",false)||revision.empty()||revision=="absent")hash=0;else for(unsigned char byte:revision){hash^=byte;hash*=1099511628211ULL;}values[g.value("id","")]=hash;}
}
constexpr std::size_t index_limit=4*1024*1024,disk_limit=256*1024*1024;
constexpr std::size_t custom_json_limit=1024*1024,custom_media_disk_limit=4*1024*1024;
#ifdef TROFY_WEB_HELPER
constexpr std::size_t custom_media_upload_limit=2*1024*1024,custom_covers_quota=128*1024*1024;
#endif
constexpr unsigned custom_games_max=256;
std::string disk_diagnostic="CACHE:UNINITIALIZED";
struct FD {int value=-1;explicit FD(int v=-1):value(v){}~FD(){if(value>=0)close(value);}FD(const FD&)=delete;FD& operator=(const FD&)=delete;};
int global_root(bool create){
#ifdef TROFY_STORE_TEST
    FD data(real_open(::trofy_store_test_root,O_RDONLY|O_DIRECTORY|O_NOFOLLOW|O_CLOEXEC));
#else
    FD data(real_open("/data",O_RDONLY|O_DIRECTORY|O_NOFOLLOW|O_CLOEXEC));
#endif
    if(data.value<0)return -1;
    bool made=false;if(create){if(!mkdirat(data.value,"trofy",0700))made=true;else if(errno!=EEXIST)return -1;}
    FD root(openat(data.value,"trofy",O_RDONLY|O_DIRECTORY|O_NOFOLLOW|O_CLOEXEC));if(root.value<0)return -1;
    constexpr char magic[]="TROFY-OWNED-STORE-1\n";
    if(made){FD marker(openat(root.value,"owner",O_WRONLY|O_CREAT|O_EXCL|O_NOFOLLOW|O_CLOEXEC,0600));if(marker.value<0||real_write(marker.value,magic,sizeof magic-1)!=sizeof magic-1||fsync(marker.value))return -1;}
    FD marker(openat(root.value,"owner",O_RDONLY|O_NOFOLLOW|O_CLOEXEC));char check[sizeof magic]{};
    struct stat marker_stat{};
    if(marker.value<0||fstat(marker.value,&marker_stat)||!S_ISREG(marker_stat.st_mode)||marker_stat.st_nlink!=1||read(marker.value,check,sizeof check)!=sizeof magic-1||memcmp(check,magic,sizeof magic-1)){errno=EPERM;return -1;}
    int fd=root.value;root.value=-1;return fd;
}
int directory(unsigned profile,bool create){
    FD root(global_root(create));if(root.value<0)return -1;
    char user[9];snprintf(user,sizeof user,"%08x",profile);
    if(create&&mkdirat(root.value,user,0700)&&errno!=EEXIST)return -1;
    return openat(root.value,user,O_RDONLY|O_DIRECTORY|O_NOFOLLOW|O_CLOEXEC);
}
int custom_covers_dir(bool create){
    FD root(global_root(create));if(root.value<0)return -1;
    if(create&&mkdirat(root.value,"custom_covers",0700)&&errno!=EEXIST)return -1;
    return openat(root.value,"custom_covers",O_RDONLY|O_DIRECTORY|O_NOFOLLOW|O_CLOEXEC);
}
std::vector<unsigned char> read_fd_slot(int dir_fd,const std::string& name,std::size_t limit,std::string* rev_out=nullptr){
    if(dir_fd<0)return {};
    FD file(openat(dir_fd,name.c_str(),O_RDONLY|O_NOFOLLOW|O_CLOEXEC));struct stat before{},after{};
    if(file.value<0||fstat(file.value,&before)||!S_ISREG(before.st_mode)||before.st_nlink!=1||before.st_size<=0||static_cast<std::uint64_t>(before.st_size)>limit)return {};
    std::vector<unsigned char> bytes(before.st_size);std::size_t at=0;
    while(at<bytes.size()){auto n=read(file.value,bytes.data()+at,std::min<std::size_t>(65536,bytes.size()-at));if(n<=0)return {};at+=n;}
    if(fstat(file.value,&after)||before.st_ino!=after.st_ino||before.st_mtime!=after.st_mtime||before.st_size!=after.st_size)return {};
    if(rev_out)*rev_out=std::to_string(before.st_ino)+":"+std::to_string(before.st_size)+":"+std::to_string(before.st_mtim.tv_sec)+":"+std::to_string(before.st_mtim.tv_nsec);
    return bytes;
}
std::vector<unsigned char> read_slot(unsigned profile,const std::string& name,std::size_t limit){
    FD dir(directory(profile,false));return read_fd_slot(dir.value,name,limit);
}
bool write_fd_slot(int dir_fd,const std::string& name,const void* data,std::size_t size,const void* tail=nullptr,std::size_t tail_size=0,std::uint64_t quota=disk_limit){
    auto fail=[](const char* stage){disk_diagnostic="CACHE:WRITE:"+std::string(stage)+":"+std::to_string(errno);return false;};
    if(dir_fd<0||!size)return fail("DIRECTORY");
    FD scan_fd(dup(dir_fd));DIR* scan=fdopendir(scan_fd.value);if(!scan)return fail("SCAN");scan_fd.value=-1;
    std::uint64_t total=0;unsigned count=0;while(auto entry=readdir(scan)){struct stat s{};if(++count>4096){total=quota;break;}if(!fstatat(dir_fd,entry->d_name,&s,AT_SYMLINK_NOFOLLOW)&&S_ISREG(s.st_mode))total+=s.st_size;}closedir(scan);
    if(total+size+tail_size>quota){errno=ENOSPC;return fail("QUOTA");}
    struct stat destination{};
    int status=fstatat(dir_fd,name.c_str(),&destination,AT_SYMLINK_NOFOLLOW);
    if(status&&errno!=ENOENT)return fail("DESTINATION_STAT");
    if(!status&&(!S_ISREG(destination.st_mode)||destination.st_nlink!=1)){errno=EPERM;return fail("DESTINATION_TYPE");}
    const auto temporary=name+".tmp";
    FD file(openat(dir_fd,temporary.c_str(),O_WRONLY|O_CREAT|O_EXCL|O_NOFOLLOW|O_CLOEXEC,0600));
    if(file.value<0){if(errno!=EEXIST)return fail("TEMP_CREATE");struct stat s{};if(fstatat(dir_fd,temporary.c_str(),&s,AT_SYMLINK_NOFOLLOW)||!S_ISREG(s.st_mode)||s.st_nlink!=1)return fail("TEMP_TYPE");if(unlinkat(dir_fd,temporary.c_str(),0))return fail("TEMP_REMOVE");file.value=openat(dir_fd,temporary.c_str(),O_WRONLY|O_CREAT|O_EXCL|O_NOFOLLOW|O_CLOEXEC,0600);}
    if(file.value<0)return fail("TEMP_RECREATE");
    auto bytes=static_cast<const unsigned char*>(data);std::size_t at=0;bool good=true;
    while(at<size){auto n=real_write(file.value,bytes+at,std::min<std::size_t>(65536,size-at));if(n<=0){good=false;break;}at+=n;}
    bytes=static_cast<const unsigned char*>(tail);at=0;
    while(good&&at<tail_size){auto n=real_write(file.value,bytes+at,std::min<std::size_t>(65536,tail_size-at));if(n<=0){good=false;break;}at+=n;}
    if(good)good=!fsync(file.value);
    if(good)good=!renameat(dir_fd,temporary.c_str(),dir_fd,name.c_str());
    if(good)(void)fsync(dir_fd);else(void)unlinkat(dir_fd,temporary.c_str(),0);
    if(!good)return fail("COMMIT");
    return true;
}
bool write_slot(unsigned profile,const std::string& name,const void* data,std::size_t size,const void* tail=nullptr,std::size_t tail_size=0){
    FD dir(directory(profile,true));
    const bool artwork=name.starts_with("cover-")||name.starts_with("background-");
    const auto limit=artwork?disk_limit-8*1024*1024:disk_limit;
    return write_fd_slot(dir.value,name,data,size,tail,tail_size,limit);
}
std::string now_iso_utc(){
    const auto t=std::time(nullptr);
    struct tm gmt{};
    if(!gmtime_r(&t,&gmt))return "1970-01-01T00:00:00Z";
    char buf[32]{};
    snprintf(buf,sizeof buf,"%04d-%02d-%02dT%02d:%02d:%02dZ",gmt.tm_year+1900,gmt.tm_mon+1,gmt.tm_mday,gmt.tm_hour,gmt.tm_min,gmt.tm_sec);
    return buf;
}
std::string clean_text(const std::string& input,std::size_t max_bytes,bool multiline=false){
    std::string out;out.reserve(std::min(input.size(),max_bytes));
    for(unsigned char c:input){
        if(c==0x7f||(c<0x20&&!(multiline&&c=='\n')))continue;
        out.push_back(static_cast<char>(c));
        if(out.size()>=max_bytes)break;
    }
    const auto first=out.find_first_not_of(" \t\r\n");
    if(first==std::string::npos)return {};
    return out.substr(first,out.find_last_not_of(" \t\r\n")-first+1);
}
std::string detect_image_format(const unsigned char* bytes,std::size_t size){
    if(size>=8&&std::memcmp(bytes,"\x89PNG\r\n\x1a\n",8)==0)return "png";
    if(size>=3&&bytes[0]==0xff&&bytes[1]==0xd8&&bytes[2]==0xff)return "jpg";
    return {};
}
bool valid_iso_date(const std::string& s){
    if(s.empty())return true;
    if(s.size()<10||s.size()>40||s[4]!='-'||s[7]!='-')return false;
    return s.find_first_not_of("0123456789-:.TZ +")==std::string::npos;
}
bool valid_npwr_str(const std::string& npwr){
    return npwr.size()==12&&npwr.starts_with("NPWR")&&npwr.substr(9)=="_00"&&npwr.find_first_not_of("0123456789",4)==9;
}
CatalogJson normalize_custom_entry(const CatalogJson& raw,unsigned fallback_order){
    if(!raw.is_object())return {};
    auto id=raw.value("id",std::string{});
    if(!custom_catalog_title(id))return {};
    auto title=clean_text(raw.value("title",std::string{}),120);
    if(title.empty())title=id;
    auto platform=raw.value("platform",std::string("PS5"));
    if(platform!="PS4"&&platform!="PS5")platform="PS5";
    auto genre=clean_text(raw.value("genre",std::string{}),60);
    auto desc=clean_text(raw.value("description",std::string{}),400,true);
    auto last_played=raw.value("lastPlayed",std::string{});
    if(!valid_iso_date(last_played))last_played.clear();
    unsigned order=fallback_order;
    if(raw.contains("order")&&raw["order"].is_number_integer()){
        auto v=raw["order"].get<std::int64_t>();
        if(v>=0&&v<=100000)order=static_cast<unsigned>(v);
    }
    auto cover_file=raw.value("coverFile",std::string{});
    if(!cover_file.empty()&&!valid_custom_image_name(cover_file))cover_file.clear();
    auto bg_file=raw.value("backgroundFile",std::string{});
    if(!bg_file.empty()&&!valid_custom_image_name(bg_file))bg_file.clear();
    auto npwr=raw.value("linked_npwr",std::string{});
    if(npwr.empty())npwr=raw.value("trophyNpwrId",std::string{});
    if(!valid_npwr_str(npwr))npwr.clear();
    auto linked=raw.value("linkedTitleId",std::string{});
    if(!real_catalog_title(linked))linked.clear();
    auto linked_capture=raw.value("linkedCaptureTitleId",std::string{});
    if(!real_catalog_title(linked_capture))linked_capture.clear();
    std::int64_t minutes=0;
    if(raw.contains("minutes")&&raw["minutes"].is_number_integer()){
        auto m=raw["minutes"].get<std::int64_t>();
        if(m>=0&&m<=6000000)minutes=m;
    }
    return CatalogJson{
        {"id",id},{"title",title},{"platform",platform},{"genre",genre},{"description",desc},
        {"order",order},{"minutes",minutes},{"lastPlayed",last_played},
        {"coverFile",cover_file},{"backgroundFile",bg_file},
        {"linked_npwr",npwr},{"linkedTitleId",linked},
        {"linkedCaptureTitleId",linked_capture},
        {"createdAt",raw.value("createdAt",std::string{})},
        {"updatedAt",raw.value("updatedAt",std::string{})}
    };
}
CatalogJson read_playtime_store_locked(){
    CatalogJson out={{"schemaVersion",1},{"updatedAt",now_iso_utc()},{"overrides",CatalogJson::object()}};
    FD root(global_root(false));
    if(root.value<0)return out;
    auto bytes=read_fd_slot(root.value,"playtime_overrides.json",custom_json_limit);
    if(bytes.empty())return out;
    auto parsed=CatalogJson::parse(bytes.begin(),bytes.end(),nullptr,false);
    if(!parsed.is_object()||!parsed.contains("overrides")||!parsed["overrides"].is_object())return out;
    for(auto it=parsed["overrides"].begin();it!=parsed["overrides"].end();++it){
        if(!real_catalog_title(it.key())||!it.value().is_object())continue;
        if(!it.value().contains("minutes")||!it.value()["minutes"].is_number_integer())continue;
        auto m=it.value()["minutes"].get<std::int64_t>();
        if(m<0||m>6000000)continue;
        out["overrides"][it.key()]={
            {"minutes",m},{"hours",m/60},{"extraMinutes",m%60},
            {"updatedAt",it.value().value("updatedAt",std::string{})}
        };
        if(out["overrides"].size()>=1024)break;
    }
    if(parsed.contains("updatedAt")&&parsed["updatedAt"].is_string())out["updatedAt"]=parsed["updatedAt"];
    return out;
}
bool write_playtime_store_locked(CatalogJson& store){
    store["schemaVersion"]=1;
    store["updatedAt"]=now_iso_utc();
    auto bytes=store.dump(2,' ',false,CatalogJson::error_handler_t::replace);
    if(bytes.size()>custom_json_limit)return false;
    FD root(global_root(true));
    if(root.value<0)return false;
    return write_fd_slot(root.value,"playtime_overrides.json",bytes.data(),bytes.size(),nullptr,0,disk_limit);
}
CatalogJson read_custom_store_locked(){
    CatalogJson out={{"schemaVersion",1},{"updatedAt",now_iso_utc()},{"games",CatalogJson::array()}};
    FD root(global_root(false));
    if(root.value<0)return out;
    auto bytes=read_fd_slot(root.value,"custom_games.json",custom_json_limit);
    if(bytes.empty())return out;
    auto parsed=CatalogJson::parse(bytes.begin(),bytes.end(),nullptr,false);
    if(!parsed.is_object()||!parsed.contains("games")||!parsed["games"].is_array())return out;
    std::set<std::string> seen;
    unsigned idx=0;
    for(const auto& item:parsed["games"]){
        if(out["games"].size()>=custom_games_max)break;
        auto norm=normalize_custom_entry(item,idx);
        if(norm.is_null()||!norm.is_object())continue;
        auto id=norm.value("id",std::string{});
        if(!seen.insert(id).second)continue;
        out["games"].push_back(std::move(norm));
        idx++;
    }
    std::stable_sort(out["games"].begin(),out["games"].end(),[](const CatalogJson& a,const CatalogJson& b){
        auto ao=a.value("order",0u),bo=b.value("order",0u);
        return ao==bo?a.value("id","")<b.value("id",""):ao<bo;
    });
    if(parsed.contains("updatedAt")&&parsed["updatedAt"].is_string())out["updatedAt"]=parsed["updatedAt"];
    return out;
}
bool write_custom_store_locked(CatalogJson& store){
    store["schemaVersion"]=1;
    store["updatedAt"]=now_iso_utc();
    auto bytes=store.dump(2,' ',false,CatalogJson::error_handler_t::replace);
    if(bytes.size()>custom_json_limit)return false;
    FD root(global_root(true));
    if(root.value<0)return false;
    return write_fd_slot(root.value,"custom_games.json",bytes.data(),bytes.size(),nullptr,0,disk_limit);
}
#ifdef TROFY_WEB_HELPER
std::string next_custom_id(const CatalogJson& store){
    std::set<std::string> used;
    for(const auto& g:store["games"])if(g.is_object()&&g.contains("id")&&g["id"].is_string())used.insert(g["id"].get<std::string>());
    for(unsigned n=1;n<=99999;n++){
        char buf[16]{};snprintf(buf,sizeof buf,"CUST%05u",n);
        if(!used.contains(buf))return buf;
    }
    return {};
}
#endif
CatalogJson catalog(unsigned profile){auto b=read_slot(profile,"index.json",index_limit);if(b.empty())return {};auto j=parse_catalog(std::string(b.begin(),b.end()));if(!valid_catalog(j)||j.value("cacheProfile",0u)!=profile)return {};remember_revisions(profile,j);return j;}
std::uint64_t artwork_revision(unsigned profile,const std::string& title){if(!artwork_revisions.contains(profile))(void)catalog(profile);return artwork_revisions[profile][title];}
}
bool initialize_store(unsigned profile){std::lock_guard<std::mutex> lock(store_mutex);FD dir(directory(profile,true));disk_diagnostic=dir.value>=0?"CACHE:DISK":"CACHE:UNAVAILABLE:"+std::to_string(errno);return dir.value>=0;}
const char* store_mode(){return disk_diagnostic.c_str();}
bool store_ready(){return true;}
int preferences_state(){return 0;}
void store_startup_failed(){}
void store_tick(){}
void store_stop(){}
std::string cached_catalog(unsigned profile){std::lock_guard<std::mutex> lock(store_mutex);auto j=catalog(profile);if(!j.is_object())return {};j["partial"]=true;j["fromCache"]=true;j["diagnostics"]=CatalogJson::array({"CACHE:AWAITING_REFRESH"});return j.dump();}
std::string public_catalog(const std::string& bytes){auto j=parse_catalog(bytes);if(!valid_catalog(j))return bytes;for(auto key:{"_activity","_activityRevision","_sessions","_store"})j.erase(key);for(auto& g:j["games"]){g.erase("sourceRevision");g.erase("trophyBinding");g.erase("customTitle");g.erase("coverFile");g.erase("backgroundFile");g.erase("trophyNpwrId");g.erase("linked_npwr");g.erase("linkedTitleId");}return j.dump();}
std::string update_catalog(unsigned profile,const std::string& fresh){std::lock_guard<std::mutex> lock(store_mutex);auto value=parse_catalog(fresh);auto old=catalog(profile);if(!valid_catalog(value)){if(valid_catalog(old)){old["partial"]=true;old["diagnostics"]=CatalogJson::array({"CACHE:REFRESH_INVALID"});return old.dump();}return fresh;}auto merged=merge_catalog(old,value,profile);remember_revisions(profile,merged);auto bytes=merged.dump();if(bytes.size()>index_limit||!write_slot(profile,"index.json",bytes.data(),bytes.size())){merged["diagnostics"].push_back("CACHE:WRITE_UNAVAILABLE");return merged.dump();}return bytes;}
std::string cached_preferences(unsigned profile){std::lock_guard<std::mutex> lock(store_mutex);auto b=read_slot(profile,"preferences.json",4096);return {b.begin(),b.end()};}
std::string load_custom_games_json(){
    std::lock_guard<std::mutex> lock(store_mutex);
    return read_custom_store_locked().dump(-1,' ',false,CatalogJson::error_handler_t::replace);
}
std::string custom_games_revision(){
    std::lock_guard<std::mutex> lock(store_mutex);
    FD root(global_root(false));
    if(root.value<0)return "absent";
    struct stat st{};
    if(fstatat(root.value,"custom_games.json",&st,AT_SYMLINK_NOFOLLOW)||!S_ISREG(st.st_mode)||st.st_nlink!=1)return "absent";
    return std::to_string(st.st_ino)+":"+std::to_string(st.st_size)+":"+std::to_string(st.st_mtim.tv_sec)+":"+std::to_string(st.st_mtim.tv_nsec);
}
std::string load_playtime_overrides_json(){
    std::lock_guard<std::mutex> lock(store_mutex);
    return read_playtime_store_locked().dump(-1,' ',false,CatalogJson::error_handler_t::replace);
}
std::string playtime_overrides_revision(){
    std::lock_guard<std::mutex> lock(store_mutex);
    FD root(global_root(false));
    if(root.value<0)return "absent";
    struct stat st{};
    if(fstatat(root.value,"playtime_overrides.json",&st,AT_SYMLINK_NOFOLLOW)||!S_ISREG(st.st_mode)||st.st_nlink!=1)return "absent";
    return std::to_string(st.st_ino)+":"+std::to_string(st.st_size)+":"+std::to_string(st.st_mtim.tv_sec)+":"+std::to_string(st.st_mtim.tv_nsec);
}
int set_playtime_override(const std::string& id,std::int64_t minutes,bool reset,std::int64_t& out_minutes){
    if(!reset&&(minutes<0||minutes>6000000))return 400;
    std::lock_guard<std::mutex> lock(store_mutex);
    if(custom_catalog_title(id)){
        auto store=read_custom_store_locked();
        for(auto& g:store["games"]){
            if(!g.is_object()||g.value("id","")!=id)continue;
            const std::int64_t next=reset?0:minutes;
            g["minutes"]=next;
            g["updatedAt"]=now_iso_utc();
            if(!write_custom_store_locked(store))return 500;
            out_minutes=next;
            return 200;
        }
        return 404;
    }
    if(real_catalog_title(id)){
        auto store=read_playtime_store_locked();
        if(reset){
            store["overrides"].erase(id);
            out_minutes=-1;
        }else{
            store["overrides"][id]={
                {"minutes",minutes},{"hours",minutes/60},{"extraMinutes",minutes%60},
                {"updatedAt",now_iso_utc()}
            };
            out_minutes=minutes;
        }
        if(!write_playtime_store_locked(store))return 500;
        return 200;
    }
    return 400;
}
bool read_custom_media(const std::string& filename,std::vector<unsigned char>& out_bytes,std::string& out_format,std::string& out_rev){
    out_bytes.clear();out_format.clear();out_rev.clear();
    if(!valid_custom_image_name(filename))return false;
    std::lock_guard<std::mutex> lock(store_mutex);
    FD dir(custom_covers_dir(false));
    if(dir.value<0)return false;
    auto bytes=read_fd_slot(dir.value,filename,custom_media_disk_limit,&out_rev);
    if(bytes.empty())return false;
    auto fmt=detect_image_format(bytes.data(),bytes.size());
    if(fmt.empty())return false;
    out_format=std::move(fmt);
    out_bytes=std::move(bytes);
    return true;
}
#ifdef TROFY_WEB_HELPER
std::string cached_catalog_revision(unsigned profile){
    std::lock_guard<std::mutex> lock(store_mutex);
    FD dir(directory(profile,false));if(dir.value<0)return {};
    FD file(openat(dir.value,"index.json",O_RDONLY|O_NOFOLLOW|O_CLOEXEC));struct stat value{};
    if(file.value<0||fstat(file.value,&value)||!S_ISREG(value.st_mode)||value.st_nlink!=1||value.st_size<=0||static_cast<std::uint64_t>(value.st_size)>index_limit)return {};
    return std::to_string(value.st_ino)+":"+std::to_string(value.st_size)+":"+std::to_string(value.st_mtim.tv_sec)+":"+std::to_string(value.st_mtim.tv_nsec);
}
int web_profile_lease(unsigned profile){
    const int fd=directory(profile,false);
    if(fd<0)return -1;
    if(flock(fd,LOCK_EX|LOCK_NB)!=0){close(fd);return -1;}
    return fd;
}
int rename_game_title(unsigned profile,const std::string& id,const std::string& title,std::string& out_title){
    if(!real_catalog_title(id))return 400;
    std::string clean=clean_text(title,120);
    std::lock_guard<std::mutex> lock(store_mutex);
    auto j=catalog(profile);
    if(!valid_catalog(j))return 503;
    for(auto& g:j["games"]){
        if(!g.is_object()||g.value("id","")!=id)continue;
        const std::string cur=g.value("title","");
        const bool editable=cur.empty()||cur==id||g.value("customTitle",false);
        if(!editable)return 403;
        if(clean.empty()||clean==id){
            g["title"]=id;
            g.erase("customTitle");
            out_title=id;
        }else{
            g["title"]=clean;
            g["customTitle"]=true;
            out_title=clean;
        }
        auto bytes=j.dump();
        if(bytes.size()>index_limit||!write_slot(profile,"index.json",bytes.data(),bytes.size()))return 500;
        return 200;
    }
    return 404;
}
int create_custom_game(const std::string& body_json,std::string& out_game_json){
    auto input=CatalogJson::parse(body_json,nullptr,false);
    if(!input.is_object())return 400;
    auto title=clean_text(input.value("title",std::string{}),120);
    if(title.empty())return 400;
    std::lock_guard<std::mutex> lock(store_mutex);
    auto store=read_custom_store_locked();
    if(store["games"].size()>=custom_games_max)return 409;
    auto id=next_custom_id(store);
    if(id.empty())return 507;
    unsigned max_order=0;
    for(const auto& g:store["games"])max_order=std::max(max_order,g.value("order",0u)+1u);
    auto platform=input.value("platform",std::string("PS5"));
    if(platform!="PS4"&&platform!="PS5")platform="PS5";
    auto last_played=input.value("lastPlayed",std::string{});
    if(!valid_iso_date(last_played))last_played.clear();
    auto npwr=input.value("linked_npwr",std::string{});
    if(npwr.empty())npwr=input.value("trophyNpwrId",std::string{});
    if(!npwr.empty()&&!valid_npwr_str(npwr))return 400;
    auto linked_capture=input.value("linkedCaptureTitleId",std::string{});
    if(!linked_capture.empty()&&!real_catalog_title(linked_capture))return 400;
    std::int64_t minutes=0;
    if(input.contains("minutes")&&input["minutes"].is_number_integer()){
        auto m=input["minutes"].get<std::int64_t>();
        if(m<0||m>6000000)return 400;
        minutes=m;
    }
    const auto ts=now_iso_utc();
    CatalogJson entry={
        {"id",id},{"title",title},{"platform",platform},
        {"genre",clean_text(input.value("genre",std::string{}),60)},
        {"description",clean_text(input.value("description",std::string{}),400,true)},
        {"order",max_order},{"minutes",minutes},{"lastPlayed",last_played},
        {"coverFile",""},{"backgroundFile",""},
        {"linked_npwr",npwr},{"linkedTitleId",""},
        {"linkedCaptureTitleId",linked_capture},
        {"createdAt",ts},{"updatedAt",ts}
    };
    store["games"].push_back(entry);
    if(!write_custom_store_locked(store))return 500;
    out_game_json=entry.dump(-1,' ',false,CatalogJson::error_handler_t::replace);
    return 201;
}
int update_custom_game(const std::string& id,const std::string& body_json,std::string& out_game_json){
    if(!custom_catalog_title(id))return 400;
    auto input=CatalogJson::parse(body_json,nullptr,false);
    if(!input.is_object())return 400;
    std::lock_guard<std::mutex> lock(store_mutex);
    auto store=read_custom_store_locked();
    for(auto& g:store["games"]){
        if(!g.is_object()||g.value("id","")!=id)continue;
        if(input.contains("title")&&input["title"].is_string()){
            auto t=clean_text(input["title"].get<std::string>(),120);
            if(t.empty())return 400;
            g["title"]=t;
        }
        if(input.contains("platform")&&input["platform"].is_string()){
            auto p=input["platform"].get<std::string>();
            if(p!="PS4"&&p!="PS5")return 400;
            g["platform"]=p;
        }
        if(input.contains("genre")&&input["genre"].is_string())g["genre"]=clean_text(input["genre"].get<std::string>(),60);
        if(input.contains("description")&&input["description"].is_string())g["description"]=clean_text(input["description"].get<std::string>(),400,true);
        if(input.contains("lastPlayed")&&input["lastPlayed"].is_string()){
            auto d=input["lastPlayed"].get<std::string>();
            if(!valid_iso_date(d))return 400;
            g["lastPlayed"]=d;
        }
        if(input.contains("order")&&input["order"].is_number_integer()){
            auto o=input["order"].get<std::int64_t>();
            if(o<0||o>100000)return 400;
            g["order"]=static_cast<unsigned>(o);
        }
        if(input.contains("minutes")&&input["minutes"].is_number_integer()){
            auto m=input["minutes"].get<std::int64_t>();
            if(m<0||m>6000000)return 400;
            g["minutes"]=m;
        }
        if((input.contains("linked_npwr")&&input["linked_npwr"].is_string())||(input.contains("trophyNpwrId")&&input["trophyNpwrId"].is_string())){
            auto npwr=input.contains("linked_npwr")&&input["linked_npwr"].is_string()?input["linked_npwr"].get<std::string>():input["trophyNpwrId"].get<std::string>();
            if(!npwr.empty()&&!valid_npwr_str(npwr))return 400;
            g["linked_npwr"]=npwr;
        }
        if(input.contains("linkedCaptureTitleId")&&input["linkedCaptureTitleId"].is_string()){
            auto cap=input["linkedCaptureTitleId"].get<std::string>();
            if(!cap.empty()&&!real_catalog_title(cap))return 400;
            g["linkedCaptureTitleId"]=cap;
        }
        if(input.contains("clearCover")&&input["clearCover"].is_boolean()&&input["clearCover"].get<bool>()){
            auto old=g.value("coverFile",std::string{});
            if(!old.empty()&&valid_custom_image_name(old)){FD cdir(custom_covers_dir(false));if(cdir.value>=0)(void)unlinkat(cdir.value,old.c_str(),0);}
            g["coverFile"]="";
        }
        if(input.contains("clearBackground")&&input["clearBackground"].is_boolean()&&input["clearBackground"].get<bool>()){
            auto old=g.value("backgroundFile",std::string{});
            if(!old.empty()&&valid_custom_image_name(old)){FD cdir(custom_covers_dir(false));if(cdir.value>=0)(void)unlinkat(cdir.value,old.c_str(),0);}
            g["backgroundFile"]="";
        }
        g["updatedAt"]=now_iso_utc();
        if(!write_custom_store_locked(store))return 500;
        out_game_json=g.dump(-1,' ',false,CatalogJson::error_handler_t::replace);
        return 200;
    }
    return 404;
}
int delete_custom_game(const std::string& id){
    if(!custom_catalog_title(id))return 400;
    std::lock_guard<std::mutex> lock(store_mutex);
    auto store=read_custom_store_locked();
    auto& list=store["games"];
    for(auto it=list.begin();it!=list.end();++it){
        if(!it->is_object()||it->value("id","")!=id)continue;
        auto cover=it->value("coverFile",std::string{});
        auto bg=it->value("backgroundFile",std::string{});
        list.erase(it);
        if(!write_custom_store_locked(store))return 500;
        FD cdir(custom_covers_dir(false));
        if(cdir.value>=0){
            if(!cover.empty()&&valid_custom_image_name(cover))(void)unlinkat(cdir.value,cover.c_str(),0);
            if(!bg.empty()&&valid_custom_image_name(bg))(void)unlinkat(cdir.value,bg.c_str(),0);
            (void)fsync(cdir.value);
        }
        return 200;
    }
    return 404;
}
int reorder_custom_games(const std::string& body_json,std::string& out_list_json){
    auto input=CatalogJson::parse(body_json,nullptr,false);
    if(!input.is_object()||!input.contains("ids")||!input["ids"].is_array())return 400;
    std::lock_guard<std::mutex> lock(store_mutex);
    auto store=read_custom_store_locked();
    std::map<std::string,unsigned> positions;
    unsigned pos=0;
    for(const auto& item:input["ids"]){
        if(!item.is_string())return 400;
        auto id=item.get<std::string>();
        if(!custom_catalog_title(id))return 400;
        if(!positions.contains(id))positions[id]=pos++;
    }
    for(auto& g:store["games"]){
        auto id=g.value("id",std::string{});
        auto it=positions.find(id);
        g["order"]=it!=positions.end()?it->second:pos++;
    }
    std::stable_sort(store["games"].begin(),store["games"].end(),[](const CatalogJson& a,const CatalogJson& b){
        auto ao=a.value("order",0u),bo=b.value("order",0u);
        return ao==bo?a.value("id","")<b.value("id",""):ao<bo;
    });
    if(!write_custom_store_locked(store))return 500;
    out_list_json=store.dump(-1,' ',false,CatalogJson::error_handler_t::replace);
    return 200;
}
int save_custom_media(const std::string& id,const std::string& kind,const unsigned char* bytes,std::size_t size,std::string& out_filename){
    if(!custom_catalog_title(id)||(kind!="cover"&&kind!="background")||!bytes||!size)return 400;
    if(size>custom_media_upload_limit)return 413;
    auto fmt=detect_image_format(bytes,size);
    if(fmt.empty())return 415;
    std::lock_guard<std::mutex> lock(store_mutex);
    auto store=read_custom_store_locked();
    CatalogJson* target=nullptr;
    for(auto& g:store["games"])if(g.is_object()&&g.value("id","")==id){target=&g;break;}
    if(!target)return 404;
    const std::string filename=id+(kind=="cover"?"_cover.":"_bg.")+fmt;
    const std::string field=kind=="cover"?"coverFile":"backgroundFile";
    const std::string previous=target->value(field,std::string{});
    FD cdir(custom_covers_dir(true));
    if(cdir.value<0)return 500;
    if(!write_fd_slot(cdir.value,filename,bytes,size,nullptr,0,custom_covers_quota)){
        return errno==ENOSPC?507:500;
    }
    if(!previous.empty()&&previous!=filename&&valid_custom_image_name(previous)){
        (void)unlinkat(cdir.value,previous.c_str(),0);
    }
    (*target)[field]=filename;
    (*target)["updatedAt"]=now_iso_utc();
    if(!write_custom_store_locked(store))return 500;
    out_filename=filename;
    return 200;
}
#endif
bool save_preferences(unsigned profile,const std::string& value){if(value.empty()||value.size()>4096)return false;auto j=CatalogJson::parse(value,nullptr,false);if(!j.is_object()||j.size()>24)return false;std::lock_guard<std::mutex> lock(store_mutex);return write_slot(profile,"preferences.json",value.data(),value.size());}
bool cached_artwork(unsigned profile,const std::string& kind,const std::string& title,OriginalImage& image,std::size_t budget){
 if((kind!="cover"&&kind!="background")||!real_catalog_title(title))return false;std::lock_guard<std::mutex> lock(store_mutex);FD dir(directory(profile,false));if(dir.value<0)return false;
 FD file(openat(dir.value,(kind+"-"+title+".argb").c_str(),O_RDONLY|O_NOFOLLOW|O_CLOEXEC));struct stat before{},after{};unsigned header[6]{};
 if(file.value<0||fstat(file.value,&before)||!S_ISREG(before.st_mode)||before.st_nlink!=1||read(file.value,header,sizeof header)!=sizeof header||memcmp(header,"TFA2",4))return false;
 auto expected=artwork_revision(profile,title);std::uint64_t saved=std::uint64_t(header[4])|(std::uint64_t(header[5])<<32);if(expected&&expected!=saved)return false;
 unsigned w=header[1],h=header[2];auto pixels=static_cast<std::size_t>(w)*h;
 if(!w||!h||w>8192||h>8192||pixels>original_image_pixels||pixels>budget/4||before.st_size!=static_cast<off_t>(sizeof header+pixels*4))return false;
 image.width=w;image.height=h;image.opaque=header[3]==1;image.argb.resize(pixels);auto bytes=reinterpret_cast<unsigned char*>(image.argb.data());std::size_t at=0;
 while(at<pixels*4){auto n=read(file.value,bytes+at,std::min<std::size_t>(65536,pixels*4-at));if(n<=0){image={};return false;}at+=n;}
 if(fstat(file.value,&after)||before.st_size!=after.st_size||before.st_mtime!=after.st_mtime){image={};return false;}return true;
}
bool save_artwork(unsigned profile,const std::string& kind,const std::string& title,const OriginalImage& image){if((kind!="cover"&&kind!="background")||!real_catalog_title(title)||!image.width||!image.height||image.argb.size()!=static_cast<std::size_t>(image.width)*image.height||image.argb.size()>original_image_pixels)return false;std::lock_guard<std::mutex> lock(store_mutex);unsigned header[6]{};memcpy(header,"TFA2",4);header[1]=image.width;header[2]=image.height;header[3]=image.opaque?1:0;auto revision=artwork_revision(profile,title);header[4]=revision;header[5]=revision>>32;return write_slot(profile,kind+"-"+title+".argb",header,sizeof header,image.argb.data(),image.argb.size()*4);}
}
#endif
