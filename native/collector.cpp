// GPL-3.0-or-later. Format observations: see docs/DATA_SOURCES.md.
// No console file write APIs. Normal SQLite locks are retained; WAL is refused.
#include "collector.hpp"
#include "media_counts.hpp"
#include "artwork.hpp"
#ifdef TROFY_READER_PAYLOAD
#include "jxr_image.hpp"
#endif
#include "reader_protocol.hpp"
#if !defined(TROFY_READER_TEST) && !defined(TROFY_READER_PAYLOAD) && defined(TROFY_LOCAL_READER)
#include "reader_broker.hpp"
#endif
#include "json.hpp"
#include "sqlite3.h"
#include "catalog_merge.hpp"
#include "system_language.hpp"
#if !defined(TROFY_READER_PAYLOAD) && !defined(TROFY_READER_TEST)
#include "persistent_store.hpp"
#elif defined(TROFY_DISK_HELPER)
#include "persistent_store.hpp"
#endif
#if defined(TROFY_WEB_HELPER) || defined(TROFY_DISK_HELPER)
#include "ps4_trophy.hpp"
#endif
extern "C" {
#include "sha256.h"
}
#include <algorithm>
#include <array>
#include <chrono>
#include <cerrno>
#include <cstring>
#include <dirent.h>
#include <fcntl.h>
#include <map>
#include <mutex>
#include <set>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>
#include <pthread.h>
using Json = nlohmann::json;
#if defined(TROFY_READER_TEST) && !defined(TROFY_READER_PAYLOAD)
#define raw_open open
#else
extern "C" int __real_open(const char*,int,...);
#define raw_open __real_open
#endif
#if defined(TROFY_READER_TEST) && !defined(TROFY_READER_PAYLOAD)
extern "C" int sceSystemServiceParamGetInt(int,int*) __attribute__((weak));
#endif
namespace trofy {
namespace {
std::array<const char*,4> preferred_languages(){
#if defined(TROFY_READER_TEST) && !defined(TROFY_READER_PAYLOAD)
    int id=-1;const int result=sceSystemServiceParamGetInt?sceSystemServiceParamGetInt(1,&id):-1;
#else
    const int id=reader_language_id.load();const int result=id<0?-1:0;
#endif
    return language_candidates(result,id);
}
#ifdef TROFY_READER_PAYLOAD
extern "C" bool trofy_payload_connected();
#endif
#if !defined(TROFY_READER_TEST) || defined(TROFY_READER_PAYLOAD)
extern "C" int sceUserServiceGetForegroundUser(int*);
#endif
bool same_profile(unsigned profile) {
#if defined(TROFY_READER_TEST) && !defined(TROFY_READER_PAYLOAD)
    (void)profile;return true;
#else
    int current=-1;return !sceUserServiceGetForegroundUser(&current)&&static_cast<unsigned>(current)==profile;
#endif
}
using Clock = std::chrono::steady_clock;
struct Context {
    std::atomic<bool>& cancel; Clock::time_point deadline;
    std::array<const char*,4> languages=preferred_languages();
    bool alive() const { return !cancel.load() && Clock::now()<deadline
#ifdef TROFY_READER_PAYLOAD
        && trofy_payload_connected()
#endif
        ; }
};
bool identifier(const std::string& id,const char* prefix,unsigned length) {
    if(id.size()!=length || id.compare(0,4,prefix))return false;
    for(unsigned i=4;i<9;i++)if(id[i]<'0'||id[i]>'9')return false;
    return length==9 || id.substr(9)=="_00";
}
// Refuse symlinks in every component, never resolve arbitrary user paths.
int checked_open(const std::string& path,int flags=O_RDONLY) {
    if(path.empty() || path[0]!='/' || path.size()>512 || path.find("/../")!=std::string::npos
       || path.find("/./")!=std::string::npos)return -1;
    for(size_t pos=1;(pos=path.find('/',pos))!=std::string::npos;pos++) {
        int fd=raw_open(path.substr(0,pos).c_str(),O_RDONLY|O_NOFOLLOW|O_DIRECTORY|O_CLOEXEC);
        if(fd<0)return -1;close(fd);
    }
    return raw_open(path.c_str(),flags|O_NOFOLLOW|O_CLOEXEC);
}
struct File {
    int fd=-1;struct stat original{};
    File(const std::string& path,size_t max) {
        fd=checked_open(path);
        if(fd>=0 && (fstat(fd,&original)||!S_ISREG(original.st_mode)||original.st_size<0
                     ||static_cast<uint64_t>(original.st_size)>max)){
            const int reason=original.st_size>0&&static_cast<uint64_t>(original.st_size)>max?EFBIG:errno;
            close(fd);fd=-1;errno=reason?reason:EINVAL;
        }
    }
    ~File(){if(fd>=0)close(fd);}
    bool stable()const {struct stat s{};return fd>=0&&!fstat(fd,&s)&&s.st_dev==original.st_dev&&s.st_ino==original.st_ino
        &&s.st_size==original.st_size&&s.st_mtime==original.st_mtime
        &&s.st_mtim.tv_nsec==original.st_mtim.tv_nsec;}
    std::vector<unsigned char> read(size_t offset,size_t size,const Context& context) {
        if(fd<0 || offset>static_cast<size_t>(original.st_size)||size>static_cast<size_t>(original.st_size)-offset)return {};
        std::vector<unsigned char> bytes(size);size_t at=0;
        while(at<size && context.alive()) {
            auto n=pread(fd,bytes.data()+at,std::min<size_t>(65536,size-at),offset+at);
            if(n<0&&errno==EINTR)continue;
            if(n<=0)return {};at+=static_cast<size_t>(n);
        }
        return at==size&&stable()?bytes:std::vector<unsigned char>{};
    }
};
uint32_t be32(const unsigned char* p){return uint32_t(p[0])<<24|uint32_t(p[1])<<16|uint32_t(p[2])<<8|p[3];}
uint64_t be64(const unsigned char* p){return uint64_t(be32(p))<<32|be32(p+4);}
bool zero(const unsigned char* p,size_t n){for(size_t i=0;i<n;i++)if(p[i])return false;return true;}
Json parse(const std::vector<unsigned char>& bytes,size_t limit=1024*1024) {
    if(bytes.empty()||bytes.size()>limit)return Json();
    bool valid=true;size_t nodes=0;std::map<int,std::set<std::string>> keys;
    auto callback=[&](int depth,Json::parse_event_t event,Json& item){
        if(depth>32||++nodes>(limit>1024*1024?200000u:16384u)){valid=false;return false;}
        if(event==Json::parse_event_t::object_start)keys[depth].clear();
        if(event==Json::parse_event_t::key && !keys[depth-1].insert(item.get<std::string>()).second)valid=false;
        return valid;
    };
    auto value=Json::parse(bytes.begin(),bytes.end(),callback,false);
    return valid&&!value.is_discarded()?value:Json();
}
std::string revision(const File& f){if(f.fd<0)return "absent";return std::to_string(f.original.st_ino)+":"+std::to_string(f.original.st_size)+":"+std::to_string(f.original.st_mtim.tv_sec)+":"+std::to_string(f.original.st_mtim.tv_nsec);}
std::string text(const Json& value,const char* key,size_t limit=200) {
    if(!value.is_object())return {};auto i=value.find(key);
    if(i==value.end()||!i->is_string())return {};auto result=i->get<std::string>();
    return !result.empty()&&result.size()<=limit*4&&result.find('\0')==std::string::npos?result:std::string{};
}
std::string trophy_iso_date(uint64_t milliseconds){
    if(milliseconds>32503680000000ULL)return {};
    auto days=milliseconds/86400000;unsigned year=1970,month=1;
    auto leap=[](unsigned y){return y%4==0&&(y%100!=0||y%400==0);};
    while(days>=365u+leap(year)){days-=365u+leap(year);year++;}
    unsigned lengths[]={31,28u+leap(year),31,30,31,30,31,31,30,31,30,31};
    while(month<12&&days>=lengths[month-1]){days-=lengths[month-1];month++;}
    unsigned seconds=static_cast<unsigned>((milliseconds/1000)%86400);char iso[32];
    snprintf(iso,sizeof iso,"%04u-%02u-%02uT%02u:%02u:%02uZ",year,month,static_cast<unsigned>(days)+1,
        seconds/3600,(seconds/60)%60,seconds%60);return iso;
}
struct State { int earned=-1;uint32_t flags=0;std::string earned_at{}; };
bool decode_state(const std::vector<unsigned char>& bytes,std::vector<State>& output) {
    if(bytes.size()<64||memcmp(bytes.data(),"T2PD",4)||be32(bytes.data()+4)!=0x10000
       ||be64(bytes.data()+8)!=1056||!zero(bytes.data()+16,16)||!zero(bytes.data()+40,24))return false;
    auto pages=be64(bytes.data()+32);if(!pages||pages>1024||64+pages*1056!=bytes.size())return false;
    std::vector<unsigned char> logical(pages*1024);
    for(size_t i=0;i<pages;i++){
        auto p=bytes.data()+64+i*1056;unsigned char hash[32];SHA256_CTX ctx;
        sha256_init(&ctx);sha256_update(&ctx,p,1024);sha256_final(&ctx,hash);
        if(memcmp(hash,p+1024,32))return false;memcpy(logical.data()+i*1024,p,1024);
    }
    auto p=logical.data();if(memcmp(p,"T2TD",4)||be32(p+4)!=0x10000||!zero(p+12,36))return false;
    auto entries=be32(p+8);if(!entries||entries>64||48+entries*32>logical.size())return false;
    size_t end=48+entries*32,states=0,definitions=0;uint32_t count=0,defcount=0,previous=0;
    for(unsigned i=0;i<entries;i++){
        auto r=p+48+i*32;auto tag=be32(r),size=be32(r+4),repeat=be32(r+12);auto offset=be64(r+16);
        if(tag<=previous||be32(r+8)!=1||!repeat||repeat>4096||be64(r+24)||offset!=end
           ||size>logical.size()||offset>logical.size()||repeat>(logical.size()-offset)/(size_t(size)+16))return false;
        previous=tag;
        for(unsigned n=0;n<repeat;n++){auto q=p+offset+n*(size_t(size)+16);
            if(be32(q)!=tag||be32(q+4)!=size||be64(q+8))return false;}
        if(tag==0x500){if(size!=192)return false;definitions=offset;defcount=repeat;}
        if(tag==0x800){if(size!=80)return false;states=offset;count=repeat;}
        end=offset+repeat*(size_t(size)+16);
    }
    if(!count||count>1000||count!=defcount||!zero(p+end,logical.size()-end))return false;
    output.resize(count);
    for(unsigned i=0;i<count;i++){
        auto r=p+states+i*96+16;
        if(be32(r)!=i||be32(p+definitions+i*208+16)!=i)return false;
        auto flags=be32(r+4);auto first=be64(r+16),second=be64(r+32);
        constexpr uint64_t epoch=62135596800000000ULL;
        constexpr uint64_t max_rel=253402300799999999ULL;
        const bool first_valid=first>=epoch&&first-epoch<=max_rel;
        const bool second_valid=second>=epoch&&second-epoch<=max_rel;
        // Preserve flag==0 (locked) and flag==16 (not earned, bit 0 unset with nonzero ts).
        // On PS5 FW 13.60, unlocked entries carry bit 0 (0x01), commonly with 0x10 (17)
        // and optional state bits, plus a valid unlock timestamp.
        const bool locked=(flags&1u)==0&&first==0&&second==0;
        const bool unlocked=(flags&1u)!=0&&(flags&~0xFFu)==0
            &&((first_valid&&(second==0||second_valid))||(first==0&&second_valid));
        const int earned=locked?0:unlocked?1:-1;
        const uint64_t stamp=first_valid?first:second;
        output[i]={earned,flags,earned==1&&stamp>=epoch?trophy_iso_date((stamp-epoch)/1000ULL):std::string{}};
    }
    return true;
}
struct Entry{size_t offset,size;};
bool package(File& source,const Context& context,Json& conf,Json& meta,std::map<std::string,Entry>& icons,bool need_metadata=true) {
    auto header=source.read(0,96,context);if(header.size()!=96)return false;
    auto p=header.data();auto count=be32(p+16);
    if(be32(p)!=0xb228c60a||be32(p+4)!=1||be64(p+8)!=uint64_t(source.original.st_size)
       ||be32(p+20)!=64||!count||count>4096)return false;
    auto table=source.read(96,count*64,context);if(table.size()!=count*64)return false;
    std::map<std::string,Entry> entries;std::vector<std::pair<size_t,size_t>> ranges;
    for(unsigned i=0;i<count;i++){
        auto r=table.data()+i*64;size_t n=0;while(n<32&&r[n]){if(r[n]<32||r[n]>126||r[n]=='/'||r[n]=='\\')return false;n++;}
        if(!n||!zero(r+n,32-n))return false;
        std::string name(reinterpret_cast<const char*>(r),n);auto offset=be64(r+32),size=be64(r+40);
        if(name=="."||name==".."||entries.contains(name)||offset<96+count*64||offset>uint64_t(source.original.st_size)
           ||size>uint64_t(source.original.st_size)-offset)return false;
        entries.emplace(name,Entry{size_t(offset),size_t(size)});if(size)ranges.emplace_back(offset,offset+size);
    }
    std::sort(ranges.begin(),ranges.end());for(size_t i=1;i<ranges.size();i++)if(ranges[i-1].second>ranges[i].first)return false;
    auto read_json=[&](const std::string& name){auto i=entries.find(name);return i!=entries.end()&&i->second.size<=1024*1024
        ?parse(source.read(i->second.offset,i->second.size,context)):Json();};
    conf=read_json("tropconf.json");auto language=text(conf,"defaultLanguage",15);
    if(language.empty()||language.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-")!=std::string::npos)return false;
    for(const auto* preferred:context.languages)if(*preferred&&entries.contains(std::string("tropmeta_")+preferred+".json")){language=preferred;break;}
    if(need_metadata){
        meta=read_json("tropmeta_"+language+".json");
        if(!conf.is_object()||!meta.is_object()||!source.stable())return false;
    }else{
        if(!conf.is_object()||!entries.contains("tropmeta_"+language+".json")||!source.stable())return false;
    }
    auto lower_ascii=[](std::string s){for(auto& c:s)if(c>='A'&&c<='Z')c=static_cast<char>(c-'A'+'a');return s;};
    std::map<std::string,Entry> lower_entries;
    for(const auto& [name,entry]:entries){
        auto low=lower_ascii(name);
        lower_entries.emplace(low,entry);
        if(low.size()==12&&low.compare(0,4,"trop")==0&&low.substr(8)==".png"
           &&low.find_first_not_of("0123456789",4)==8&&entry.size&&entry.size<=artwork_source_limit){
            icons.emplace(low,entry);
        }else if(low.size()==11&&low.compare(0,4,"trop")==0&&low.substr(7)==".png"
                 &&low.find_first_not_of("0123456789",4)==7&&entry.size&&entry.size<=artwork_source_limit){
            icons.emplace("trop0"+low.substr(4),entry);
        }
    }
    // The validated trophy set also contains the game's localized icon.
    // Keep only one known language; never use an arbitrary package pathname.
    std::vector<std::string> localized_icons;
    for(const auto* preferred:context.languages)if(*preferred)localized_icons.push_back(lower_ascii(std::string("icon0_")+preferred+".png"));
    localized_icons.push_back(lower_ascii("icon0_"+language+".png"));localized_icons.push_back("icon0.png");
    for(const auto& name:localized_icons){
        auto found=lower_entries.find(name);
        if(found!=lower_entries.end()&&found->second.size&&found->second.size<=artwork_source_limit){
            icons.emplace("game",found->second);break;
        }
    }
    return true;
}
std::string ucp_title_name(const Json& metadata) {
    if(!metadata.is_object())return {};
    auto pick=[&](const Json& obj)->std::string{
        if(!obj.is_object())return {};
        for(auto key:{"trophyTitleName","trophySetName","titleName","name"}){
            auto v=text(obj,key);
            if(!v.empty())return v;
        }
        for(auto gkey:{"trophyGroupMetadata","groupMetadata"}){
            auto it=obj.find(gkey);
            if(it!=obj.end()&&it->is_array()){
                for(const auto& g:*it){
                    if(g.is_object()&&text(g,"id",8)=="000"){
                        auto v=text(g,"name");
                        if(!v.empty())return v;
                    }
                }
            }
        }
        return {};
    };
    if(metadata.contains("metadata")){
        auto v=pick(metadata["metadata"]);
        if(!v.empty())return v;
    }
    return pick(metadata);
}
std::string binding(const std::string& path,const Context& context) {
    File file(path,4096);auto data=file.read(0,file.fd>=0?file.original.st_size:0,context);
    // Exact observed version/record layout. Reject all other layouts.
    if(data.size()!=532||be32(data.data())!=0xd294a018||be32(data.data()+4)!=1
       ||be64(data.data()+8)!=532||be64(data.data()+16)!=384||be64(data.data()+24)!=1)return {};
    std::string id(reinterpret_cast<const char*>(data.data()+132),12);
    return identifier(id,"NPWR",12)&&data[144]==0?id:std::string{};
}
// SQLite alone gets this read-only, exact-path open callback. Global app open
// remains denied; compiler/graphics libraries never obtain a file capability.
thread_local const char* database_path=nullptr;
int sqlite_open(const char* path,int flags,mode_t mode){(void)mode;
    if(!path||!database_path||strcmp(database_path,path)||(flags&O_ACCMODE)!=O_RDONLY||(flags&(O_CREAT|O_TRUNC|O_APPEND)))return -1;
    return checked_open(path,flags);
}
int descriptor_stat(const char* path,struct stat* s){int fd=checked_open(path);if(fd<0)return -1;int rc=fstat(fd,s);close(fd);return rc;}
struct DB{sqlite3* value=nullptr;~DB(){if(value)sqlite3_close(value);}};
struct ScopedDbPath{
    const char* prev;
    explicit ScopedDbPath(const char* p):prev(database_path){database_path=p;}
    ~ScopedDbPath(){database_path=prev;}
    ScopedDbPath(const ScopedDbPath&)=delete;
    ScopedDbPath& operator=(const ScopedDbPath&)=delete;
};
uint32_t le32(const unsigned char* p){return uint32_t(p[0])|uint32_t(p[1])<<8|uint32_t(p[2])<<16|uint32_t(p[3])<<24;}
bool capture_base(const std::string& name){
    if(name.size()!=24||name[8]!='_'||name[15]!='_')return false;
    for(size_t i=0;i<name.size();i++)if(i!=8&&i!=15&&(name[i]<'0'||name[i]>'9'))return false;
    return true;
}
bool capture_owner(const std::string& path,unsigned profile,const Context& context){
    File file(path,1024);auto bytes=file.read(0,1024,context);
    // Observed 1024-byte record: firmware-format header, then local user ID.
    // Unknown layouts stay unavailable; no scan for an ID at arbitrary offsets.
    return bytes.size()==1024&&le32(bytes.data())==0x13590001&&le32(bytes.data()+4)==profile
        &&bytes==file.read(0,1024,context);
}
uint64_t integer(const Json& value,const char* key,uint64_t max){
    if(!value.is_object()||!value.contains(key)||!value[key].is_number_integer())return UINT64_MAX;
    const auto& n=value[key];
    if(n.is_number_unsigned()){auto number=n.get<uint64_t>();return number<=max?number:UINT64_MAX;}
    auto number=n.get<int64_t>();return number>=0&&static_cast<uint64_t>(number)<=max?number:UINT64_MAX;
}
std::string capture_date(uint64_t milliseconds){
    if(milliseconds>32503680000000ULL)return {};
    auto days=milliseconds/86400000;unsigned year=1970,month=1;
    auto leap=[](unsigned y){return y%4==0&&(y%100!=0||y%400==0);};
    while(days>=365u+leap(year)){days-=365u+leap(year);year++;}
    unsigned lengths[]={31,28u+leap(year),31,30,31,30,31,31,30,31,30,31};
    while(month<12&&days>=lengths[month-1]){days-=lengths[month-1];month++;}
    unsigned seconds=static_cast<unsigned>((milliseconds/1000)%86400);char iso[32];
    snprintf(iso,sizeof iso,"%04u-%02u-%02uT%02u:%02u:%02uZ",year,month,static_cast<unsigned>(days)+1,
        seconds/3600,(seconds/60)%60,seconds%60);return iso;
}
std::vector<std::string> direct_entries(const std::string& path,const Context& context,unsigned& scanned,bool& partial,unsigned scan_limit=4096){
    std::vector<std::string> entries;int fd=checked_open(path,O_RDONLY|O_DIRECTORY);if(fd<0)return entries;
    DIR* dir=fdopendir(fd);if(!dir){close(fd);return entries;}
    while(context.alive()){
        auto entry=readdir(dir);if(!entry)break;
        if(++scanned>scan_limit){partial=true;break;}
        std::string name=entry->d_name;if(name!="."&&name!="..")entries.push_back(std::move(name));
    }
    if(!context.alive())partial=true;closedir(dir);std::sort(entries.begin(),entries.end());return entries;
}
std::string lower_ascii_str(std::string s){
    for(char& c:s)if(c>='A'&&c<='Z')c=static_cast<char>(c-'A'+'a');
    return s;
}
bool safe_path_component(const std::string& seg){
    if(seg.empty()||seg.size()>128||seg[0]=='.'||seg=="."||seg=="..")return false;
    for(unsigned char c:seg){
        if(!((c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||c=='.'||c=='_'||c=='-'))return false;
    }
    return true;
}
bool safe_media_segment(const std::string& seg){
    if(seg.empty()||seg.size()>128||seg[0]=='.'||seg=="."||seg=="..")return false;
    if(seg.find('/')!=std::string::npos||seg.find('\\')!=std::string::npos||seg.find("..")!=std::string::npos)return false;
    for(unsigned char c:seg){
        if(c<0x20||c==0x7f)return false;
    }
    return true;
}
std::string normalize_title_match(const std::string& input){
    std::string out;
    out.reserve(input.size());
    for(size_t i=0;i<input.size();++i){
        unsigned char c=static_cast<unsigned char>(input[i]);
        // Strip UTF-8 TM (E2 84 A2), R (C2 AE), C (C2 A9), smart quotes/dashes (E2 80 xx).
        if(c==0xE2&&i+2<input.size()){
            unsigned char b1=static_cast<unsigned char>(input[i+1]);
            unsigned char b2=static_cast<unsigned char>(input[i+2]);
            if((b1==0x84&&b2==0xA2)||(b1==0x80&&(b2>=0x90&&b2<=0x9F))){i+=2;continue;}
        }
        if(c==0xC2&&i+1<input.size()){
            unsigned char b1=static_cast<unsigned char>(input[i+1]);
            if(b1==0xAE||b1==0xA9||b1==0xA0){i+=1;continue;}
        }
        // Fold common Latin-1 accented letters (C3 80..BF).
        if(c==0xC3&&i+1<input.size()){
            unsigned char b1=static_cast<unsigned char>(input[i+1]);
            if((b1>=0x80&&b1<=0x85)||(b1>=0xA0&&b1<=0xA5)){out.push_back('a');++i;continue;}
            if((b1>=0x88&&b1<=0x8B)||(b1>=0xA8&&b1<=0xAB)){out.push_back('e');++i;continue;}
            if((b1>=0x8C&&b1<=0x8F)||(b1>=0xAC&&b1<=0xAF)){out.push_back('i');++i;continue;}
            if((b1>=0x92&&b1<=0x96)||(b1>=0xB2&&b1<=0xB6)){out.push_back('o');++i;continue;}
            if((b1>=0x99&&b1<=0x9C)||(b1>=0xB9&&b1<=0xBC)){out.push_back('u');++i;continue;}
            if(b1==0x87||b1==0xA7){out.push_back('c');++i;continue;}
            if(b1==0x91||b1==0xB1){out.push_back('n');++i;continue;}
        }
        if(c>='A'&&c<='Z')out.push_back(static_cast<char>(c-'A'+'a'));
        else if((c>='a'&&c<='z')||(c>='0'&&c<='9'))out.push_back(static_cast<char>(c));
        else if(c>=0x80)out.push_back(static_cast<char>(c));
    }
    return out;
}
std::string trofy_global_root_from_cache(const Roots& roots){
    if(roots.cache.empty())return {};
    auto slash=roots.cache.rfind('/');
    if(slash==std::string::npos||slash==0)return {};
    return roots.cache.substr(0,slash);
}
bool include_all_profiles(const Roots& roots){
    auto root=trofy_global_root_from_cache(roots);
    if(root.empty())return true;
    File prefs(root+"/preferences.json",16384);
    if(prefs.fd<0||prefs.original.st_size<=0)return true;
    std::string raw(static_cast<size_t>(prefs.original.st_size),'\0');
    size_t at=0;
    while(at<raw.size()){
        auto n=pread(prefs.fd,raw.data()+at,std::min<size_t>(4096,raw.size()-at),static_cast<off_t>(at));
        if(n<=0)return true;
        at+=static_cast<size_t>(n);
    }
    auto parsed=Json::parse(raw,nullptr,false);
    if(!parsed.is_object())return true;
    auto it=parsed.find("includeAllProfiles");
    if(it!=parsed.end()&&it->is_boolean())return it->get<bool>();
    return true;
}
std::string media_extension_if_valid(const std::string& category,const std::string& filename,bool allow_any_media=false){
    auto dot=filename.rfind('.');
    if(dot==std::string::npos||dot==0||dot+1>=filename.size())return {};
    auto ext=lower_ascii_str(filename.substr(dot+1));
    const bool is_img=(ext=="jxr"||ext=="png"||ext=="jpg"||ext=="jpeg");
    const bool is_vid=(ext=="webm"||ext=="mp4"||ext=="mkv"||ext=="mov");
    if(allow_any_media&&(is_img||is_vid))return ext;
    if(category=="photo"&&is_img)return ext;
    if(category=="video"&&is_vid)return ext;
    return {};
}
bool media_ext_is_video(const std::string& ext){
    auto low=lower_ascii_str(ext);
    return low=="mp4"||low=="webm"||low=="mkv"||low=="mov";
}
bool media_item_is_video(const Json& item){
    if(text(item,"kind",8)=="video")return true;
    if(media_ext_is_video(text(item,"format",8)))return true;
    auto id=text(item,"id",capture_key_limit);
    auto dot=id.rfind('.');
    return dot!=std::string::npos&&dot+1<id.size()&&media_ext_is_video(id.substr(dot+1));
}
std::string find_meta_media_ext(const std::vector<std::string>& entries,const std::string& base,const std::string& category){
    auto prefix=base+".";
    for(const auto& name:entries){
        if(name.size()<=prefix.size()||name.compare(0,prefix.size(),prefix)!=0)continue;
        auto raw_ext=name.substr(prefix.size());
        auto low=lower_ascii_str(raw_ext);
        if(category=="photo"&&(low=="jxr"||low=="png"||low=="jpg"||low=="jpeg"))return raw_ext;
        if(category=="video"&&(low=="webm"||low=="mp4"||low=="mkv"||low=="mov"))return raw_ext;
    }
    return {};
}
std::string capture_title_from_filename(const std::string& filename,const std::string& category){
    auto dot=filename.rfind('.');
    auto stem=dot==std::string::npos?filename:filename.substr(0,dot);
    if(stem.size()==24&&capture_base(stem))return category=="photo"?"Captura de tela":"Clipe de jogo";
    return stem.empty()?(category=="photo"?"Captura de tela":"Clipe de jogo"):stem;
}
std::string capture_date_from_stat(const struct stat& st,const std::string& filename){
    if(filename.size()>=15&&filename[8]=='_'){
        bool ok=true;
        for(size_t i=0;i<15;++i)if(i!=8&&(filename[i]<'0'||filename[i]>'9'))ok=false;
        if(ok){
            std::string iso=filename.substr(0,4)+"-"+filename.substr(4,2)+"-"+filename.substr(6,2)+"T"
                +filename.substr(9,2)+":"+filename.substr(11,2)+":"+filename.substr(13,2)+"Z";
            return iso;
        }
    }
    uint64_t ms=static_cast<uint64_t>(st.st_mtim.tv_sec)*1000ULL+static_cast<uint64_t>(st.st_mtim.tv_nsec/1000000ULL);
    return ms?capture_date(ms):std::string{};
}
void scan_av_content_db(const Roots& roots,unsigned profile,bool all_profiles,const std::set<std::string>& wanted_ids,
                        const std::map<std::string,std::string>& norm_titles,
                        const std::map<std::string,std::string>& explicit_links,
                        const Context& context,std::set<std::string>& seen_keys,Json& memories,std::size_t limit){
    if(roots.media!="/user/av_contents"||wanted_ids.empty()||memories.size()>=limit||!context.alive())return;
    const std::string db_path="/system_data/priv/mms/av_content.db";
    File file(db_path,128*1024*1024);
    if(file.fd<0)return;
    auto header=file.read(0,100,context);
    if(header.size()!=100||memcmp(header.data(),"SQLite format 3",16)||header[18]!=1||header[19]!=1)return;
    for(auto suffix:{"-wal","-journal"}){int sfd=checked_open(db_path+suffix);if(sfd>=0){close(sfd);return;}}
    auto vfs=sqlite3_vfs_find("unix");if(!vfs||!vfs->xSetSystemCall)return;
    if(vfs->xSetSystemCall(vfs,"open",reinterpret_cast<sqlite3_syscall_ptr>(sqlite_open))!=SQLITE_OK
       ||vfs->xSetSystemCall(vfs,"lstat",reinterpret_cast<sqlite3_syscall_ptr>(descriptor_stat))!=SQLITE_OK)return;
    ScopedDbPath guard(db_path.c_str());
    DB db;
    if(sqlite3_open_v2(db_path.c_str(),&db.value,SQLITE_OPEN_READONLY|SQLITE_OPEN_NOFOLLOW,"unix")!=SQLITE_OK)return;
    sqlite3_busy_timeout(db.value,80);
    sqlite3_db_config(db.value,SQLITE_DBCONFIG_TRUSTED_SCHEMA,0,nullptr);
    sqlite3_db_config(db.value,SQLITE_DBCONFIG_DEFENSIVE,1,nullptr);
    sqlite3_progress_handler(db.value,100,[](void* op)->int{return !static_cast<const Context*>(op)->alive();},const_cast<Context*>(&context));
    if(sqlite3_exec(db.value,"PRAGMA query_only=ON; PRAGMA cache_size=-1024;",nullptr,nullptr,nullptr)!=SQLITE_OK)return;
    // Discover candidate table & column names defensively without assuming one firmware schema.
    std::vector<std::string> tables;
    {
        sqlite3_stmt* st=nullptr;
        if(sqlite3_prepare_v2(db.value,"SELECT name FROM sqlite_master WHERE type='table' AND name LIKE '%content%' LIMIT 16",-1,&st,nullptr)==SQLITE_OK){
            while(context.alive()&&sqlite3_step(st)==SQLITE_ROW){
                auto p=sqlite3_column_text(st,0);
                if(p)tables.emplace_back(reinterpret_cast<const char*>(p));
            }
            sqlite3_finalize(st);
        }
    }
    char profile_hex[9]{};
    snprintf(profile_hex,sizeof profile_hex,"%08x",profile);
    for(const auto& tbl:tables){
        if(!context.alive()||memories.size()>=limit)break;
        if(!safe_path_component(tbl))continue;
        std::set<std::string> cols;
        {
            sqlite3_stmt* st=nullptr;
            std::string pragma="PRAGMA table_info(\""+tbl+"\")";
            if(sqlite3_prepare_v2(db.value,pragma.c_str(),-1,&st,nullptr)==SQLITE_OK){
                while(context.alive()&&sqlite3_step(st)==SQLITE_ROW){
                    auto p=sqlite3_column_text(st,1);
                    if(p)cols.insert(lower_ascii_str(reinterpret_cast<const char*>(p)));
                }
                sqlite3_finalize(st);
            }
        }
        std::string path_col;
        for(const char* c:{"file_path","filepath","path","media_path","content_path"}){
            if(cols.contains(c)){path_col=c;break;}
        }
        if(path_col.empty())continue;
        std::string user_col;
        if(!all_profiles){
            for(const char* c:{"user_id","userid","local_user_id","owner_id"}){
                if(cols.contains(c)){user_col=c;break;}
            }
        }
        std::string sql="SELECT \""+path_col+"\" FROM \""+tbl+"\"";
        if(!user_col.empty())sql+=" WHERE lower(CAST(\""+user_col+"\" AS TEXT))=?1";
        sql+=" LIMIT 2048";
        sqlite3_stmt* st=nullptr;
        if(sqlite3_prepare_v2(db.value,sql.c_str(),-1,&st,nullptr)!=SQLITE_OK)continue;
        if(!user_col.empty())sqlite3_bind_text(st,1,profile_hex,-1,SQLITE_TRANSIENT);
        while(context.alive()&&memories.size()<limit&&sqlite3_step(st)==SQLITE_ROW){
            auto raw=sqlite3_column_text(st,0);
            if(!raw)continue;
            std::string full(reinterpret_cast<const char*>(raw));
            const std::string prefix="/user/av_contents/";
            if(!full.starts_with(prefix))continue;
            std::string key=full.substr(prefix.size());
            if(key.size()>capture_key_limit||key.find("..")!=std::string::npos||key.find('\\')!=std::string::npos)continue;
            std::vector<std::string> parts;size_t s0=0;
            for(size_t i=0;i<=key.size();++i)if(i==key.size()||key[i]=='/'){parts.push_back(key.substr(s0,i-s0));s0=i+1;}
            if(parts.size()<4||parts.size()>8)continue;
            if(parts[0]!="photo"&&parts[0]!="video")continue;
            if(parts[1]=="thumbnails"||parts[1]=="cache")continue;
            bool ok_parts=true;
            for(const auto& part:parts)if(!safe_media_segment(part)){ok_parts=false;break;}
            if(!ok_parts)continue;
            std::string matched_id;
            if(wanted_ids.contains(parts[2])){
                matched_id=parts[2];
            }else if(auto it=explicit_links.find(parts[1]+"/"+parts[2]);it!=explicit_links.end()){
                matched_id=it->second;
            }else if(auto it2=norm_titles.find(normalize_title_match(parts[2]));it2!=norm_titles.end()){
                matched_id=it2->second;
            }
            if(matched_id.empty())continue;
            auto suffix=media_extension_if_valid(parts[0],parts.back(),parts[1]=="_QkVidEdt");
            if(suffix.empty()||seen_keys.contains(key))continue;
            const bool is_vid=media_ext_is_video(suffix);
            File media(roots.media+"/"+key,is_vid?8ULL*1024*1024*1024:capture_source_limit);
            if(media.fd<0||media.original.st_size<=0)continue;
            seen_keys.insert(key);
            memories.push_back({
                {"id",key},{"gameId",matched_id},{"title",capture_title_from_filename(parts.back(),is_vid?"video":"photo")},
                {"kind",is_vid?"video":"image"},{"format",suffix},{"hdr",suffix=="jxr"},
                {"date",capture_date_from_stat(media.original,parts.back())},{"durationMs",0},{"trophyIds",Json::array()}
            });
        }
        sqlite3_finalize(st);
    }
}
struct DirectMediaCandidate {
    std::string key,game_id,category,filename,date,title,format;
};
void scan_direct_dir(const std::string& abs_dir,const std::string& rel_dir,const std::string& game_id,
                     const std::string& category,unsigned depth,unsigned& scanned,bool& partial,
                     const Context& context,const std::set<std::string>& seen_keys,
                     std::vector<DirectMediaCandidate>& out,std::size_t max_candidates,unsigned scan_limit,
                     bool allow_any_media=false,bool all_profiles=true,unsigned profile=0){
    if(depth>4||!context.alive()||out.size()>=max_candidates||scanned>scan_limit)return;
    int fd=checked_open(abs_dir,O_RDONLY|O_DIRECTORY);
    if(fd<0)return;
    DIR* dir=fdopendir(fd);
    if(!dir){close(fd);return;}
    std::vector<std::string> names;
    while(context.alive()){
        auto entry=readdir(dir);
        if(!entry)break;
        if(++scanned>scan_limit){partial=true;break;}
        std::string name=entry->d_name;
        if(name=="."||name==".."||!safe_media_segment(name))continue;
        names.push_back(std::move(name));
    }
    closedir(dir);
    std::sort(names.begin(),names.end(),std::greater<std::string>());
    for(const auto& name:names){
        if(!context.alive()||out.size()>=max_candidates||scanned>scan_limit){partial=true;break;}
        std::string abs_path=abs_dir+"/"+name;
        std::string rel_path=rel_dir+"/"+name;
        if(rel_path.size()>capture_key_limit)continue;
        struct stat st{};
        if(descriptor_stat(abs_path.c_str(),&st)!=0)continue;
        if(S_ISDIR(st.st_mode)){
            scan_direct_dir(abs_path,rel_path,game_id,category,depth+1,scanned,partial,context,seen_keys,out,max_candidates,scan_limit,allow_any_media,all_profiles,profile);
        }else if(S_ISREG(st.st_mode)&&st.st_size>0){
            auto ext=media_extension_if_valid(category,name,allow_any_media);
            if(ext.empty()||seen_keys.contains(rel_path))continue;
            if(!all_profiles&&rel_path.find("/NPXS40087/")!=std::string::npos){
                auto dot=name.rfind('.');
                if(dot==24&&capture_base(name.substr(0,24))){
                    if(!capture_owner(abs_dir+"/"+name.substr(0,24)+".dat",profile,context))continue;
                }
            }
            const std::string item_cat=media_ext_is_video(ext)?"video":"photo";
            out.push_back({rel_path,game_id,item_cat,name,capture_date_from_stat(st,name),capture_title_from_filename(name,item_cat),ext});
        }
    }
}
std::string match_capture_subfolder(const std::string& ns_name,const std::string& folder,
                                    const std::set<std::string>& wanted_ids,
                                    const std::map<std::string,std::string>& explicit_links,
                                    const std::map<std::string,std::string>& norm_titles){
    if(wanted_ids.contains(folder))return folder;
    if(auto it=explicit_links.find(ns_name+"/"+folder);it!=explicit_links.end())return it->second;
    if(auto it=explicit_links.find(folder);it!=explicit_links.end())return it->second;
    const auto norm=normalize_title_match(folder);
    if(norm.size()<3)return {};
    if(auto it=norm_titles.find(norm);it!=norm_titles.end())return it->second;
    if(norm.size()>=6){
        std::string best_id;
        size_t best_len=0;
        for(const auto& [gnorm,gid]:norm_titles){
            if(gnorm.size()<6)continue;
            if(norm.starts_with(gnorm)||gnorm.starts_with(norm)||norm.find(gnorm)!=std::string::npos||gnorm.find(norm)!=std::string::npos){
                if(gnorm.size()>best_len){best_len=gnorm.size();best_id=gid;}
            }
        }
        return best_id;
    }
    return {};
}
void collect_captures(const Roots& roots,unsigned profile,const Context& parent,Json& snapshot,
                      const std::map<std::string,std::string>& bindings,const std::string& after,const std::string& trophy_filter,
                      std::size_t limit=12,unsigned scan_limit=4096,int budget_ms=350,
                      const std::map<std::string,std::string>& extra_explicit_links={},
                      const std::map<std::string,std::string>& extra_titles={}){
    if(roots.media.empty())return;
    Context context{parent.cancel,std::min(parent.deadline,Clock::now()+std::chrono::milliseconds(budget_ms))};
    const bool all_profiles=include_all_profiles(roots);
    unsigned scanned=0,skipped=0,format=0;bool partial=false,more=false;std::string cursor=after;
    std::set<std::string> seen_keys;
    std::set<std::string> wanted_ids;
    std::map<std::string,std::string> norm_titles;
    std::map<std::string,std::string> explicit_links=extra_explicit_links;
    bool unified_page=false;
    std::size_t unified_offset=0;
    std::string filter_kind;
    if(after.starts_with("p:")){
        auto num=after.substr(2);
        if(num.empty()||num.find_first_not_of("0123456789")!=std::string::npos)return;
        unified_page=true;
        unified_offset=static_cast<std::size_t>(std::strtoull(num.c_str(),nullptr,10));
    }else if(after.starts_with("f:video:")||after.starts_with("f:photo:")){
        const bool is_vid=after.starts_with("f:video:");
        auto num=after.substr(8);
        if(num.empty()||num.find_first_not_of("0123456789")!=std::string::npos)return;
        unified_page=true;
        filter_kind=is_vid?"video":"photo";
        unified_offset=static_cast<std::size_t>(std::strtoull(num.c_str(),nullptr,10));
    }
    struct Candidate {std::string id,category,shard,base,path,position,matched_ext;};
    std::vector<Candidate> candidates;
    // On single-game demand (first page or unified continuation/filter page),
    // collect Layer 1 + Layer 2 together so counts, sorting, filtering and
    // pagination ALWAYS share one exact source of truth and never drop Layer-2 videos/photos.
    const auto window=limit;
    const bool count_all=trophy_filter.empty()&&snapshot["games"].size()==1&&(after.empty()||unified_page);
    if(count_all)limit=std::max<std::size_t>(limit,8192);
    // Layer 1: Enumerate .meta entries across NPXS40087 (case-insensitive extensions).
    for(const auto& game:snapshot["games"]){
      auto id=game["id"].get<std::string>();
      wanted_ids.insert(id);
      auto gtitle=text(game,"title",120);
      if(!gtitle.empty()&&gtitle!=id){
          auto nt=normalize_title_match(gtitle);
          if(nt.size()>=3)norm_titles.emplace(nt,id);
      }
      auto link=text(game,"linkedCaptureTitleId",140);
      if(link.empty())link=text(game,"linkedTitleId",140);
      if(!link.empty())explicit_links.emplace(link,id);
      for(const auto& category:{std::string("photo"),std::string("video")}){
        auto directory=roots.media+"/"+category+"/NPXS40087/"+id;
        for(const auto& shard:direct_entries(directory,context,scanned,partial,scan_limit)){
          if(shard.size()!=3||shard.find_first_not_of("0123456789abcdef")!=std::string::npos)continue;
          auto shard_entries=direct_entries(directory+"/"+shard,context,scanned,partial,scan_limit);
          for(const auto& filename:shard_entries){
            if(filename.size()!=29||filename.substr(24)!=".meta"||!capture_base(filename.substr(0,24)))continue;
            auto base=filename.substr(0,24),position=base+"/"+category+"/"+shard;
            if(!after.empty()&&!unified_page&&position>=after)continue;
            auto matched_ext=find_meta_media_ext(shard_entries,base,category);
            candidates.push_back({id,category,shard,base,directory+"/"+shard+"/"+base,position,std::move(matched_ext)});
          }
          if(!context.alive()||scanned>scan_limit)break;
        }
        if(!context.alive()||scanned>scan_limit)break;
      }
      if(!context.alive()||scanned>scan_limit)break;
    }
    for(const auto& [gid,gt]:extra_titles){
        if(gt.empty()||gt==gid)continue;
        auto nt=normalize_title_match(gt);
        if(nt.size()>=3)norm_titles.emplace(nt,gid);
    }
    std::sort(candidates.begin(),candidates.end(),[](const Candidate& a,const Candidate& b){return a.position>b.position;});
    for(const auto& candidate:candidates){
        if(!context.alive()){partial=true;break;}
        if(snapshot["memories"].size()>=limit){more=true;break;}
        auto before=snapshot["memories"].size();
        auto process=[&]{
            auto base=candidate.base,path=candidate.path;
            auto id=candidate.id,category=candidate.category,shard=candidate.shard;
            if(!all_profiles&&!capture_owner(path+".dat",profile,context)){skipped++;return;}
            File meta(path+".meta",16384);auto bytes=meta.read(0,meta.fd>=0?meta.original.st_size:0,context);
            std::string date_str;
            uint64_t duration_ms=0;
            if(bytes.empty()||bytes!=meta.read(0,bytes.size(),context)){
                if(!all_profiles){format++;return;}
            }else{
                auto data=parse(bytes);auto meta_id=text(data,"appVerTitleId",9);
                if(!all_profiles&&(meta_id!=id&&!(meta_id.empty()&&identifier(id,"NPXS",9)))){format++;return;}
                if(data.contains("segmentInfo")){
                    auto start=integer(data["segmentInfo"],"start",32503680000000ULL);
                    auto end=integer(data["segmentInfo"],"end",32503680000000ULL);
                    if(start!=UINT64_MAX&&end!=UINT64_MAX&&end>=start&&end-start<=3600000){
                        date_str=capture_date(start);
                        duration_ms=end-start;
                    }else if(!all_profiles){format++;return;}
                }else if(!all_profiles){format++;return;}
            }
            std::string suffix;
            struct stat media_st{};
            const uint64_t media_cap=category=="photo"?capture_source_limit:8*1024*1024*1024ULL;
            if(!candidate.matched_ext.empty()){
                File media(path+"."+candidate.matched_ext,media_cap);
                if(media.fd>=0&&media.original.st_size>0){suffix=candidate.matched_ext;media_st=media.original;}
            }
            if(suffix.empty()){
                auto extensions=category=="photo"?std::vector<std::string>{"jxr","png","jpg","jpeg","JXR","PNG","JPG","JPEG"}:std::vector<std::string>{"webm","mp4","WEBM","MP4","mkv","mov"};
                for(const auto& extension:extensions){File media(path+"."+extension,media_cap);
                    if(media.fd>=0&&media.original.st_size>0){suffix=extension;media_st=media.original;break;}}
            }
            if(suffix.empty()){skipped++;return;}
            auto low_suffix=lower_ascii_str(suffix);
            const bool is_vid=media_ext_is_video(low_suffix);
            if(date_str.empty())date_str=capture_date_from_stat(media_st,base+"."+suffix);
            auto key=category+"/NPXS40087/"+id+"/"+shard+"/"+base+"."+suffix;
            seen_keys.insert(key);
            Json item={{"id",key},{"gameId",id},{"title",is_vid?"Clipe de jogo":"Captura de tela"},
                       {"kind",is_vid?"video":"image"},{"format",low_suffix},{"hdr",low_suffix=="jxr"},
                       {"date",std::move(date_str)},{"durationMs",duration_ms},{"trophyIds",Json::array()}};
            File ext(path+".ext",8192);auto extra=ext.read(0,ext.fd>=0?ext.original.st_size:0,context);
            auto links=parse(extra);auto bound=bindings.find(id);
            if(!extra.empty()&&extra==ext.read(0,extra.size(),context)&&integer(links,"version",3)==3
               &&links.contains("trophy")&&links["trophy"].is_array()&&links["trophy"].size()<=8&&bound!=bindings.end()){
                for(const auto& link:links["trophy"]){
                    auto trophy=integer(link,"trophyId",9999);if(trophy==UINT64_MAX||text(link,"trophyTitleId",12)!=bound->second)continue;
                    char number[5];snprintf(number,sizeof number,"%04u",static_cast<unsigned>(trophy));
                    auto trophy_id=id+"-"+number;
                    auto found=std::find_if(snapshot["trophies"].begin(),snapshot["trophies"].end(),[&](const Json& t){return t["id"]==trophy_id;});
                    if(found!=snapshot["trophies"].end())item["trophyIds"].push_back(trophy_id);
                }
            }
            if(!trophy_filter.empty()&&std::find(item["trophyIds"].begin(),item["trophyIds"].end(),Json(trophy_filter))==item["trophyIds"].end())return;
            snapshot["memories"].push_back(std::move(item));
        };
        process();
        if(!context.alive()){if(snapshot["memories"].size()>before)cursor=candidate.position;partial=true;break;}
        cursor=candidate.position;
    }
    // Layer 2 (when not filtering by a specific trophy & room remains on first or unified page):
    // Query av_content.db read-only and scan ALL top-level capture namespaces
    // (explicitly covering _QkVidEdt, NPXS40087, and NPXS20001) recursively.
    if(trophy_filter.empty()&&(after.empty()||unified_page)&&!more&&snapshot["memories"].size()<limit&&context.alive()){
        scan_av_content_db(roots,profile,all_profiles,wanted_ids,norm_titles,explicit_links,context,seen_keys,snapshot["memories"],limit);
        if(snapshot["memories"].size()<limit&&context.alive()){
            std::vector<DirectMediaCandidate> direct_items;
            const std::size_t max_direct=std::max<std::size_t>(limit*2,64);
            // 2a. Explicit wanted Title IDs under NPXS40087 / NPXS20001.
            for(const auto& id:wanted_ids){
                if(!context.alive()||direct_items.size()>=max_direct)break;
                for(const auto& app_ns:{std::string("NPXS40087"),std::string("NPXS20001")}){
                    for(const auto& category:{std::string("photo"),std::string("video")}){
                        if(!context.alive()||direct_items.size()>=max_direct)break;
                        std::string rel=category+"/"+app_ns+"/"+id;
                        std::string abs=roots.media+"/"+rel;
                        bool dir_partial=false;
                        scan_direct_dir(abs,rel,id,category,0,scanned,dir_partial,context,seen_keys,direct_items,max_direct,scan_limit,false,all_profiles,profile);
                        if(dir_partial)partial=true;
                    }
                }
            }
            // 2b. Scan ALL top-level folders under video/ and photo/ (explicitly including _QkVidEdt).
            for(const auto& category:{std::string("video"),std::string("photo")}){
                if(!context.alive()||direct_items.size()>=max_direct)break;
                std::set<std::string> top_folders={"_QkVidEdt"};
                unsigned top_scanned=0;bool top_partial=false;
                for(const auto& ns:direct_entries(roots.media+"/"+category,context,top_scanned,top_partial,128)){
                    if(!safe_media_segment(ns)||ns=="NPXS40087"||ns=="NPXS20001"||ns=="thumbnails"||ns=="cache")continue;
                    top_folders.insert(ns);
                }
                for(const auto& ns_name:top_folders){
                    if(!context.alive()||direct_items.size()>=max_direct)break;
                    const bool is_qk=(ns_name=="_QkVidEdt");
                    const std::string ns_abs=roots.media+"/"+category+"/"+ns_name;
                    unsigned ns_scanned=0;bool ns_partial=false;
                    for(const auto& sub:direct_entries(ns_abs,context,ns_scanned,ns_partial,512)){
                        if(!context.alive()||direct_items.size()>=max_direct)break;
                        if(!safe_media_segment(sub))continue;
                        std::string matched=match_capture_subfolder(ns_name,sub,wanted_ids,explicit_links,norm_titles);
                        if(matched.empty())continue;
                        std::string rel=category+"/"+ns_name+"/"+sub;
                        std::string abs=ns_abs+"/"+sub;
                        bool dir_partial=false;
                        scan_direct_dir(abs,rel,matched,category,0,scanned,dir_partial,context,seen_keys,direct_items,max_direct,scan_limit,is_qk,all_profiles,profile);
                        if(dir_partial)partial=true;
                    }
                    if(ns_partial)partial=true;
                }
            }
            std::sort(direct_items.begin(),direct_items.end(),[](const DirectMediaCandidate& a,const DirectMediaCandidate& b){
                return a.date==b.date?a.key>b.key:a.date>b.date;
            });
            for(auto& item:direct_items){
                if(snapshot["memories"].size()>=limit)break;
                if(!seen_keys.insert(item.key).second)continue;
                snapshot["memories"].push_back({
                    {"id",std::move(item.key)},{"gameId",std::move(item.game_id)},{"title",std::move(item.title)},
                    {"kind",media_ext_is_video(item.format)?"video":"image"},{"format",std::move(item.format)},{"hdr",item.format=="jxr"},
                    {"date",std::move(item.date)},{"durationMs",0},{"trophyIds",Json::array()}
                });
            }
        }
    }
    auto& items=snapshot["memories"];
    std::sort(items.begin(),items.end(),[](const Json& a,const Json& b){
        auto ad=a.value("date",""),bd=b.value("date","");
        return ad==bd?a.value("id","")>b.value("id",""):ad>bd;
    });
    if(count_all){
        const bool complete=!partial&&!more&&context.alive()&&items.size()<limit;
        snapshot["mediaCountsComplete"]=complete;
        if(complete){
            trofy::MediaCounts counts;
            for(const auto& item:items)counts.add(media_item_is_video(item));
            snapshot["mediaTotal"]=counts.total;
            snapshot["mediaPhotos"]=counts.photos;
            snapshot["mediaVideos"]=counts.videos;
        }
        if(!filter_kind.empty()){
            Json filtered=Json::array();
            const bool want_video=(filter_kind=="video");
            for(auto& item:items){
                if(media_item_is_video(item)==want_video)filtered.push_back(std::move(item));
            }
            items=std::move(filtered);
        }
        if(unified_offset>0){
            if(unified_offset>=items.size())items.clear();
            else items.erase(items.begin(),items.begin()+unified_offset);
        }
        if(items.size()>window){
            items.erase(items.begin()+window,items.end());
            cursor=(filter_kind.empty()?std::string("p:"):("f:"+filter_kind+":"))+std::to_string(unified_offset+window);
            more=true;
        }else if(!partial){
            cursor.clear();
            more=false;
        }
    }
    if(partial&&cursor!=after)more=true;
    snapshot["mediaCursor"]=cursor;snapshot["mediaMore"]=more;
    snapshot["diagnostics"].push_back("MEDIA:OK:"+std::to_string(snapshot["memories"].size())+":SKIP:"+std::to_string(skipped)
        +":FORMAT:"+std::to_string(format)+(all_profiles?":ALL":":OWN")+(partial?":PARTIAL":":DONE"));
    if(partial)snapshot["partial"]=true;
}

std::string binding_from_captures(const Roots& roots,const std::string& title,unsigned profile,const Context& parent) {
    if(roots.media.empty())return {};
    Context context{parent.cancel,std::min(parent.deadline,Clock::now()+std::chrono::milliseconds(80))};
    unsigned scanned=0,checked=0;bool partial=false;
    for(const auto& category:{std::string("photo"),std::string("video")}){
        auto directory=roots.media+"/"+category+"/NPXS40087/"+title;
        for(const auto& shard:direct_entries(directory,context,scanned,partial)){
            if(shard.size()!=3||shard.find_first_not_of("0123456789abcdef")!=std::string::npos)continue;
            for(const auto& filename:direct_entries(directory+"/"+shard,context,scanned,partial)){
                if(filename.size()!=28||filename.substr(24)!=".ext"||!capture_base(filename.substr(0,24)))continue;
                if(!context.alive()||++checked>64)return {};
                auto path=directory+"/"+shard+"/"+filename.substr(0,24);
                if(!capture_owner(path+".dat",profile,context))continue;
                File ext(path+".ext",8192);auto extra=ext.read(0,ext.fd>=0?ext.original.st_size:0,context);
                if(extra.empty()||extra!=ext.read(0,extra.size(),context))continue;
                auto links=parse(extra);
                if(integer(links,"version",3)!=3||!links.contains("trophy")||!links["trophy"].is_array())continue;
                for(const auto& link:links["trophy"]){
                    auto npwr=text(link,"trophyTitleId",12);
                    if(identifier(npwr,"NPWR",12))return npwr;
                }
            }
            if(!context.alive())return {};
        }
    }
    return {};
}

struct CachedState { std::string rev; std::vector<State> states; std::uint64_t touched=0; };
struct CachedUcp { std::string rev; std::map<std::string,Entry> entries; std::uint64_t touched=0; };
struct CachedNpwr { std::string rev, npwr; std::uint64_t touched=0; };
std::mutex artwork_cache_mutex;
std::uint64_t artwork_cache_tick=0;
std::map<std::string,CachedState> state_cache;
std::map<std::string,CachedUcp> ucp_cache;
std::map<std::string,CachedNpwr> npwr_cache;

template<class M> void trim_lru(M& m,std::size_t max_entries){
    while(m.size()>max_entries){
        auto oldest=m.begin();
        for(auto it=m.begin();it!=m.end();++it)if(it->second.touched<oldest->second.touched)oldest=it;
        m.erase(oldest);
    }
}

std::string resolve_npwr(const Roots& roots,const std::string& title,unsigned profile,const Context& context) {
    auto base=roots.metadata+"/"+title;
    auto npwr=binding(base+"/trophy2/npbind.dat",context);
    if(npwr.empty())npwr=binding(base+"/uds/npbind.dat",context);
    if(npwr.empty()&&!roots.cache.empty()){
        File cache(roots.cache+"/index.json",4*1024*1024);
        if(cache.fd>=0){
            auto rev=revision(cache);
            auto ckey=std::to_string(profile)+":"+title;
            {
                std::lock_guard<std::mutex> lock(artwork_cache_mutex);
                auto it=npwr_cache.find(ckey);
                if(it!=npwr_cache.end()&&it->second.rev==rev){
                    it->second.touched=++artwork_cache_tick;
                    if(!it->second.npwr.empty())return it->second.npwr;
                }
            }
            auto cached=parse(cache.read(0,cache.original.st_size,context),4*1024*1024);
            if(cached.is_object()&&cached.contains("games")&&cached["games"].is_array()){
                std::lock_guard<std::mutex> lock(artwork_cache_mutex);
                for(const auto& g:cached["games"]){
                    if(!g.is_object())continue;
                    auto gid=text(g,"id",9);auto prev=text(g,"trophyBinding",12);
                    if(!gid.empty()&&identifier(prev,"NPWR",12)){
                        npwr_cache[std::to_string(profile)+":"+gid]={rev,prev,++artwork_cache_tick};
                        if(gid==title)npwr=prev;
                    }
                }
                trim_lru(npwr_cache,64);
            }
        }
    }
    if(npwr.empty())npwr=binding_from_captures(roots,title,profile,context);
    return npwr;
}

Json activity(const std::string& path,unsigned profile,const Context& context,bool& partial,std::string& diagnostic,const Json& cached,Json& session_cache) {
    partial=true;
    Context query_context{context.cancel,std::min(context.deadline,Clock::now()+std::chrono::milliseconds(1000))};
    Json games=Json::object();File file(path,256*1024*1024);
    if(file.fd<0){diagnostic="DB:OPEN:"+std::to_string(errno);return games;}
    diagnostic="DB:HEADER";auto header=file.read(0,100,context);
    if(header.size()!=100||memcmp(header.data(),"SQLite format 3",16)||header[18]!=1||header[19]!=1)return games;
    for(auto suffix:{"-wal","-journal"}){int fd=checked_open(path+suffix);if(fd>=0){close(fd);diagnostic="DB:SIDECAR";return games;}}
    diagnostic="DB:VFS";
    auto vfs=sqlite3_vfs_find("unix");if(!vfs||!vfs->xSetSystemCall)return games;
    if(vfs->xSetSystemCall(vfs,"open",reinterpret_cast<sqlite3_syscall_ptr>(sqlite_open))!=SQLITE_OK
       ||vfs->xSetSystemCall(vfs,"lstat",reinterpret_cast<sqlite3_syscall_ptr>(descriptor_stat))!=SQLITE_OK)return games;
    database_path=path.c_str();DB db;
    int open_status=sqlite3_open_v2(path.c_str(),&db.value,SQLITE_OPEN_READONLY|SQLITE_OPEN_NOFOLLOW,"unix");
    if(open_status!=SQLITE_OK){diagnostic="DB:SQLITE:"+std::to_string(open_status);return games;}
    diagnostic="DB:TRANSACTION";
    sqlite3_busy_timeout(db.value,100);sqlite3_limit(db.value,SQLITE_LIMIT_LENGTH,65536);
    sqlite3_db_config(db.value,SQLITE_DBCONFIG_TRUSTED_SCHEMA,0,nullptr);
    sqlite3_db_config(db.value,SQLITE_DBCONFIG_DEFENSIVE,1,nullptr);
    sqlite3_progress_handler(db.value,100,[](void* opaque)->int{return !static_cast<const Context*>(opaque)->alive();},&query_context);
    if(sqlite3_exec(db.value,"PRAGMA query_only=ON; PRAGMA cache_size=-1024; BEGIN",nullptr,nullptr,nullptr)!=SQLITE_OK)return games;
    sqlite3_stmt* query=nullptr;
    const char* sql=
        "SELECT event_id,created_date,json_object('appTitleId',json_extract(log,'$.appTitleId'),"
        "'appSessionId',json_extract(log,'$.appSessionId'),'appCategoryType',json_extract(log,'$.appCategoryType'),"
        "'fgTime',CASE WHEN json_type(log,'$.fgTime')='integer' THEN json_extract(log,'$.fgTime') END),"
        "json_object('localUserIds',json_extract(log_header,'$.localUserIds')) FROM tbl_log "
        "WHERE event_id IN ('ApplicationSessionStart','ApplicationSessionEnd') AND length(log)<16384 "
        "AND length(log_header)<8192 AND json_valid(log) AND json_valid(log_header) "
        "AND json_type(log_header,'$.localUserIds')='array' AND json_array_length(log_header,'$.localUserIds')=1 "
        "AND json_type(log_header,'$.localUserIds[0]')='text' AND lower(json_extract(log_header,'$.localUserIds[0]'))=?1 "
        "AND NOT EXISTS(SELECT 1 FROM json_tree(log) WHERE fullkey IN ('$.appTitleId','$.appSessionId',"
        "'$.appCategoryType','$.fgTime') GROUP BY fullkey HAVING count(*)>1) "
        "AND NOT EXISTS(SELECT 1 FROM json_tree(log_header) WHERE fullkey='$.localUserIds' "
        "GROUP BY fullkey HAVING count(*)>1) ORDER BY rowid DESC LIMIT 4097";
    int prepare_status=sqlite3_prepare_v2(db.value,sql,-1,&query,nullptr);
    if(prepare_status!=SQLITE_OK){diagnostic="DB:QUERY:"+std::to_string(prepare_status);return games;}
    struct Session{std::string title,start,end;int64_t seconds=-1;};std::map<std::string,Session> sessions;unsigned count=0;int status=SQLITE_ROW;
    char hex[9];snprintf(hex,sizeof(hex),"%08x",profile);
    sqlite3_bind_text(query,1,hex,-1,SQLITE_TRANSIENT);
    while(query_context.alive()&&(status=sqlite3_step(query))==SQLITE_ROW){
        if(++count>4096){status=SQLITE_TOOBIG;break;}
        auto column=[&](int index){auto p=sqlite3_column_text(query,index);int n=sqlite3_column_bytes(query,index);
            return p&&n>0?std::vector<unsigned char>(p,p+n):std::vector<unsigned char>{};};
        auto log=parse(column(2)),identity=parse(column(3));auto users=identity.find("localUserIds");
        if(!identity.is_object()||users==identity.end()||!users->is_array()||users->size()!=1||!(*users)[0].is_string())continue;
        auto profile_text=(*users)[0].get<std::string>();
        for(auto& c:profile_text)if(c>='A'&&c<='F')c+=32;
        if(profile_text!=hex)continue;
        auto title=text(log,"appTitleId",9),session=text(log,"appSessionId",128),category=text(log,"appCategoryType",40);
        if((!identifier(title,"PPSA",9)&&!identifier(title,"CUSA",9))||session.empty()
           ||(category!="ps5_native_game"&&category!="ps4_native_game"))continue;
        if((title=="PPSA09111"||title=="PPSA99873"||title=="PLHB00001"))continue;
        auto& entry=sessions[title+":"+session];entry.title=title;
        auto raw=column(1);std::string date(raw.begin(),raw.end());
        auto event=column(0);bool ended=std::string(event.begin(),event.end())=="ApplicationSessionEnd";
        auto& recorded=ended?entry.end:entry.start;
        if(date.size()>=10&&date.size()<=40&&date[4]=='-'&&date[7]=='-'
           &&date.find_first_not_of("0123456789-:.TZ +")==std::string::npos&&date>recorded)recorded=date;
        auto seconds=log.find("fgTime");
        if(ended&&seconds!=log.end()&&seconds->is_number_integer()){
            int64_t n=seconds->get<int64_t>();if(n>=0&&n<=604800)entry.seconds=std::max(entry.seconds,n);
        }
    }
    sqlite3_finalize(query);sqlite3_exec(db.value,"ROLLBACK",nullptr,nullptr,nullptr);database_path=nullptr;
    if(!file.stable()){diagnostic="DB:CHANGED_DURING_READ";return games;}
    if(context.cancel.load()||(status!=SQLITE_DONE&&status!=SQLITE_ROW&&status!=SQLITE_INTERRUPT&&status!=SQLITE_TOOBIG))return games;
    partial=status!=SQLITE_DONE;
    diagnostic="DB:ROWS:"+std::to_string(count)+":STEP:"+std::to_string(status);
    if(status==SQLITE_TOOBIG)diagnostic+=":LIMIT";
    bool incremental=cached.is_object()&&cached.contains("_sessions")&&cached["_sessions"].is_object()&&cached.contains("_activity")&&cached["_activity"].is_object();
    if(incremental){games=cached["_activity"];session_cache=cached["_sessions"];}else session_cache=Json::object();
    for(auto& [id,s]:sessions){if(!games.contains(s.title))games[s.title]={{"seconds",0},{"lastPlayed",""},{"sessions",0}};
        int64_t previous=-1;auto old=session_cache.find(id);
        if(old!=session_cache.end()&&old->is_object()&&old->contains("seconds")&&(*old)["seconds"].is_number_integer())previous=(*old)["seconds"].get<int64_t>();
        auto& g=games[s.title];if(s.seconds>=0){g["seconds"]=g["seconds"].get<int64_t>()+std::max<int64_t>(0,s.seconds-std::max<int64_t>(0,previous));if(previous<0)g["sessions"]=g["sessions"].get<int>()+1;}
        // A delayed end notification for an older session must not replace
        // the start of a more recently launched game. Keep fgTime separately.
        auto date=s.start.empty()?s.end:s.start;
        if(s.start.empty()&&old!=session_cache.end()){auto prior=text(*old,"lastPlayed",40);if(!prior.empty())date=prior;}
        if(date>g["lastPlayed"].get<std::string>())g["lastPlayed"]=date;
        session_cache[id]={{"seconds",std::max(previous,s.seconds)},{"lastPlayed",date}};
    }
    if(session_cache.size()>4096){std::vector<std::pair<std::string,std::string>> ordered;for(auto i=session_cache.begin();i!=session_cache.end();++i)ordered.emplace_back(text(i.value(),"lastPlayed",40),i.key());std::sort(ordered.begin(),ordered.end());for(size_t i=0;i<ordered.size()-4096;i++)session_cache.erase(ordered[i].second);partial=true;diagnostic+=":SESSION_LIMIT";}
    return games;
}
}
namespace {
std::string custom_gallery_root(const Roots& roots){
    if(roots.cache.empty())return {};
    auto slash=roots.cache.rfind('/');
    if(slash==std::string::npos||slash==0)return {};
    return roots.cache.substr(0,slash)+"/custom_gallery";
}
std::string capture_format(const Roots& roots,unsigned profile,const std::string& key,const Context& context){
    if(key.empty()||key.size()>capture_key_limit||key[0]=='/'||key.find('\\')!=std::string::npos||key.find("..")!=std::string::npos)return {};
    std::vector<std::string> parts;size_t start=0;
    for(size_t i=0;i<=key.size();i++)if(i==key.size()||key[i]=='/'){
        parts.push_back(key.substr(start,i-start));start=i+1;
    }
    if(parts.size()==3&&parts[0]=="custom_gallery"){
        if(!identifier(parts[1],"CUST",9)||!valid_custom_image_name(parts[2]))return {};
        auto root=custom_gallery_root(roots);
        if(root.empty())return {};
        auto dot=parts[2].rfind('.');
        if(dot==std::string::npos)return {};
        auto suffix=lower_ascii_str(parts[2].substr(dot+1));
        if(suffix!="png"&&suffix!="jpg"&&suffix!="jpeg")return {};
        File file(root+"/"+parts[1]+"/"+parts[2],8*1024*1024ULL);
        return file.fd>=0&&file.original.st_size>0?suffix:std::string{};
    }
    if(roots.media.empty())return {};
    if(parts.size()<3||parts.size()>8||(parts[0]!="photo"&&parts[0]!="video")
       ||parts[1]=="thumbnails"||parts[1]=="cache")return {};
    for(const auto& seg:parts)if(!safe_media_segment(seg))return {};
    const bool is_sony_ns=(parts[1]=="NPXS40087"||parts[1]=="NPXS20001");
    if(is_sony_ns&&(parts.size()<4||(!identifier(parts[2],"PPSA",9)&&!identifier(parts[2],"CUSA",9)&&!identifier(parts[2],"NPXS",9))))return {};
    auto suffix=media_extension_if_valid(parts[0],parts.back(),parts[1]=="_QkVidEdt");
    if(suffix.empty())return {};
    const uint64_t max_bytes=media_ext_is_video(suffix)?8ULL*1024*1024*1024:capture_source_limit;
    File media(roots.media+"/"+key,max_bytes);
    if(media.fd<0||media.original.st_size<=0)return {};
    const bool all_profiles=include_all_profiles(roots);
    if(!all_profiles&&is_sony_ns){
        auto relative=key.substr(0,key.size()-suffix.size()-1);
        if(parts.size()==5&&parts[1]=="NPXS40087"&&parts[3].size()==3
           &&parts[3].find_first_not_of("0123456789abcdef")==std::string::npos
           &&capture_base(parts[4].substr(0,parts[4].rfind('.')))){
            if(!capture_owner(roots.media+"/"+relative+".dat",profile,context))return {};
            File meta(roots.media+"/"+relative+".meta",16384);auto raw=meta.read(0,meta.fd>=0?meta.original.st_size:0,context);
            auto config=parse(raw);auto meta_id=text(config,"appVerTitleId",9);
            if(raw.empty()||raw!=meta.read(0,raw.size(),context)||(meta_id!=parts[2]&&!(meta_id.empty()&&identifier(parts[2],"NPXS",9))))return {};
        }
    }
    return suffix;
}
#if defined(TROFY_WEB_HELPER) || defined(TROFY_DISK_HELPER)
void collect_custom_gallery(const Roots& roots,const std::string& cust_id,const Context& context,Json& memories,std::size_t limit=36){
    if(!identifier(cust_id,"CUST",9)||!memories.is_array()||limit==0)return;
    auto root=custom_gallery_root(roots);
    if(root.empty())return;
    auto dir=root+"/"+cust_id;
    unsigned scanned=0;bool partial=false;
    auto files=direct_entries(dir,context,scanned,partial,256);
    std::sort(files.begin(),files.end(),std::greater<std::string>());
    std::size_t added=0;
    for(const auto& name:files){
        if(!context.alive()||added>=limit)break;
        if(!valid_custom_image_name(name))continue;
        auto dot=name.rfind('.');
        if(dot==std::string::npos)continue;
        auto suffix=name.substr(dot+1);
        for(auto& c:suffix)if(c>='A'&&c<='Z')c=static_cast<char>(c-'A'+'a');
        if(suffix!="png"&&suffix!="jpg"&&suffix!="jpeg")continue;
        File media(dir+"/"+name,8*1024*1024ULL);
        if(media.fd<0||media.original.st_size<=0)continue;
        auto mtime_ms=static_cast<uint64_t>(media.original.st_mtim.tv_sec)*1000ULL
            +static_cast<uint64_t>(media.original.st_mtim.tv_nsec/1000000ULL);
        memories.push_back({
            {"id","custom_gallery/"+cust_id+"/"+name},
            {"gameId",cust_id},
            {"title",name.substr(0,dot)},
            {"kind","image"},
            {"format",suffix},
            {"hdr",false},
            {"date",capture_date(mtime_ms)},
            {"durationMs",0},
            {"trophyIds",Json::array()}
        });
        ++added;
    }
}
#endif
}
#ifdef TROFY_WEB_HELPER
std::string web_capture_page(const Roots& roots,unsigned profile,const std::string& game,
                             const std::string& cursor,const std::string& binding,const std::string& trophies){
    if(roots.media.empty()||!same_profile(profile))return {};
    std::atomic<bool> canceled{false};
    Context context{canceled,Clock::now()+std::chrono::milliseconds(350)};
    auto rows=Json::parse(trophies,nullptr,false);
    if(!rows.is_array())return {};
    std::map<std::string,std::string> extra_titles;
    if(!roots.cache.empty()){
        File cf(roots.cache+"/index.json",4*1024*1024);
        auto cached=parse(cf.read(0,cf.fd>=0?cf.original.st_size:0,context),4*1024*1024);
        if(cached.is_object()&&cached.contains("games")&&cached["games"].is_array()){
            for(const auto& g:cached["games"]){
                if(text(g,"id",9)==game){
                    auto gt=text(g,"title",120);
                    if(!gt.empty())extra_titles[game]=gt;
                    break;
                }
            }
        }
    }
    Json page={{"games",Json::array({Json{{"id",game},{"title",extra_titles.contains(game)?extra_titles[game]:std::string{}}}})},{"trophies",std::move(rows)},
               {"memories",Json::array()},{"diagnostics",Json::array()},{"partial",false}};
    collect_captures(roots,profile,context,page,{{game,binding}},cursor,"",12,4096,350,{},extra_titles);
    if(!same_profile(profile))return {};
    return page.dump();
}
std::string web_linked_capture_page(const Roots& roots,unsigned profile,const std::string& cust_id,
                                    const std::string& linked_title_id,const std::string& cursor,
                                    const std::string& binding,const std::string& trophies,
                                    const std::string& game_title){
    if(!same_profile(profile)||!identifier(cust_id,"CUST",9))return {};
    std::atomic<bool> canceled{false};
    Context context{canceled,Clock::now()+std::chrono::milliseconds(600)};
    auto rows=Json::parse(trophies,nullptr,false);
    if(!rows.is_array())rows=Json::array();
    Json page={{"games",Json::array()},{"trophies",std::move(rows)},
               {"memories",Json::array()},{"diagnostics",Json::array()},{"partial",false}};
    const bool is_real_link=identifier(linked_title_id,"PPSA",9)||identifier(linked_title_id,"CUSA",9);
    const bool is_qk_link=linked_title_id.starts_with("_QkVidEdt/")&&safe_media_segment(linked_title_id.substr(10));
    if(is_real_link||is_qk_link||!game_title.empty()){
        const std::string target_id=is_real_link?linked_title_id:cust_id;
        Json gobj={{"id",target_id}};
        if(!game_title.empty())gobj["title"]=game_title;
        if(is_qk_link)gobj["linkedCaptureTitleId"]=linked_title_id;
        page["games"].push_back(std::move(gobj));
        std::map<std::string,std::string> binds;
        if(is_real_link&&!binding.empty())binds.emplace(target_id,binding);
        collect_captures(roots,profile,context,page,binds,cursor,"");
        for(auto& item:page["memories"])item["gameId"]=cust_id;
    }
    if(cursor.empty()){
        collect_custom_gallery(roots,cust_id,context,page["memories"],36);
        std::sort(page["memories"].begin(),page["memories"].end(),[](const Json& a,const Json& b){return a.value("date","")>b.value("date","");});
    }
    if(!same_profile(profile))return {};
    return page.dump();
}
std::string web_custom_gallery(const Roots& roots,unsigned profile,const std::string& cust_id,std::size_t limit){
    if(!same_profile(profile)||!identifier(cust_id,"CUST",9))return "{\"memories\":[]}";
    std::atomic<bool> canceled{false};
    Context context{canceled,Clock::now()+std::chrono::milliseconds(350)};
    Json memories=Json::array();
    collect_custom_gallery(roots,cust_id,context,memories,limit);
    return Json{{"memories",std::move(memories)}}.dump(-1,' ',false,Json::error_handler_t::replace);
}
std::string web_recent_captures(const Roots& roots,unsigned profile,const std::vector<std::string>& games,
                                const std::map<std::string,std::string>& bindings,
                                const std::string& trophies,std::size_t limit){
    if(roots.media.empty()||games.empty()||!same_profile(profile))return {};
    std::atomic<bool> canceled{false};
    Context context{canceled,Clock::now()+std::chrono::milliseconds(1200)};
    auto rows=Json::parse(trophies,nullptr,false);
    if(!rows.is_array())rows=Json::array();
    std::map<std::string,std::string> titles_map;
    std::map<std::string,std::string> links_map;
    if(!roots.cache.empty()){
        File cf(roots.cache+"/index.json",4*1024*1024);
        auto cached=parse(cf.read(0,cf.fd>=0?cf.original.st_size:0,context),4*1024*1024);
        if(cached.is_object()&&cached.contains("games")&&cached["games"].is_array()){
            for(const auto& g:cached["games"]){
                auto gid=text(g,"id",9);auto gt=text(g,"title",120);
                if(!gid.empty()&&!gt.empty())titles_map.emplace(gid,gt);
                auto lnk=text(g,"linkedCaptureTitleId",140);
                if(lnk.empty())lnk=text(g,"linkedTitleId",140);
                if(!gid.empty()&&!lnk.empty())links_map.emplace(lnk,gid);
            }
        }
    }
    Json game_list=Json::array();
    for(const auto& id:games){
        Json gobj={{"id",id}};
        if(auto it=titles_map.find(id);it!=titles_map.end())gobj["title"]=it->second;
        game_list.push_back(std::move(gobj));
    }
    Json page={{"games",std::move(game_list)},{"trophies",std::move(rows)},
               {"memories",Json::array()},{"diagnostics",Json::array()},{"partial",false}};
    collect_captures(roots,profile,context,page,bindings,"","",limit,65536,1200,links_map,titles_map);
    if(!same_profile(profile))return {};
    return page.dump();
}
std::string web_unlinked_captures(const Roots& roots,unsigned profile,const std::set<std::string>& excluded,
                                  const std::string& cursor,std::size_t limit){
    if(roots.media.empty()||!same_profile(profile))return {};
    std::atomic<bool> canceled{false};
    Context context{canceled,Clock::now()+std::chrono::milliseconds(1200)};
    std::set<std::string> unlinked_ids;
    std::set<std::string> excluded_norms;
    if(!roots.cache.empty()){
        File cf(roots.cache+"/index.json",4*1024*1024);
        auto cached=parse(cf.read(0,cf.fd>=0?cf.original.st_size:0,context),4*1024*1024);
        if(cached.is_object()&&cached.contains("games")&&cached["games"].is_array()){
            for(const auto& g:cached["games"]){
                auto gid=text(g,"id",9);
                if(!excluded.contains(gid))continue;
                auto gt=text(g,"title",120);
                if(!gt.empty()){auto nt=normalize_title_match(gt);if(nt.size()>=3)excluded_norms.insert(nt);}
                auto lnk=text(g,"linkedCaptureTitleId",140);
                if(lnk.empty())lnk=text(g,"linkedTitleId",140);
                if(!lnk.empty())excluded_norms.insert(lnk);
            }
        }
    }
    unsigned scanned=0;bool partial=false;
    for(const auto& category:{std::string("photo"),std::string("video")}){
        for(const auto& app_ns:{std::string("NPXS40087"),std::string("NPXS20001")}){
            for(const auto& dir:direct_entries(roots.media+"/"+category+"/"+app_ns,context,scanned,partial,4096)){
                if(!identifier(dir,"NPXS",9)&&!identifier(dir,"PPSA",9)&&!identifier(dir,"CUSA",9))continue;
                if(excluded.contains(dir))continue;
                unlinked_ids.insert(dir);
            }
        }
        // Also discover unmatched _QkVidEdt subfolders.
        for(const auto& sub:direct_entries(roots.media+"/"+category+"/_QkVidEdt",context,scanned,partial,512)){
            if(!safe_media_segment(sub))continue;
            if(excluded.contains(sub)||excluded_norms.contains("_QkVidEdt/"+sub)||excluded_norms.contains(normalize_title_match(sub)))continue;
            unlinked_ids.insert(sub);
        }
    }
    Json game_list=Json::array();
    for(const auto& id:unlinked_ids)game_list.push_back(Json{{"id",id}});
    Json page={{"games",std::move(game_list)},{"trophies",Json::array()},
               {"memories",Json::array()},{"diagnostics",Json::array()},{"partial",false}};
    if(!page["games"].empty())collect_captures(roots,profile,context,page,{},cursor,"",limit,65536,1200);
    for(auto& item:page["memories"])item["gameId"]="_unlinked";
    if(!same_profile(profile))return {};
    return page.dump();
}
int open_web_capture(const Roots& roots,unsigned profile,const std::string& key,std::uint64_t& size){
    std::atomic<bool> canceled{false};
    Context context{canceled,Clock::now()+std::chrono::milliseconds(800)};
    if(!same_profile(profile)||capture_format(roots,profile,key,context).empty()||!context.alive())return -1;
    std::string full_path;
    std::uint64_t max_size=capture_source_limit;
    if(key.starts_with("custom_gallery/")){
        auto root=custom_gallery_root(roots);
        if(root.empty())return -1;
        full_path=root+"/"+key.substr(15);
        max_size=8ULL*1024*1024;
    }else{
        full_path=roots.media+"/"+key;
        max_size=key.starts_with("video/")?8ULL*1024*1024*1024:capture_source_limit;
    }
    File file(full_path,max_size);
    if(file.fd<0||file.original.st_size<=0||!file.stable()||!same_profile(profile))return -1;
    size=file.original.st_size;int fd=file.fd;file.fd=-1;return fd;
}
#endif
#if defined(TROFY_WEB_HELPER) || defined(TROFY_DISK_HELPER)
struct Ps5TrophySummary {
    bool valid=false,platinum=false;
    unsigned earned=0,total=0,unknown=0,hidden_count=0;
    unsigned plat_earned=0,gold_earned=0,silver_earned=0,bronze_earned=0;
    std::string title,source_platform="PS5";
    Json trophies=Json::array();
};
Ps5TrophySummary read_ps5_trophy_set(const Roots& roots,const std::string& npwr,const Context& context,const std::string& game_id,bool need_trophies){
    Ps5TrophySummary out;
    if(!identifier(npwr,"NPWR",12)||!context.alive())return out;
    File state(roots.states+"/"+npwr+"/TRPTITLE.DAT",2*1024*1024);
    if(state.fd<0)return out;
    std::vector<State> states;
    auto bytes=state.read(0,state.original.st_size,context);
    if(bytes.empty()||bytes!=state.read(0,state.original.st_size,context)||!decode_state(bytes,states)||states.empty())return out;
    out.total=static_cast<unsigned>(states.size());
    for(const auto& item:states){out.earned+=item.earned==1;out.unknown+=item.earned==-1;}
    out.valid=true;
    File ucp(roots.definitions+"/"+npwr+"/TROPHY.UCP",64*1024*1024);
    if(ucp.fd<0)return out;
    Json conf,metadata;std::map<std::string,Entry> icon_entries;
    if(!package(ucp,context,conf,metadata,icon_entries)||text(conf,"trophyNpCommId",12)!=npwr||text(metadata,"trophyNpCommId",12)!=npwr)return out;
    auto recovered=ucp_title_name(metadata);
    if(!recovered.empty())out.title=std::move(recovered);
    auto definitions=conf.find("trophies"),meta=metadata.find("metadata");
    if(definitions==conf.end()||!definitions->is_array()||definitions->size()!=states.size()||meta==metadata.end()||!meta->is_object())return out;
    auto list=meta->find("trophyMetadata");
    if(list==meta->end()||!list->is_array()||list->size()!=states.size())return out;
    Json names=Json::object();
    for(const auto& item:*list){
        auto tid=text(item,"id",4);
        if(tid.empty()||names.contains(tid))return out;
        names[tid]=item;
    }
    std::set<unsigned> ids;
    for(const auto& def:*definitions){
        auto tid=text(def,"id",4),grade=text(def,"grade",1);
        if(tid.size()!=4||tid.find_first_not_of("0123456789")!=std::string::npos||!names.contains(tid)){
            out.trophies=Json::array();out.platinum=false;out.hidden_count=0;
            out.plat_earned=out.gold_earned=out.silver_earned=out.bronze_earned=0;
            return out;
        }
        unsigned index=static_cast<unsigned>(strtoul(tid.c_str(),nullptr,10));
        if(index>=states.size()||!ids.insert(index).second||grade.size()!=1||std::string("BSGP").find(grade)==std::string::npos){
            out.trophies=Json::array();out.platinum=false;out.hidden_count=0;
            out.plat_earned=out.gold_earned=out.silver_earned=out.bronze_earned=0;
            return out;
        }
        const auto status=states[index].earned;
        const bool hidden=def.is_object()&&def.contains("hidden")&&def["hidden"].is_boolean()&&def["hidden"].get<bool>();
        if(hidden)++out.hidden_count;
        if(status==1){
            if(grade=="P"){out.platinum=true;++out.plat_earned;}
            else if(grade=="G")++out.gold_earned;
            else if(grade=="S")++out.silver_earned;
            else ++out.bronze_earned;
        }
        if(need_trophies&&!game_id.empty()){
            auto label=text(names[tid],"name");
            if(label.empty())label="Trophy "+tid;
            const char* tier=grade=="P"?"platinum":grade=="G"?"gold":grade=="S"?"silver":"bronze";
            Json t={{"id",game_id+"-"+tid},{"gameId",game_id},{"title",label},{"description",text(names[tid],"detail",1000)},
                    {"tier",tier},{"earned",status==1},{"stateKnown",status!=-1},{"hidden",hidden}};
            if(status==1&&!states[index].earned_at.empty())t["earnedAt"]=states[index].earned_at;
            out.trophies.push_back(std::move(t));
        }
    }
    return out;
}
std::string sqlite_uri_encode_path(const std::string& path){
    static constexpr char hex[]="0123456789ABCDEF";
    std::string out="file:";
    out.reserve(path.size()+32);
    for(unsigned char c:path){
        if((c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||c=='/'||c=='-'||c=='_'||c=='.'||c=='~'){
            out.push_back(static_cast<char>(c));
        }else{
            out.push_back('%');
            out.push_back(hex[c>>4]);
            out.push_back(hex[c&15]);
        }
    }
    out+="?mode=ro&immutable=1";
    return out;
}
std::vector<std::string> candidate_ps4_trophy_dbs(const Roots& roots,bool include_others,const Context& context){
    std::vector<std::string> out;
    std::set<std::string> seen;
    auto push_unique=[&](const std::string& p){
        if(!p.empty()&&seen.insert(p).second)out.push_back(p);
    };
    auto primary=ps4::trophy_db_path_from_ps5(roots.states);
    push_unique(primary);
    auto home_root=ps4::user_home_root_from_ps5(roots.states);
    // Extract active user hex id (e.g. "10000000") so active user is always probed first in both roots.
    std::string active_user;
    if(!home_root.empty()&&roots.states.size()>home_root.size()+1){
        auto rest=roots.states.substr(home_root.size()+1);
        auto slash=rest.find('/');
        if(slash!=std::string::npos)active_user=rest.substr(0,slash);
    }
    std::vector<std::string> roots_to_scan;
    if(!home_root.empty())roots_to_scan.push_back(home_root);
    if(home_root=="/user/home")roots_to_scan.push_back("/system_data/priv/home");
    if(!active_user.empty()){
        for(const auto& hr:roots_to_scan){
            push_unique(hr+"/"+active_user+"/trophy/db/trophy_local.db");
        }
    }
    if(!include_others)return out;
    for(const auto& hr:roots_to_scan){
        if(!context.alive())break;
        unsigned scanned=0;bool partial=false;
        for(const auto& user:direct_entries(hr,context,scanned,partial,64)){
            if(!context.alive())break;
            if(user.size()!=8||user.find_first_not_of("0123456789abcdefABCDEF")!=std::string::npos)continue;
            push_unique(hr+"/"+user+"/trophy/db/trophy_local.db");
        }
    }
    return out;
}
std::set<std::string> sqlite_table_columns(sqlite3* db,const std::string& table,const Context& context){
    std::set<std::string> cols;
    if(!safe_path_component(table))return cols;
    sqlite3_stmt* st=nullptr;
    std::string sql="PRAGMA table_info(\""+table+"\")";
    if(sqlite3_prepare_v2(db,sql.c_str(),-1,&st,nullptr)!=SQLITE_OK)return cols;
    while(context.alive()&&sqlite3_step(st)==SQLITE_ROW){
        auto p=sqlite3_column_text(st,1);
        if(p)cols.insert(lower_ascii_str(reinterpret_cast<const char*>(p)));
    }
    sqlite3_finalize(st);
    return cols;
}
std::string pick_column(const std::set<std::string>& cols,std::initializer_list<const char*> candidates){
    for(const char* name:candidates)if(cols.contains(name))return name;
    return {};
}
std::string sqlite_col_str(sqlite3_stmt* st,int idx){
    if(idx<0||sqlite3_column_type(st,idx)==SQLITE_NULL)return {};
    auto p=sqlite3_column_text(st,idx);
    int n=sqlite3_column_bytes(st,idx);
    return p&&n>0?std::string(reinterpret_cast<const char*>(p),static_cast<size_t>(n)):std::string{};
}
int64_t sqlite_col_i64(sqlite3_stmt* st,int idx,int64_t fallback=0){
    if(idx<0||sqlite3_column_type(st,idx)==SQLITE_NULL)return fallback;
    return sqlite3_column_int64(st,idx);
}
std::string normalize_ps4_unlock_time(sqlite3_stmt* st,int idx){
    if(idx<0)return {};
    int t=sqlite3_column_type(st,idx);
    if(t==SQLITE_TEXT){
        auto s=sqlite_col_str(st,idx);
        if(s.size()>=10&&s[4]=='-'&&s[7]=='-'&&s.find_first_not_of("0123456789-:.TZ +")==std::string::npos)return s;
        return {};
    }
    if(t==SQLITE_INTEGER){
        int64_t v=sqlite3_column_int64(st,idx);
        if(v<=0)return {};
        uint64_t u=static_cast<uint64_t>(v);
        constexpr uint64_t ps_epoch=62135596800000000ULL;
        constexpr uint64_t max_rel=253402300799999999ULL;
        if(u>=ps_epoch&&u-ps_epoch<=max_rel)return trophy_iso_date((u-ps_epoch)/1000ULL);
        if(u>1000000000000ULL&&u<32503680000000ULL)return trophy_iso_date(u);
        if(u>1000000000ULL&&u<32503680000000ULL)return trophy_iso_date(u*1000ULL);
    }
    return {};
}
char parse_ps4_grade(sqlite3_stmt* st,int idx){
    if(idx<0)return 0;
    int t=sqlite3_column_type(st,idx);
    if(t==SQLITE_INTEGER){
        int64_t v=sqlite3_column_int64(st,idx);
        if(v==0||v==1){return v==1?'P':'B';}
        if(v==2)return 'G';
        if(v==3)return 'S';
        if(v==4)return 'B';
        return 0;
    }
    auto s=lower_ascii_str(sqlite_col_str(st,idx));
    if(s.empty())return 0;
    if(s=="p"||s=="platinum"||s=="1")return 'P';
    if(s=="g"||s=="gold"||s=="2")return 'G';
    if(s=="s"||s=="silver"||s=="3")return 'S';
    if(s=="b"||s=="bronze"||s=="4")return 'B';
    return 0;
}
std::map<std::string,Ps5TrophySummary> read_ps4_trophy_db_file(const std::string& db_path,const std::string& conf_root,
                                                               const std::string& only_npwr,const std::string& game_id,
                                                               bool need_trophies,const Context& context){
    std::map<std::string,Ps5TrophySummary> out;
    if(db_path.empty()||!context.alive())return out;
    File file(db_path,128*1024*1024);
    if(file.fd<0)return out;
    auto header=file.read(0,100,context);
    if(header.size()!=100||memcmp(header.data(),"SQLite format 3",16))return out;
    auto vfs=sqlite3_vfs_find("unix");if(!vfs||!vfs->xSetSystemCall)return out;
    if(vfs->xSetSystemCall(vfs,"open",reinterpret_cast<sqlite3_syscall_ptr>(sqlite_open))!=SQLITE_OK
       ||vfs->xSetSystemCall(vfs,"lstat",reinterpret_cast<sqlite3_syscall_ptr>(descriptor_stat))!=SQLITE_OK)return out;
    ScopedDbPath guard(db_path.c_str());
    DB db;
    auto configure_db=[&](sqlite3* handle)->bool{
        sqlite3_busy_timeout(handle,100);
        sqlite3_limit(handle,SQLITE_LIMIT_LENGTH,65536);
        sqlite3_db_config(handle,SQLITE_DBCONFIG_TRUSTED_SCHEMA,0,nullptr);
        sqlite3_db_config(handle,SQLITE_DBCONFIG_DEFENSIVE,1,nullptr);
        sqlite3_progress_handler(handle,100,[](void* op)->int{return !static_cast<const Context*>(op)->alive();},const_cast<Context*>(&context));
        return sqlite3_exec(handle,"PRAGMA query_only=ON; PRAGMA cache_size=-1024;",nullptr,nullptr,nullptr)==SQLITE_OK;
    };
    bool opened=false;
    if(sqlite3_open_v2(db_path.c_str(),&db.value,SQLITE_OPEN_READONLY|SQLITE_OPEN_NOFOLLOW,"unix")==SQLITE_OK
       &&configure_db(db.value)){
        opened=true;
    }
    if(opened){
        // Verify sqlite_master is readable; WAL/SHM locks on FW 13.60 fail here and trigger immutable URI fallback.
        sqlite3_stmt* probe=nullptr;
        if(sqlite3_prepare_v2(db.value,"SELECT count(*) FROM sqlite_master",-1,&probe,nullptr)==SQLITE_OK){
            if(sqlite3_step(probe)!=SQLITE_ROW)opened=false;
            sqlite3_finalize(probe);
        }else{
            opened=false;
        }
    }
    if(!opened){
        if(db.value){sqlite3_close(db.value);db.value=nullptr;}
        const std::string uri=sqlite_uri_encode_path(db_path);
        if(sqlite3_open_v2(uri.c_str(),&db.value,SQLITE_OPEN_READONLY|SQLITE_OPEN_URI|SQLITE_OPEN_NOFOLLOW,"unix")!=SQLITE_OK
           ||!configure_db(db.value)){
            return out;
        }
    }

    auto title_cols=sqlite_table_columns(db.value,"tbl_trophy_title",context);
    auto entry_cols=sqlite_table_columns(db.value,"tbl_trophy_title_entry",context);
    auto group_cols=sqlite_table_columns(db.value,"tbl_trophy_group",context);
    auto flag_cols=sqlite_table_columns(db.value,"tbl_trophy_flag",context);
    if(title_cols.empty()&&entry_cols.empty()&&flag_cols.empty())return out;

    struct TitleRow {
        std::string npwr,title;
        unsigned total=0,earned=0,plat=0,gold=0,silver=0,bronze=0;
        bool has_counts=false;
    };
    std::map<std::string,TitleRow> titles;
    std::map<int64_t,std::string> id_to_npwr;

    if(!title_cols.empty()){
        auto c_npwr=pick_column(title_cols,{"trophy_title_id","np_comm_id","comm_id","npwr_id"});
        if(!c_npwr.empty()){
            auto c_id=pick_column(title_cols,{"id","title_id"});
            auto c_name=pick_column(title_cols,{"title_name","name"});
            auto c_total=pick_column(title_cols,{"trophy_num","total_num","total"});
            auto c_earned=pick_column(title_cols,{"unlocked_trophy_num","earned_num","earned"});
            auto c_plat=pick_column(title_cols,{"unlocked_platinum_num","platinum_earned"});
            auto c_gold=pick_column(title_cols,{"unlocked_gold_num","gold_earned"});
            auto c_silver=pick_column(title_cols,{"unlocked_silver_num","silver_earned"});
            auto c_bronze=pick_column(title_cols,{"unlocked_bronze_num","bronze_earned"});
            std::vector<std::string> sel={c_npwr,c_id,c_name,c_total,c_earned,c_plat,c_gold,c_silver,c_bronze};
            std::string sql="SELECT ";
            for(size_t i=0;i<sel.size();++i){if(i)sql+=",";sql+=sel[i].empty()?"NULL":("\""+sel[i]+"\"");}
            sql+=" FROM tbl_trophy_title";
            if(!only_npwr.empty())sql+=" WHERE \""+c_npwr+"\"=?1";
            sql+=" LIMIT 1024";
            sqlite3_stmt* st=nullptr;
            if(sqlite3_prepare_v2(db.value,sql.c_str(),-1,&st,nullptr)==SQLITE_OK){
                if(!only_npwr.empty())sqlite3_bind_text(st,1,only_npwr.c_str(),-1,SQLITE_TRANSIENT);
                while(context.alive()&&sqlite3_step(st)==SQLITE_ROW){
                    auto npwr=sqlite_col_str(st,0);
                    if(!identifier(npwr,"NPWR",12))continue;
                    auto& row=titles[npwr];
                    row.npwr=npwr;
                    if(!c_id.empty())id_to_npwr[sqlite_col_i64(st,1,-1)]=npwr;
                    auto name=sqlite_col_str(st,2);
                    if(!name.empty())row.title=name;
                    if(!c_total.empty()){
                        auto tot=sqlite_col_i64(st,3,0);
                        if(tot>0&&tot<=2000){row.total=static_cast<unsigned>(tot);row.has_counts=true;}
                    }
                    if(!c_earned.empty()){
                        auto e=sqlite_col_i64(st,4,0);
                        if(e>=0&&e<=2000)row.earned=static_cast<unsigned>(e);
                    }
                    if(!c_plat.empty())row.plat=static_cast<unsigned>(std::max<int64_t>(0,sqlite_col_i64(st,5,0)));
                    if(!c_gold.empty())row.gold=static_cast<unsigned>(std::max<int64_t>(0,sqlite_col_i64(st,6,0)));
                    if(!c_silver.empty())row.silver=static_cast<unsigned>(std::max<int64_t>(0,sqlite_col_i64(st,7,0)));
                    if(!c_bronze.empty())row.bronze=static_cast<unsigned>(std::max<int64_t>(0,sqlite_col_i64(st,8,0)));
                }
                sqlite3_finalize(st);
            }
        }
    }

    if(!entry_cols.empty()){
        auto c_npwr=pick_column(entry_cols,{"trophy_title_id","np_comm_id","comm_id","npwr_id"});
        if(!c_npwr.empty()){
            auto c_id=pick_column(entry_cols,{"id","title_id"});
            auto c_name=pick_column(entry_cols,{"title_name","name"});
            auto c_total=pick_column(entry_cols,{"trophy_num","total_num","total"});
            auto c_earned=pick_column(entry_cols,{"unlocked_trophy_num","earned_num","earned"});
            std::vector<std::string> sel={c_npwr,c_id,c_name,c_total,c_earned};
            std::string sql="SELECT ";
            for(size_t i=0;i<sel.size();++i){if(i)sql+=",";sql+=sel[i].empty()?"NULL":("\""+sel[i]+"\"");}
            sql+=" FROM tbl_trophy_title_entry";
            if(!only_npwr.empty())sql+=" WHERE \""+c_npwr+"\"=?1";
            sql+=" LIMIT 1024";
            sqlite3_stmt* st=nullptr;
            if(sqlite3_prepare_v2(db.value,sql.c_str(),-1,&st,nullptr)==SQLITE_OK){
                if(!only_npwr.empty())sqlite3_bind_text(st,1,only_npwr.c_str(),-1,SQLITE_TRANSIENT);
                while(context.alive()&&sqlite3_step(st)==SQLITE_ROW){
                    auto npwr=sqlite_col_str(st,0);
                    if(!identifier(npwr,"NPWR",12))continue;
                    auto& row=titles[npwr];
                    row.npwr=npwr;
                    if(!c_id.empty())id_to_npwr.emplace(sqlite_col_i64(st,1,-1),npwr);
                    if(row.title.empty()){auto name=sqlite_col_str(st,2);if(!name.empty())row.title=name;}
                    if(!row.has_counts&&!c_total.empty()){
                        auto tot=sqlite_col_i64(st,3,0);
                        if(tot>0&&tot<=2000){row.total=static_cast<unsigned>(tot);row.has_counts=true;}
                    }
                    if(!row.earned&&!c_earned.empty()){
                        auto e=sqlite_col_i64(st,4,0);
                        if(e>=0&&e<=2000)row.earned=static_cast<unsigned>(e);
                    }
                }
                sqlite3_finalize(st);
            }
        }
    }

    if(!group_cols.empty()){
        auto c_npwr=pick_column(group_cols,{"trophy_title_id","np_comm_id","comm_id"});
        auto c_tid=pick_column(group_cols,{"title_id"});
        auto c_gid=pick_column(group_cols,{"group_id"});
        auto c_name=pick_column(group_cols,{"title_name","group_name","name"});
        auto c_total=pick_column(group_cols,{"trophy_num","total_num"});
        auto c_earned=pick_column(group_cols,{"unlocked_trophy_num","earned_num"});
        if(!c_npwr.empty()||!c_tid.empty()){
            std::vector<std::string> sel={c_npwr,c_tid,c_gid,c_name,c_total,c_earned};
            std::string sql="SELECT ";
            for(size_t i=0;i<sel.size();++i){if(i)sql+=",";sql+=sel[i].empty()?"NULL":("\""+sel[i]+"\"");}
            sql+=" FROM tbl_trophy_group LIMIT 4096";
            sqlite3_stmt* st=nullptr;
            if(sqlite3_prepare_v2(db.value,sql.c_str(),-1,&st,nullptr)==SQLITE_OK){
                while(context.alive()&&sqlite3_step(st)==SQLITE_ROW){
                    std::string npwr=!c_npwr.empty()?sqlite_col_str(st,0):std::string{};
                    if(npwr.empty()&&!c_tid.empty()){
                        if(auto it=id_to_npwr.find(sqlite_col_i64(st,1,-1));it!=id_to_npwr.end())npwr=it->second;
                    }
                    if(!identifier(npwr,"NPWR",12)||(!only_npwr.empty()&&npwr!=only_npwr))continue;
                    auto& row=titles[npwr];
                    row.npwr=npwr;
                    auto gid=!c_gid.empty()?sqlite_col_str(st,2):std::string("000");
                    auto name=!c_name.empty()?sqlite_col_str(st,3):std::string{};
                    if(row.title.empty()&&(gid=="000"||gid=="default"||gid=="0")&&!name.empty())row.title=name;
                    if(!row.has_counts&&!c_total.empty()){
                        auto tot=sqlite_col_i64(st,4,0);
                        auto e=!c_earned.empty()?sqlite_col_i64(st,5,0):0;
                        if(tot>0&&tot<=2000){row.total+=static_cast<unsigned>(tot);row.earned+=static_cast<unsigned>(std::max<int64_t>(0,e));}
                    }
                }
                sqlite3_finalize(st);
            }
        }
    }

    struct FlagRow {
        unsigned id=0;
        int earned=0;
        bool hidden=false;
        char grade=0;
        std::string name,detail,earned_at;
    };
    std::map<std::string,std::map<unsigned,FlagRow>> flags_by_npwr;
    if(!flag_cols.empty()){
        auto c_npwr=pick_column(flag_cols,{"trophy_title_id","np_comm_id","comm_id","npwr_id"});
        auto c_tid=pick_column(flag_cols,{"title_id"});
        auto c_trid=pick_column(flag_cols,{"trophy_id"});
        auto c_unlocked=pick_column(flag_cols,{"unlocked","earned","state","flag"});
        auto c_grade=pick_column(flag_cols,{"grade","type","ttype"});
        auto c_hidden=pick_column(flag_cols,{"hidden","is_hidden"});
        auto c_visible=pick_column(flag_cols,{"visible"});
        auto c_time=pick_column(flag_cols,{"time_unlocked","unlocked_time","unlock_time","earned_at"});
        auto c_name=pick_column(flag_cols,{"title","name","trophy_name"});
        auto c_detail=pick_column(flag_cols,{"description","detail","trophy_detail"});
        if(!c_trid.empty()&&(!c_npwr.empty()||!c_tid.empty())){
            std::vector<std::string> sel={c_npwr,c_tid,c_trid,c_unlocked,c_grade,c_hidden,c_visible,c_time,c_name,c_detail};
            std::string sql="SELECT ";
            for(size_t i=0;i<sel.size();++i){if(i)sql+=",";sql+=sel[i].empty()?"NULL":("\""+sel[i]+"\"");}
            sql+=" FROM tbl_trophy_flag";
            if(!only_npwr.empty()&&!c_npwr.empty())sql+=" WHERE \""+c_npwr+"\"=?1";
            sql+=" LIMIT 32768";
            sqlite3_stmt* st=nullptr;
            if(sqlite3_prepare_v2(db.value,sql.c_str(),-1,&st,nullptr)==SQLITE_OK){
                if(!only_npwr.empty()&&!c_npwr.empty())sqlite3_bind_text(st,1,only_npwr.c_str(),-1,SQLITE_TRANSIENT);
                while(context.alive()&&sqlite3_step(st)==SQLITE_ROW){
                    std::string npwr=!c_npwr.empty()?sqlite_col_str(st,0):std::string{};
                    if(npwr.empty()&&!c_tid.empty()){
                        if(auto it=id_to_npwr.find(sqlite_col_i64(st,1,-1));it!=id_to_npwr.end())npwr=it->second;
                    }
                    if(!identifier(npwr,"NPWR",12)||(!only_npwr.empty()&&npwr!=only_npwr))continue;
                    int64_t trid=sqlite_col_i64(st,2,-1);
                    if(trid<0||trid>=1000)continue;
                    FlagRow fr;
                    fr.id=static_cast<unsigned>(trid);
                    if(!c_unlocked.empty()){
                        int64_t u=sqlite_col_i64(st,3,0);
                        fr.earned=(c_unlocked=="flag"?((u&1)!=0):(u!=0))?1:0;
                    }
                    fr.grade=parse_ps4_grade(st,4);
                    if(!c_hidden.empty())fr.hidden=sqlite_col_i64(st,5,0)!=0;
                    else if(!c_visible.empty())fr.hidden=sqlite_col_i64(st,6,1)==0;
                    fr.earned_at=fr.earned?normalize_ps4_unlock_time(st,7):std::string{};
                    if(!c_name.empty())fr.name=sqlite_col_str(st,8);
                    if(!c_detail.empty())fr.detail=sqlite_col_str(st,9);
                    flags_by_npwr[npwr][fr.id]=std::move(fr);
                }
                sqlite3_finalize(st);
            }
        }
    }

    std::set<std::string> all_npwrs;
    for(const auto& [k,_]:titles)all_npwrs.insert(k);
    for(const auto& [k,_]:flags_by_npwr)all_npwrs.insert(k);

    for(const auto& npwr:all_npwrs){
        if(!context.alive())break;
        if(!only_npwr.empty()&&npwr!=only_npwr)continue;
        Ps5TrophySummary sum;
        sum.source_platform="PS4";
        const auto tit=titles.find(npwr);
        const auto fit=flags_by_npwr.find(npwr);
        if(tit!=titles.end())sum.title=tit->second.title;

        ps4::detail::SfmConfig sfm;
        const bool need_sfm=!conf_root.empty()&&(need_trophies||sum.title.empty()||(fit!=flags_by_npwr.end()&&!fit->second.empty()));
        if(need_sfm){
            sfm=ps4::load_sfm_config([](const std::string& p,int f){return checked_open(p,f);},conf_root,npwr);
            if(sum.title.empty()&&!sfm.title.empty())sum.title=sfm.title;
        }

        if(fit!=flags_by_npwr.end()&&!fit->second.empty()){
            std::set<unsigned> ids;
            for(const auto& [tid,_]:fit->second)ids.insert(tid);
            if(sfm.valid)for(const auto& [tid,_]:sfm.defs)ids.insert(tid);
            for(unsigned tid:ids){
                const auto frow_it=fit->second.find(tid);
                const auto sdef_it=sfm.defs.find(tid);
                const bool earned=frow_it!=fit->second.end()&&frow_it->second.earned==1;
                const char grade=(sdef_it!=sfm.defs.end()?sdef_it->second.grade:0)
                    ?(sdef_it!=sfm.defs.end()?sdef_it->second.grade:'B')
                    :((frow_it!=fit->second.end()&&frow_it->second.grade)?frow_it->second.grade:'B');
                const bool hidden=(frow_it!=fit->second.end()&&frow_it->second.hidden)||(sdef_it!=sfm.defs.end()&&sdef_it->second.hidden);
                ++sum.total;
                if(hidden)++sum.hidden_count;
                if(earned){
                    ++sum.earned;
                    if(grade=='P'){sum.platinum=true;++sum.plat_earned;}
                    else if(grade=='G')++sum.gold_earned;
                    else if(grade=='S')++sum.silver_earned;
                    else ++sum.bronze_earned;
                }
                if(need_trophies&&!game_id.empty()){
                    char id_buf[8]{};snprintf(id_buf,sizeof id_buf,"%04u",tid);
                    std::string label=(frow_it!=fit->second.end()&&!frow_it->second.name.empty())?frow_it->second.name
                        :(sdef_it!=sfm.defs.end()&&!sdef_it->second.name.empty())?sdef_it->second.name
                        :(std::string("Trophy ")+id_buf);
                    std::string desc=(frow_it!=fit->second.end()&&!frow_it->second.detail.empty())?frow_it->second.detail
                        :(sdef_it!=sfm.defs.end()?sdef_it->second.detail:std::string{});
                    Json t={
                        {"id",game_id+"-"+id_buf},{"gameId",game_id},{"title",label},{"description",desc},
                        {"tier",ps4::detail::tier_name(grade)},{"earned",earned},{"stateKnown",true},{"hidden",hidden}
                    };
                    if(earned&&frow_it!=fit->second.end()&&!frow_it->second.earned_at.empty())t["earnedAt"]=frow_it->second.earned_at;
                    sum.trophies.push_back(std::move(t));
                }
            }
            if(tit!=titles.end()&&tit->second.earned>sum.earned&&tit->second.total>=sum.total){
                sum.earned=tit->second.earned;sum.total=tit->second.total;
            }
            sum.valid=sum.total>0;
        }else if(tit!=titles.end()&&tit->second.total>0){
            sum.total=tit->second.total;
            sum.earned=std::min(tit->second.earned,tit->second.total);
            sum.plat_earned=tit->second.plat;
            sum.gold_earned=tit->second.gold;
            sum.silver_earned=tit->second.silver;
            sum.bronze_earned=tit->second.bronze;
            sum.platinum=sum.plat_earned>0;
            sum.valid=true;
            if(need_trophies&&!game_id.empty()&&sfm.valid){
                for(const auto& [tid,def]:sfm.defs){
                    char id_buf[8]{};snprintf(id_buf,sizeof id_buf,"%04u",tid);
                    sum.trophies.push_back({
                        {"id",game_id+"-"+id_buf},{"gameId",game_id},{"title",def.name},{"description",def.detail},
                        {"tier",ps4::detail::tier_name(def.grade)},{"earned",false},{"stateKnown",false},{"hidden",def.hidden}
                    });
                }
            }
        }
        if(sum.valid)out.emplace(npwr,std::move(sum));
    }
    return out;
}
bool apply_ps4_manual_progress(Ps5TrophySummary& sum,const std::string& npwr,const std::string& conf_root,
                               const std::string& game_id,bool need_trophies){
    auto raw=load_ps4_progress_json();
    auto store=Json::parse(raw,nullptr,false);
    if(!store.is_object()||!store.contains("sets")||!store["sets"].is_object())return false;
    auto it=store["sets"].find(npwr);
    if(it==store["sets"].end()||!it->is_object())return false;
    std::set<std::string> earned_ids;
    if(it->contains("earnedIds")&&(*it)["earnedIds"].is_array()){
        for(const auto& v:(*it)["earnedIds"]){
            if(v.is_string()&&v.get_ref<const std::string&>().size()==4)earned_ids.insert(v.get<std::string>());
        }
    }
    std::map<std::string,std::string> earned_at;
    if(it->contains("earnedAt")&&(*it)["earnedAt"].is_object()){
        for(auto ait=(*it)["earnedAt"].begin();ait!=(*it)["earnedAt"].end();++ait){
            if(ait.value().is_string())earned_at[ait.key()]=ait.value().get<std::string>();
        }
    }
    if(sum.trophies.is_array()&&!sum.trophies.empty()){
        sum.earned=0;sum.unknown=0;sum.platinum=false;
        sum.plat_earned=sum.gold_earned=sum.silver_earned=sum.bronze_earned=0;
        for(auto& t:sum.trophies){
            auto full_id=text(t,"id",32);
            auto tid=full_id.size()==14?full_id.substr(10):std::string{};
            const bool is_earned=earned_ids.contains(tid);
            t["earned"]=is_earned;
            t["stateKnown"]=true;
            if(is_earned){
                ++sum.earned;
                auto tier=text(t,"tier",12);
                if(tier=="platinum"){sum.platinum=true;++sum.plat_earned;}
                else if(tier=="gold")++sum.gold_earned;
                else if(tier=="silver")++sum.silver_earned;
                else ++sum.bronze_earned;
                if(auto ait=earned_at.find(tid);ait!=earned_at.end()&&!ait->second.empty())t["earnedAt"]=ait->second;
            }
        }
        sum.total=static_cast<unsigned>(sum.trophies.size());
        sum.valid=sum.total>0;
        sum.source_platform="PS4";
        return true;
    }
    if(!conf_root.empty()){
        auto sfm=ps4::load_sfm_config([](const std::string& p,int f){return checked_open(p,f);},conf_root,npwr);
        if(sfm.valid){
            sum.valid=true;
            sum.source_platform="PS4";
            if(sum.title.empty())sum.title=sfm.title;
            sum.total=0;sum.earned=0;sum.unknown=0;sum.hidden_count=0;sum.platinum=false;
            sum.plat_earned=sum.gold_earned=sum.silver_earned=sum.bronze_earned=0;
            sum.trophies=Json::array();
            for(const auto& [id,def]:sfm.defs){
                char tid[8]{};snprintf(tid,sizeof tid,"%04u",id);
                const bool is_earned=earned_ids.contains(tid);
                ++sum.total;
                if(def.hidden)++sum.hidden_count;
                if(is_earned){
                    ++sum.earned;
                    if(def.grade=='P'){sum.platinum=true;++sum.plat_earned;}
                    else if(def.grade=='G')++sum.gold_earned;
                    else if(def.grade=='S')++sum.silver_earned;
                    else ++sum.bronze_earned;
                }
                if(need_trophies&&!game_id.empty()){
                    Json t={
                        {"id",game_id+"-"+tid},{"gameId",game_id},
                        {"title",def.name.empty()?(std::string("Trophy ")+tid):def.name},
                        {"description",def.detail},{"tier",ps4::detail::tier_name(def.grade)},
                        {"earned",is_earned},{"stateKnown",true},{"hidden",def.hidden}
                    };
                    if(is_earned){
                        if(auto ait=earned_at.find(tid);ait!=earned_at.end()&&!ait->second.empty())t["earnedAt"]=ait->second;
                    }
                    sum.trophies.push_back(std::move(t));
                }
            }
            return true;
        }
    }
    if(!earned_ids.empty()){
        sum.earned=static_cast<unsigned>(earned_ids.size());
        if(sum.total<sum.earned)sum.total=sum.earned;
        sum.unknown=0;
        sum.valid=true;
        sum.source_platform="PS4";
        return true;
    }
    return false;
}
Ps5TrophySummary read_any_trophy_set(const Roots& roots,const std::string& npwr,const std::string& platform,
                                     const Context& context,const std::string& game_id,bool need_trophies){
    if(platform!="PS4"){
        auto ps5=read_ps5_trophy_set(roots,npwr,context,game_id,need_trophies);
        if(ps5.valid)return ps5;
    }
    const auto ps4_conf=ps4::conf_root_from_ps5(roots.definitions);
    const auto ps4_data=ps4::data_root_from_ps5(roots.states);
    // 1. Primary unencrypted PS4 source: read-only trophy_local.db (active user first, then all local profiles).
    const bool all_profiles=include_all_profiles(roots);
    for(const auto& db_path:candidate_ps4_trophy_dbs(roots,true,context)){
        if(!context.alive())break;
        auto found=read_ps4_trophy_db_file(db_path,ps4_conf,npwr,game_id,need_trophies,context);
        if(auto it=found.find(npwr);it!=found.end()&&it->second.valid){
            if(it->second.earned==0)(void)apply_ps4_manual_progress(it->second,npwr,ps4_conf,game_id,need_trophies);
            return std::move(it->second);
        }
        if(!all_profiles)break;
    }
    // 2. Fallback: unencrypted TROPUSR.DAT + TROPHY.TRP/TROPCONF.SFM.
    Ps5TrophySummary catalog_fallback;
    if(!ps4_conf.empty()||!ps4_data.empty()){
        auto ps4_sum=ps4::read_trophy_set(
            [](const std::string& path,int flags){return checked_open(path,flags);},
            ps4_conf,ps4_data,npwr,game_id,need_trophies);
        if(ps4_sum.valid){
            Ps5TrophySummary out;
            out.valid=true;
            out.platinum=ps4_sum.platinum;
            out.earned=ps4_sum.earned;
            out.total=ps4_sum.total;
            out.unknown=ps4_sum.unknown;
            out.hidden_count=ps4_sum.hidden_count;
            out.plat_earned=ps4_sum.plat_earned;
            out.gold_earned=ps4_sum.gold_earned;
            out.silver_earned=ps4_sum.silver_earned;
            out.bronze_earned=ps4_sum.bronze_earned;
            out.title=std::move(ps4_sum.title);
            out.source_platform="PS4";
            out.trophies=std::move(ps4_sum.trophies);
            return out;
        }
        // 3. Layer A + C: expose unencrypted TROPHY.TRP catalog and overlay ps4_trophy_progress.json if present.
        if(ps4_sum.catalog_only&&ps4_sum.total>0){
            catalog_fallback.valid=true;
            catalog_fallback.total=ps4_sum.total;
            catalog_fallback.unknown=ps4_sum.unknown;
            catalog_fallback.hidden_count=ps4_sum.hidden_count;
            catalog_fallback.title=std::move(ps4_sum.title);
            catalog_fallback.source_platform="PS4";
            catalog_fallback.trophies=std::move(ps4_sum.trophies);
            (void)apply_ps4_manual_progress(catalog_fallback,npwr,ps4_conf,game_id,need_trophies);
            return catalog_fallback;
        }
    }
    if(apply_ps4_manual_progress(catalog_fallback,npwr,ps4_conf,game_id,need_trophies)&&catalog_fallback.valid){
        return catalog_fallback;
    }
    if(platform=="PS4"){
        return read_ps5_trophy_set(roots,npwr,context,game_id,need_trophies);
    }
    return {};
}
std::string custom_linked_npwr(const std::string& cust_id){
    auto store=Json::parse(load_custom_games_json(),nullptr,false);
    if(!store.is_object()||!store.contains("games")||!store["games"].is_array())return {};
    for(const auto& item:store["games"]){
        if(!item.is_object()||text(item,"id",9)!=cust_id)continue;
        auto npwr=text(item,"linked_npwr",12);
        if(npwr.empty())npwr=text(item,"trophyNpwrId",12);
        return identifier(npwr,"NPWR",12)?npwr:std::string{};
    }
    return {};
}
Ps5TrophySummary load_portable_trophies_as_summary(const std::string& safe_key,const std::string& game_id,bool need_trophies){
    Ps5TrophySummary out;
    if(safe_key.empty())return out;
    auto raw=read_portable_trophies_json(safe_key);
    if(raw.empty())return out;
    auto j=Json::parse(raw,nullptr,false);
    if(!j.is_object()||!j.contains("trophies")||!j["trophies"].is_array())return out;
    const auto& arr=j["trophies"];
    out.valid=true;
    out.total=static_cast<unsigned>(arr.size());
    out.trophies=Json::array();
    unsigned idx=0;
    for(const auto& tr:arr){
        if(!tr.is_object())continue;
        auto grade=text(tr,"grade",16);
        if(grade.empty())grade=text(tr,"tier",16);
        if(grade!="platinum"&&grade!="gold"&&grade!="silver"&&grade!="bronze")grade="bronze";
        const bool unlocked=tr.value("unlocked",tr.value("earned",false));
        const bool hidden=tr.value("hidden",false);
        if(hidden)++out.hidden_count;
        if(unlocked){
            ++out.earned;
            if(grade=="platinum"){++out.plat_earned;out.platinum=true;}
            else if(grade=="gold")++out.gold_earned;
            else if(grade=="silver")++out.silver_earned;
            else ++out.bronze_earned;
        }
        if(need_trophies){
            char id_buf[32]{};
            const auto raw_tid=text(tr,"id",32);
            std::string tid;
            if(raw_tid.size()==14&&raw_tid.starts_with(game_id+"-"))tid=raw_tid;
            else{
                std::snprintf(id_buf,sizeof id_buf,"%s-%04u",game_id.c_str(),idx);
                tid=id_buf;
            }
            auto name=text(tr,"name",200);
            if(name.empty())name=text(tr,"title",200);
            auto detail=text(tr,"detail",1000);
            if(detail.empty())detail=text(tr,"description",1000);
            auto when=text(tr,"unlockTimestamp",40);
            if(when.empty())when=text(tr,"earnedAt",40);
            Json entry={{"id",tid},{"gameId",game_id},{"tier",grade},{"title",name},
                {"description",detail},{"earned",unlocked},{"stateKnown",true},{"hidden",hidden}};
            if(unlocked&&!when.empty())entry["earnedAt"]=when;
            out.trophies.push_back(std::move(entry));
        }
        ++idx;
    }
    if(j.contains("summary")&&j["summary"].is_object()){
        const auto& s=j["summary"];
        if(out.total==0&&s.contains("total")&&s["total"].is_number_unsigned())out.total=s["total"].get<unsigned>();
        if(out.earned==0&&s.contains("earned")&&s["earned"].is_number_unsigned())out.earned=s["earned"].get<unsigned>();
        if(!out.platinum&&s.value("platinumEarned",false))out.platinum=true;
    }
    out.valid=out.total>0||out.earned>0;
    return out;
}
#endif
#ifdef TROFY_WEB_HELPER
std::string web_trophy_state_stamp(const Roots& roots,unsigned profile,const std::vector<std::string>& npwrs){
    if(!same_profile(profile)||npwrs.empty())return {};
    std::string stamp;
    const auto ps4_data=ps4::data_root_from_ps5(roots.states);
    const auto ps4_db=ps4::trophy_db_path_from_ps5(roots.states);
    if(!ps4_db.empty()){
        File f(ps4_db,128*1024*1024);
        if(f.fd>=0)stamp+="PS4DB="+revision(f)+";";
    }
    for(const auto& npwr:npwrs){
        if(!identifier(npwr,"NPWR",12))continue;
        auto add_stat=[&](const std::string& path){
            File f(path,4*1024*1024);
            if(f.fd>=0){stamp+=npwr+"="+revision(f)+";";}
        };
        if(!roots.states.empty())add_stat(roots.states+"/"+npwr+"/TRPTITLE.DAT");
        if(!ps4_data.empty())add_stat(ps4_data+"/"+npwr+"/TROPUSR.DAT");
    }
    return stamp;
}
std::string web_trophy_sets(const Roots& roots,unsigned profile){
    if(!same_profile(profile))return "{\"sets\":[]}";
    std::atomic<bool> canceled{false};
    Context context{canceled,Clock::now()+std::chrono::milliseconds(4000)};
    std::map<std::string,std::string> real_by_npwr;
    std::map<std::string,std::string> custom_by_npwr;
    if(!roots.cache.empty()){
        File cache(roots.cache+"/index.json",4*1024*1024);
        auto cached=parse(cache.read(0,cache.fd>=0?cache.original.st_size:0,context),4*1024*1024);
        if(cached.is_object()&&cached.contains("games")&&cached["games"].is_array()){
            for(const auto& g:cached["games"]){
                auto gid=text(g,"id",9);auto bind=text(g,"trophyBinding",12);
                if((identifier(gid,"PPSA",9)||identifier(gid,"CUSA",9))&&identifier(bind,"NPWR",12)){
                    real_by_npwr.emplace(bind,gid);
                }
            }
        }
    }
    auto cstore=Json::parse(load_custom_games_json(),nullptr,false);
    if(cstore.is_object()&&cstore.contains("games")&&cstore["games"].is_array()){
        for(const auto& g:cstore["games"]){
            auto gid=text(g,"id",9);
            auto npwr=text(g,"linked_npwr",12);if(npwr.empty())npwr=text(g,"trophyNpwrId",12);
            if(identifier(gid,"CUST",9)&&identifier(npwr,"NPWR",12))custom_by_npwr.emplace(npwr,gid);
        }
    }
    Json sets=Json::array();
    std::set<std::string> seen_npwr;
    unsigned scanned=0;bool partial=false;
    for(const auto& entry:direct_entries(roots.states,context,scanned,partial,512)){
        if(!context.alive()){partial=true;break;}
        if(!identifier(entry,"NPWR",12))continue;
        auto summary=read_ps5_trophy_set(roots,entry,context,"",false);
        if(!summary.valid)continue;
        seen_npwr.insert(entry);
        std::string status="unlinked",matched;
        if(auto it=real_by_npwr.find(entry);it!=real_by_npwr.end()){status="library";matched=it->second;}
        else if(auto it=custom_by_npwr.find(entry);it!=custom_by_npwr.end()){status="custom";matched=it->second;}
        sets.push_back({
            {"npwrId",entry},{"title",summary.title.empty()?entry:summary.title},
            {"platform","PS5"},{"earned",summary.earned},{"total",summary.total},{"unknown",summary.unknown},
            {"hiddenCount",summary.hidden_count},
            {"platinumEarned",summary.platinum},{"status",status},{"matchedGameId",matched},
            {"tiers",{{"platinum",summary.plat_earned},{"gold",summary.gold_earned},{"silver",summary.silver_earned},{"bronze",summary.bronze_earned}}},
            {"formatUnsupported",false}
        });
    }
    // Strictly read-only PS4 trophy discovery:
    // 1. Primary: unencrypted trophy_local.db (active user first, then all local profiles).
    const auto ps4_conf=ps4::conf_root_from_ps5(roots.definitions);
    const auto ps4_data=ps4::data_root_from_ps5(roots.states);
    const bool all_profiles=include_all_profiles(roots);
    std::map<std::string,Ps5TrophySummary> ps4_db_sets;
    for(const auto& db_path:candidate_ps4_trophy_dbs(roots,all_profiles,context)){
        if(!context.alive()){partial=true;break;}
        auto found=read_ps4_trophy_db_file(db_path,ps4_conf,"","",false,context);
        for(auto& [npwr,sum]:found){
            if(seen_npwr.contains(npwr)||ps4_db_sets.contains(npwr))continue;
            ps4_db_sets.emplace(npwr,std::move(sum));
        }
    }
    for(const auto& [entry,sum]:ps4_db_sets){
        seen_npwr.insert(entry);
        std::string status="unlinked",matched;
        if(auto it=real_by_npwr.find(entry);it!=real_by_npwr.end()){status="library";matched=it->second;}
        else if(auto it=custom_by_npwr.find(entry);it!=custom_by_npwr.end()){status="custom";matched=it->second;}
        sets.push_back({
            {"npwrId",entry},{"title",sum.title.empty()?entry:sum.title},
            {"platform","PS4"},{"earned",sum.earned},{"total",sum.total},{"unknown",sum.unknown},
            {"hiddenCount",sum.hidden_count},
            {"platinumEarned",sum.platinum},{"status",status},{"matchedGameId",matched},
            {"tiers",{{"platinum",sum.plat_earned},{"gold",sum.gold_earned},{"silver",sum.silver_earned},{"bronze",sum.bronze_earned}}},
            {"formatUnsupported",false}
        });
    }
    // 2. Fallback: unencrypted TROPUSR.DAT + TROPHY.TRP/TROPCONF.SFM for any remaining NPWR folders.
    std::set<std::string> ps4_candidates;
    unsigned ps4_scanned=0;bool ps4_partial=false;
    if(!ps4_data.empty()){
        for(const auto& entry:direct_entries(ps4_data,context,ps4_scanned,ps4_partial,256)){
            if(identifier(entry,"NPWR",12))ps4_candidates.insert(entry);
        }
    }
    if(!ps4_conf.empty()){
        for(const auto& entry:direct_entries(ps4_conf,context,ps4_scanned,ps4_partial,256)){
            if(identifier(entry,"NPWR",12))ps4_candidates.insert(entry);
        }
    }
    for(const auto& entry:ps4_candidates){
        if(!context.alive()){partial=true;break;}
        if(seen_npwr.contains(entry))continue;
        // If active user lacked this NPWR in trophy_local.db and all_profiles was off, check fallback DBs read-only.
        Ps5TrophySummary db_fallback;
        if(!all_profiles){
            for(const auto& db_path:candidate_ps4_trophy_dbs(roots,true,context)){
                auto found=read_ps4_trophy_db_file(db_path,ps4_conf,entry,"",false,context);
                if(auto it=found.find(entry);it!=found.end()&&it->second.valid){db_fallback=std::move(it->second);break;}
            }
        }
        std::string status="unlinked",matched;
        if(auto it=real_by_npwr.find(entry);it!=real_by_npwr.end()){status="library";matched=it->second;}
        else if(auto it=custom_by_npwr.find(entry);it!=custom_by_npwr.end()){status="custom";matched=it->second;}
        if(db_fallback.valid){
            seen_npwr.insert(entry);
            sets.push_back({
                {"npwrId",entry},{"title",db_fallback.title.empty()?entry:db_fallback.title},
                {"platform","PS4"},{"earned",db_fallback.earned},{"total",db_fallback.total},{"unknown",db_fallback.unknown},
                {"hiddenCount",db_fallback.hidden_count},
                {"platinumEarned",db_fallback.platinum},{"status",status},{"matchedGameId",matched},
                {"tiers",{{"platinum",db_fallback.plat_earned},{"gold",db_fallback.gold_earned},{"silver",db_fallback.silver_earned},{"bronze",db_fallback.bronze_earned}}},
                {"formatUnsupported",false}
            });
            continue;
        }
        auto ps4_sum=ps4::read_trophy_set(
            [](const std::string& path,int flags){return checked_open(path,flags);},
            ps4_conf,ps4_data,entry,"",false);
        if(ps4_sum.valid){
            sets.push_back({
                {"npwrId",entry},{"title",ps4_sum.title.empty()?entry:ps4_sum.title},
                {"platform","PS4"},{"earned",ps4_sum.earned},{"total",ps4_sum.total},{"unknown",ps4_sum.unknown},
                {"hiddenCount",ps4_sum.hidden_count},
                {"platinumEarned",ps4_sum.platinum},{"status",status},{"matchedGameId",matched},
                {"tiers",{{"platinum",ps4_sum.plat_earned},{"gold",ps4_sum.gold_earned},{"silver",ps4_sum.silver_earned},{"bronze",ps4_sum.bronze_earned}}},
                {"formatUnsupported",false},{"catalogAvailable",true},{"unlocksAvailable",true}
            });
        }else if(ps4_sum.catalog_only){
            Ps5TrophySummary overlay;
            overlay.title=ps4_sum.title;
            overlay.total=ps4_sum.total;
            overlay.unknown=ps4_sum.unknown;
            overlay.hidden_count=ps4_sum.hidden_count;
            overlay.source_platform="PS4";
            const bool has_sync=apply_ps4_manual_progress(overlay,entry,ps4_conf,"",false);
            sets.push_back({
                {"npwrId",entry},{"title",overlay.title.empty()?entry:overlay.title},
                {"platform","PS4"},{"earned",overlay.earned},{"total",overlay.total},{"unknown",overlay.unknown},
                {"hiddenCount",overlay.hidden_count},
                {"platinumEarned",overlay.platinum},{"status",status},{"matchedGameId",matched},
                {"tiers",{{"platinum",overlay.plat_earned},{"gold",overlay.gold_earned},{"silver",overlay.silver_earned},{"bronze",overlay.bronze_earned}}},
                {"formatUnsupported",false},{"catalogAvailable",true},{"unlocksAvailable",has_sync}
            });
        }else{
            Ps5TrophySummary overlay;
            const bool has_sync=apply_ps4_manual_progress(overlay,entry,ps4_conf,"",false);
            sets.push_back({
                {"npwrId",entry},{"title",has_sync&&!overlay.title.empty()?overlay.title:entry},
                {"platform","PS4"},{"earned",overlay.earned},{"total",overlay.total},{"unknown",overlay.unknown},
                {"hiddenCount",overlay.hidden_count},{"platinumEarned",overlay.platinum},
                {"status",status},{"matchedGameId",matched},
                {"tiers",{{"platinum",overlay.plat_earned},{"gold",overlay.gold_earned},{"silver",overlay.silver_earned},{"bronze",overlay.bronze_earned}}},
                {"formatUnsupported",!has_sync},{"catalogAvailable",false},{"unlocksAvailable",has_sync}
            });
        }
    }
    return Json{{"sets",std::move(sets)},{"partial",partial||ps4_partial}}.dump(-1,' ',false,Json::error_handler_t::replace);
}
std::string web_parse_uploaded_ps4_db(const Roots& roots,unsigned profile,const std::string& npwr,const std::string& db_path){
    if(!same_profile(profile)||!identifier(npwr,"NPWR",12)||db_path.empty())return "{}";
    std::atomic<bool> canceled{false};
    Context context{canceled,Clock::now()+std::chrono::milliseconds(4000)};
    const auto ps4_conf=ps4::conf_root_from_ps5(roots.definitions);
    auto found=read_ps4_trophy_db_file(db_path,ps4_conf,npwr,npwr.substr(0,9),true,context);
    auto it=found.find(npwr);
    if(it==found.end()||!it->second.valid)return "{}";
    Json earned_ids=Json::array();
    Json earned_at=Json::object();
    for(const auto& t:it->second.trophies){
        if(!t.is_object()||!t.value("earned",false)||!t.value("stateKnown",false))continue;
        auto full_id=text(t,"id",32);
        if(full_id.size()<4)continue;
        auto tid=full_id.substr(full_id.size()-4);
        if(tid.find_first_not_of("0123456789")!=std::string::npos)continue;
        earned_ids.push_back(tid);
        auto dt=text(t,"earnedAt",40);
        if(!dt.empty())earned_at[tid]=dt;
    }
    return Json{
        {"source","db_upload"},
        {"earnedIds",std::move(earned_ids)},
        {"earnedAt",std::move(earned_at)},
        {"earned",it->second.earned},
        {"total",it->second.total}
    }.dump(-1,' ',false,Json::error_handler_t::replace);
}
std::string web_linked_trophies(const Roots& roots,unsigned profile,const std::string& npwr,const std::string& game_id){
    if(!same_profile(profile)||!identifier(npwr,"NPWR",12)||!identifier(game_id,"CUST",9))return "{}";
    std::atomic<bool> canceled{false};
    Context context{canceled,Clock::now()+std::chrono::milliseconds(1500)};
    auto summary=read_any_trophy_set(roots,npwr,"",context,game_id,true);
    if(!summary.valid||!summary.total)return "{}";
    return Json{
        {"valid",true},{"platform",summary.source_platform},
        {"earned",summary.earned},{"total",summary.total},{"unknown",summary.unknown},
        {"hiddenCount",summary.hidden_count},{"platinum",summary.platinum},
        {"tiers",{{"platinum",summary.plat_earned},{"gold",summary.gold_earned},{"silver",summary.silver_earned},{"bronze",summary.bronze_earned}}},
        {"trophies",std::move(summary.trophies)}
    }.dump(-1,' ',false,Json::error_handler_t::replace);
}
std::string web_console_titles(const Roots& roots,unsigned profile){
    if(!same_profile(profile))return "{\"titles\":[],\"captureFolders\":[]}";
    std::atomic<bool> canceled{false};
    Context context{canceled,Clock::now()+std::chrono::milliseconds(3500)};
    struct TitleEntry {
        std::string title,platform,npwr,npwr_platform;
        bool has_captures=false,has_icon=false,has_bg=false,in_library=false;
        unsigned earned=0,total=0;
        bool platinum=false;
    };
    std::map<std::string,TitleEntry> map;
    std::map<std::string,Ps5TrophySummary> trophy_cache;
    auto check_art=[&](const std::string& tid,TitleEntry& e){
        if(!e.has_icon){
            for(const auto& r:{roots.artwork,roots.metadata}){
                if(r.empty())continue;
                File f(r+"/"+tid+"/icon0.png",artwork_source_limit);
                if(f.fd>=0&&f.original.st_size>0){e.has_icon=true;break;}
            }
        }
        if(!e.has_bg){
            for(const auto& r:{roots.artwork,roots.metadata}){
                if(r.empty())continue;
                for(const auto& ext:{std::string("png"),std::string("dds")}){
                    File f(r+"/"+tid+"/pic0."+ext,original_source_limit);
                    if(f.fd>=0&&f.original.st_size>0){e.has_bg=true;break;}
                }
                if(e.has_bg)break;
            }
        }
    };
    // 1. Seed from cached catalog (existing library games).
    if(!roots.cache.empty()){
        File cache(roots.cache+"/index.json",4*1024*1024);
        auto cached=parse(cache.read(0,cache.fd>=0?cache.original.st_size:0,context),4*1024*1024);
        if(cached.is_object()&&cached.contains("games")&&cached["games"].is_array()){
            for(const auto& g:cached["games"]){
                auto gid=text(g,"id",9);
                if(!identifier(gid,"PPSA",9)&&!identifier(gid,"CUSA",9))continue;
                auto& e=map[gid];
                e.platform=gid.starts_with("CUSA")?"PS4":"PS5";
                e.in_library=true;
                auto t=text(g,"title",120);
                if(!t.empty()&&t!=gid)e.title=t;
                auto bind=text(g,"trophyBinding",12);
                if(identifier(bind,"NPWR",12)){e.npwr=bind;e.npwr_platform=e.platform;}
                e.earned=static_cast<unsigned>(std::max<double>(0,g.value("earned",0.0)));
                e.total=static_cast<unsigned>(std::max<double>(0,g.value("total",0.0)));
                e.platinum=g.value("platinum",false);
                check_art(gid,e);
            }
        }
    }
    // 2. Discover installed titles under /system_data/priv/appmeta/.
    unsigned scanned=0;bool partial=false;
    if(!roots.metadata.empty()){
        for(const auto& tid:direct_entries(roots.metadata,context,scanned,partial,1024)){
            if(!context.alive()){partial=true;break;}
            if((!identifier(tid,"PPSA",9)&&!identifier(tid,"CUSA",9))||tid=="PPSA09111"||tid=="PPSA99873"||tid=="PLHB00001")continue;
            auto& e=map[tid];
            e.platform=tid.starts_with("CUSA")?"PS4":"PS5";
            auto base=roots.metadata+"/"+tid;
            if(e.title.empty()){
                File param(base+"/param.json",65536);
                auto config=parse(param.read(0,param.fd>=0?param.original.st_size:0,context));
                auto local=config.find("localizedParameters");
                if(local!=config.end()&&local->is_object()){
                    for(auto language:context.languages){auto item=local->find(language);if(item!=local->end()){e.title=text(*item,"titleName",120);if(!e.title.empty())break;}}
                    if(e.title.empty()){auto def=text(*local,"defaultLanguage",15);auto item=local->find(def);if(item!=local->end())e.title=text(*item,"titleName",120);}
                }
            }
            if(e.npwr.empty()){
                auto bind=binding(base+"/trophy2/npbind.dat",context);
                if(bind.empty())bind=binding(base+"/uds/npbind.dat",context);
                if(identifier(bind,"NPWR",12)){e.npwr=bind;e.npwr_platform=e.platform;}
            }
            check_art(tid,e);
        }
    }
    // 3. Discover capture folders under /user/av_contents/{photo,video}/{NPXS40087,NPXS20001}/.
    if(!roots.media.empty()){
        unsigned media_scanned=0;bool media_partial=false;
        for(const auto& category:{std::string("photo"),std::string("video")}){
            for(const auto& app_ns:{std::string("NPXS40087"),std::string("NPXS20001")}){
                for(const auto& tid:direct_entries(roots.media+"/"+category+"/"+app_ns,context,media_scanned,media_partial,1024)){
                    if(!context.alive()){partial=true;break;}
                    if(!identifier(tid,"PPSA",9)&&!identifier(tid,"CUSA",9))continue;
                    auto& e=map[tid];
                    e.platform=tid.starts_with("CUSA")?"PS4":"PS5";
                    e.has_captures=true;
                    if(e.npwr.empty()){
                        auto bind=binding_from_captures(roots,tid,profile,context);
                        if(identifier(bind,"NPWR",12)){e.npwr=bind;e.npwr_platform=e.platform;}
                    }
                    check_art(tid,e);
                }
            }
        }
    }
    // 4. Enrich entries with live PS5/PS4 trophy counts and titles.
    for(auto& [tid,e]:map){
        if(!context.alive()){partial=true;break;}
        if(e.npwr.empty())continue;
        auto it=trophy_cache.find(e.npwr);
        if(it==trophy_cache.end()){
            auto sum=read_any_trophy_set(roots,e.npwr,e.platform,context,"",false);
            it=trophy_cache.emplace(e.npwr,std::move(sum)).first;
        }
        if(it->second.valid){
            e.earned=it->second.earned;
            e.total=it->second.total;
            e.platinum=it->second.platinum;
            e.npwr_platform=it->second.source_platform;
            if(e.title.empty()&&!it->second.title.empty())e.title=it->second.title;
        }
    }
    Json titles=Json::array();
    for(const auto& [tid,e]:map){
        titles.push_back({
            {"titleId",tid},
            {"title",e.title.empty()?tid:e.title},
            {"platform",e.platform},
            {"npwrId",e.npwr},
            {"npwrPlatform",e.npwr_platform.empty()?e.platform:e.npwr_platform},
            {"hasCaptures",e.has_captures},
            {"hasIcon",e.has_icon},
            {"hasBackground",e.has_bg},
            {"inLibrary",e.in_library},
            {"earned",e.earned},
            {"total",e.total},
            {"platinum",e.platinum}
        });
    }
    Json capture_folders=Json::array();
    if(!roots.media.empty()&&context.alive()){
        std::map<std::string,std::pair<std::string,unsigned>> qk_folders;
        for(const auto& category:{std::string("video"),std::string("photo")}){
            if(!context.alive())break;
            unsigned qk_scanned=0;bool qk_partial=false;
            const std::string qk_root=roots.media+"/"+category+"/_QkVidEdt";
            for(const auto& sub:direct_entries(qk_root,context,qk_scanned,qk_partial,256)){
                if(!context.alive())break;
                if(!safe_media_segment(sub))continue;
                unsigned file_scanned=0;bool file_partial=false;
                unsigned count=0;
                for(const auto& fname:direct_entries(qk_root+"/"+sub,context,file_scanned,file_partial,128)){
                    if(!media_extension_if_valid(category,fname,true).empty())++count;
                }
                auto key="_QkVidEdt/"+sub;
                auto it=qk_folders.find(key);
                if(it==qk_folders.end())qk_folders.emplace(std::move(key),std::pair{category,count});
                else it->second.second+=count;
            }
        }
        for(const auto& [full_key,info]:qk_folders){
            capture_folders.push_back({
                {"folder",full_key},
                {"name",full_key.substr(10)},
                {"category",info.first},
                {"count",info.second}
            });
        }
    }
    return Json{{"titles",std::move(titles)},{"captureFolders",std::move(capture_folders)},{"partial",partial}}.dump(-1,' ',false,Json::error_handler_t::replace);
}
#endif
static std::string file_cache_id(const std::string& path,const struct stat& st){
    return path+"|"+std::to_string(st.st_size)+"|"+std::to_string(st.st_mtim.tv_sec)+"|"+std::to_string(st.st_mtim.tv_nsec);
}
int open_video_stream(const Roots& roots,unsigned profile,const std::string& key,std::uint64_t& out_size,int& out_open_errno,int& out_raw_errno,std::string& out_resolved_path){
    out_size=0;out_open_errno=0;out_raw_errno=0;out_resolved_path.clear();
    if(!same_profile(profile)||!valid_video_stream_key(key.data(),key.size())||roots.media.empty()){
        out_open_errno=EINVAL;
        return -1;
    }
    const std::string full=roots.media+"/"+key;
    out_resolved_path=full;
    if(full.size()>512||full.find("/../")!=std::string::npos||full.find("/./")!=std::string::npos||full.find("//")!=std::string::npos){
        out_open_errno=EINVAL;
        return -1;
    }
    // Tier 1: exact same proven read-only open primitive used by 4K screenshots & web capture streaming.
    errno=0;
    int fd=checked_open(full,0);
    if(fd<0){
        out_open_errno=errno?errno:EIO;
        // Tier 2: pure OrbisOS O_RDONLY (0) fallback with pre/post lstat/fstat validation (zero Linux-only flags).
        struct stat pre{};
        // A flag compatibility retry must not bypass a rejected symlink in a parent.
        if(out_open_errno!=EINVAL&&out_open_errno!=EOPNOTSUPP&&out_open_errno!=EPERM)return -1;
        for(auto pos=full.find('/',1);pos!=full.npos;pos=full.find('/',pos+1)){
            struct stat dir{};
            if(lstat(full.substr(0,pos).c_str(),&dir)||!S_ISDIR(dir.st_mode)){out_raw_errno=ENOTDIR;return -1;}
        }
        errno=0;
        if(lstat(full.c_str(),&pre)==0&&S_ISREG(pre.st_mode)&&pre.st_size>0){
            errno=0;
            fd=raw_open(full.c_str(),0);
            if(fd<0){
                out_raw_errno=errno?errno:EIO;
                return -1;
            }
            struct stat post{};
            if(fstat(fd,&post)||!S_ISREG(post.st_mode)||post.st_dev!=pre.st_dev||post.st_ino!=pre.st_ino||post.st_size<=0){
                out_raw_errno=errno?errno:EINVAL;
                close(fd);
                return -1;
            }
            out_size=static_cast<std::uint64_t>(post.st_size);
            return fd;
        }
        out_raw_errno=errno?errno:ENOENT;
        return -1;
    }
    struct stat st{};
    if(fstat(fd,&st)||!S_ISREG(st.st_mode)){
        out_open_errno=errno?errno:EISDIR;
        close(fd);
        return -1;
    }
    if(st.st_size<=0){
        out_open_errno=ENODATA;
        close(fd);
        return -1;
    }
    out_size=static_cast<std::uint64_t>(st.st_size);
    return fd;
}
std::string read_original_cache_id(const Roots& roots,unsigned profile,const ArtRequest& request,std::atomic<bool>& cancel,int budget_ms){
    Context context{cancel,Clock::now()+std::chrono::milliseconds(std::min(budget_ms,4000))};
    if(!same_profile(profile)||!context.alive())return {};
    auto stat_id=[&](const std::string& path,size_t max)->std::string{
        File file(path,max);
        if(file.fd<0||file.original.st_size<=0)return {};
        return file_cache_id(path,file.original);
    };
    if(request.kind=="mediaThumb"){
        auto suffix=capture_format(roots,profile,request.key,context);if(suffix.empty())return {};
        if(request.key.starts_with("custom_gallery/")){
            auto root=custom_gallery_root(roots);
            if(root.empty())return {};
            return stat_id(root+"/"+request.key.substr(15),8*1024*1024ULL);
        }
        // Photos: ALWAYS key off the untouched full-res capture so we never
        // cache or display tiny blurry Sony thumbnails when higher-res exists.
        if(!media_ext_is_video(suffix)){
            auto id=stat_id(roots.media+"/"+request.key,capture_source_limit);
            if(!id.empty())return id;
        }
        for(const auto& extension:{std::string("jxr"),std::string("png"),std::string("jpeg"),std::string("jpg")}){
            auto id=stat_id(roots.media+"/thumbnails/"+request.key+"."+extension,capture_source_limit);
            if(!id.empty())return id;
        }
        if(media_ext_is_video(suffix)){
            const std::string full=roots.media+"/"+request.key;
            struct stat st{};
            if(!lstat(full.c_str(),&st)&&S_ISREG(st.st_mode)&&st.st_size>0)return file_cache_id(full,st);
        }
        return {};
    }
    if(request.kind=="cover"||request.kind=="background"){
        auto title=request.key.substr(0,9);
        if(request.key!=title)return {};
        if(identifier(title,"CUST",9)){
#ifdef TROFY_DISK_HELPER
            auto raw_json=load_custom_games_json();
            auto store=Json::parse(raw_json,nullptr,false);
            if(store.is_object()&&store.contains("games")&&store["games"].is_array()){
                const char* field=request.kind=="background"?"backgroundFile":"coverFile";
                for(const auto& item:store["games"]){
                    if(!item.is_object()||text(item,"id",9)!=title)continue;
                    auto fname=text(item,field,80);
                    if(fname.empty()||!valid_custom_image_name(fname))return {};
                    std::vector<unsigned char> bytes;std::string fmt,rev;
                    if(!read_custom_media(fname,bytes,fmt,rev)||rev.empty())return {};
                    return "custom:"+fname+"|"+rev;
                }
            }
#endif
            return {};
        }
        if(!identifier(title,"PPSA",9)&&!identifier(title,"CUSA",9))return {};
        if(request.kind=="background"){
            for(const auto& root:{roots.artwork,roots.metadata}){
                if(root.empty())continue;
                for(const auto& suffix:{std::string("png"),std::string("dds")}){
                    auto id=stat_id(root+"/"+title+"/pic0."+suffix,original_source_limit);
                    if(!id.empty())return id;
                }
            }
        }
        for(const auto& root:{roots.artwork,roots.metadata}){
            if(root.empty())continue;
            auto id=stat_id(root+"/"+title+"/icon0.png",original_source_limit);
            if(!id.empty())return id;
        }
#ifdef TROFY_DISK_HELPER
        if(request.kind=="cover"){
            std::vector<unsigned char> pbytes;std::string pfmt,prev;
            if(read_portable_cover(title,pbytes,pfmt,prev)&&!prev.empty()){
                return "portable:"+title+"|"+prev;
            }
        }
#endif
    }
    return {};
}
ArtSource read_original_source(const Roots& roots,unsigned profile,const ArtRequest& request,std::atomic<bool>& cancel,int budget_ms){
    const int cap=request.kind=="photo"||request.kind=="mediaThumb"?8000:4000;
    Context context{cancel,Clock::now()+std::chrono::milliseconds(std::min(budget_ms,cap))};
    if(!same_profile(profile)||!context.alive())return {};
    auto read_file=[&](const std::string& path,const std::string& format){
        const bool capture=request.kind=="mediaThumb"||request.kind=="photo";
        if(capture)errno=0;
        File file(path,capture?capture_source_limit:original_source_limit);
        if(file.fd<0)return ArtSource{};
        // File::read verifies the inode, size and nanosecond mtime after reading.
        // Avoid a second full-size copy of a 4K capture.
        auto bytes=file.read(0,file.original.st_size,context);
        if(bytes.empty()||(!capture&&bytes!=file.read(0,bytes.size(),context))||!same_profile(profile))return ArtSource{};
        if(format=="png"&&(bytes.size()<8||memcmp(bytes.data(),"\x89PNG\r\n\x1a\n",8)))return ArtSource{};
        return ArtSource{format,std::move(bytes),file_cache_id(path,file.original)};
    };
    if(request.kind=="mediaThumb"||request.kind=="photo"){
        auto suffix=capture_format(roots,profile,request.key,context);if(suffix.empty())return {};
        if(request.key.starts_with("custom_gallery/")){
            auto root=custom_gallery_root(roots);
            if(root.empty())return {};
            auto src=read_file(root+"/"+request.key.substr(15),suffix);
            if(src.bytes.empty())return {};
            if(request.kind=="mediaThumb")return {suffix=="png"?"custom-png":"custom-jpg",std::move(src.bytes),std::move(src.cache_id)};
            return src;
        }
        bool photo=!media_ext_is_video(suffix);
        // Full-screen lightbox/viewer ALWAYS reads the untouched original capture.
        if(request.kind=="photo"&&photo)return read_file(roots.media+"/"+request.key,suffix);
#ifdef TROFY_READER_PAYLOAD
        if(!photo&&request.kind=="photo"){
            // Only still-image sidecars of a validated clip are eligible. A
            // zero pixel budget probes dimensions without decoding pixels.
            ArtSource best;
            std::size_t largest=0;
            for(const char* ext:{"jxr","png","jpeg","jpg"}){
                auto candidate=read_file(roots.media+"/thumbnails/"+request.key+"."+ext,ext);
                if(candidate.bytes.empty())continue;
                std::size_t pixels=0;
                OriginalImage probe;
                if(candidate.format=="jxr")original_jxr(candidate.bytes,probe,0,&pixels);
                else original_raster(candidate.bytes,probe,0,&pixels);
                if(pixels>largest){largest=pixels;best=std::move(candidate);}
            }
            return best;
        }
#endif
        // Gallery card thumbnails for photos: ALWAYS decode from the crisp full-res
        // capture first (resampled to 1280x720 with Catmull-Rom) rather than tiny
        // blurry Sony system thumbnails. Fall back to thumbnails/ only if unreadable.
        if(photo){
            auto orig=read_file(roots.media+"/"+request.key,suffix);
            if(!orig.bytes.empty())return orig;
        }
        for(const auto& extension:{std::string("jxr"),std::string("png"),std::string("jpeg"),std::string("jpg")}){
            auto image=read_file(roots.media+"/thumbnails/"+request.key+"."+extension,extension);
            if(!image.bytes.empty())return image;
        }
        return {};
    }
    auto title=request.key.substr(0,9);
    const bool is_custom=identifier(title,"CUST",9);
    if(is_custom){
        if(request.kind=="cover"||request.kind=="background"){
            if(request.key!=title)return {};
#ifdef TROFY_DISK_HELPER
            auto raw_json=load_custom_games_json();
            auto store=Json::parse(raw_json,nullptr,false);
            if(!store.is_object()||!store.contains("games")||!store["games"].is_array())return {};
            const char* field=request.kind=="background"?"backgroundFile":"coverFile";
            for(const auto& item:store["games"]){
                if(!item.is_object()||text(item,"id",9)!=title)continue;
                auto fname=text(item,field,80);
                if(fname.empty()||!valid_custom_image_name(fname))return {};
                std::vector<unsigned char> bytes;std::string fmt,rev;
                if(!read_custom_media(fname,bytes,fmt,rev)||bytes.empty())return {};
                return {fmt=="jpg"?"custom-jpg":"custom-png",std::move(bytes),rev.empty()?std::string{}:("custom:"+fname+"|"+rev)};
            }
#endif
            return {};
        }
        if(request.kind!="trophy"||request.key.size()!=14||request.key[9]!='-'||request.key.find_first_not_of("0123456789",10)!=std::string::npos)return {};
    }else if(!identifier(title,"PPSA",9)&&!identifier(title,"CUSA",9))return {};
    auto read_capture_fallback=[&]()->ArtSource{
        if(roots.media.empty())return {};
        Context sub{context.cancel,std::min(context.deadline,Clock::now()+std::chrono::milliseconds(80))};
        unsigned scanned=0,checked=0;bool partial=false;
        auto directory=roots.media+"/photo/NPXS40087/"+title;
        for(const auto& shard:direct_entries(directory,sub,scanned,partial)){
            if(shard.size()!=3||shard.find_first_not_of("0123456789abcdef")!=std::string::npos)continue;
            for(const auto& filename:direct_entries(directory+"/"+shard,sub,scanned,partial)){
                if(filename.size()!=29||filename.substr(24)!=".meta"||!capture_base(filename.substr(0,24)))continue;
                if(!sub.alive()||++checked>24)return {};
                auto base_name=filename.substr(0,24);
                auto path=directory+"/"+shard+"/"+base_name;
                if(!capture_owner(path+".dat",profile,sub))continue;
                for(const auto& ext:{std::string("jxr"),std::string("png"),std::string("jpg"),std::string("jpeg")}){
                    File media(path+"."+ext,artwork_source_limit);
                    if(media.fd<0||media.original.st_size<=0)continue;
                    auto orig=read_file(path+"."+ext,ext);
                    if(!orig.bytes.empty())return orig;
                    auto key="photo/NPXS40087/"+title+"/"+shard+"/"+base_name+"."+ext;
                    for(const auto& text_ext:{std::string("jxr"),std::string("png"),std::string("jpeg"),std::string("jpg")}){
                        auto thumb=read_file(roots.media+"/thumbnails/"+key+"."+text_ext,text_ext);
                        if(!thumb.bytes.empty())return thumb;
                    }
                }
            }
            if(!sub.alive())return {};
        }
        return {};
    };
    if(request.kind=="cover"||request.kind=="background"){
        if(request.key!=title)return {};
        if(request.kind=="background"){
            for(const auto& root:{roots.artwork,roots.metadata}){
                if(root.empty())continue;
                for(const auto& suffix:{std::string("png"),std::string("dds")}){
                    auto image=read_file(root+"/"+title+"/pic0."+suffix,suffix);if(!image.bytes.empty())return image;
                }
            }
        }
        for(const auto& root:{roots.artwork,roots.metadata}){
            if(root.empty())continue;
            auto image=read_file(root+"/"+title+"/icon0.png","png");if(!image.bytes.empty())return image;
        }
#ifdef TROFY_DISK_HELPER
        if(request.kind=="cover"){
            std::vector<unsigned char> pbytes;std::string pfmt,prev;
            if(read_portable_cover(title,pbytes,pfmt,prev)&&!pbytes.empty()){
                return {pfmt=="jpg"?"custom-jpg":pfmt=="webp"?"custom-webp":"custom-png",std::move(pbytes),prev.empty()?std::string{}:("portable:"+title+"|"+prev)};
            }
        }
#endif
    }else if(request.kind!="trophy"||request.key.size()!=14||request.key[9]!='-'
             ||request.key.find_first_not_of("0123456789",10)!=std::string::npos)return {};
    std::string npwr;
    if(is_custom){
#if defined(TROFY_WEB_HELPER) || defined(TROFY_DISK_HELPER)
        npwr=custom_linked_npwr(title);
#endif
    }else{
        npwr=resolve_npwr(roots,title,profile,context);
    }
    if(npwr.empty())return request.kind=="cover"&&!is_custom?read_capture_fallback():ArtSource{};
    if(request.kind=="trophy"){
        File state(roots.states+"/"+npwr+"/TRPTITLE.DAT",2*1024*1024);
        if(state.fd<0){
#if defined(TROFY_WEB_HELPER) || defined(TROFY_DISK_HELPER)
            const auto ps4_conf=ps4::conf_root_from_ps5(roots.definitions);
            const int tidx=static_cast<int>(strtoul(request.key.substr(10).c_str(),nullptr,10));
            if(!ps4_conf.empty()){
                auto icon=ps4::read_trp_icon([](const std::string& p,int f){return checked_open(p,f);},ps4_conf,npwr,tidx);
                if(!icon.empty()&&same_profile(profile))return {"png",std::move(icon)};
            }
#endif
            return {};
        }
        auto rev=revision(state);
        auto skey=std::to_string(profile)+":"+npwr;
        auto index=static_cast<unsigned>(strtoul(request.key.substr(10).c_str(),nullptr,10));
        bool hit=false,earned=false;
        {
            std::lock_guard<std::mutex> lock(artwork_cache_mutex);
            auto it=state_cache.find(skey);
            if(it!=state_cache.end()&&it->second.rev==rev&&state.stable()){
                it->second.touched=++artwork_cache_tick;
                hit=true;
                earned=index<it->second.states.size()&&it->second.states[index].earned==1;
            }
        }
        if(!hit){
            std::vector<State> states;
            auto bytes=state.read(0,state.original.st_size,context);
            if(bytes.empty()||bytes!=state.read(0,bytes.size(),context)||!decode_state(bytes,states)||!state.stable())return {};
            earned=index<states.size()&&states[index].earned==1;
            std::lock_guard<std::mutex> lock(artwork_cache_mutex);
            state_cache[skey]={rev,std::move(states),++artwork_cache_tick};
            trim_lru(state_cache,24);
        }
        if(!earned)return {};
    }
    File ucp(roots.definitions+"/"+npwr+"/TROPHY.UCP",64*1024*1024);
    if(ucp.fd<0){
#if defined(TROFY_WEB_HELPER) || defined(TROFY_DISK_HELPER)
        if(request.kind=="cover"||request.kind=="trophy"){
            const auto ps4_conf=ps4::conf_root_from_ps5(roots.definitions);
            const int tidx=request.kind=="trophy"?static_cast<int>(strtoul(request.key.substr(10).c_str(),nullptr,10)):-1;
            if(!ps4_conf.empty()){
                auto icon=ps4::read_trp_icon([](const std::string& p,int f){return checked_open(p,f);},ps4_conf,npwr,tidx);
                if(!icon.empty()&&same_profile(profile))return {"png",std::move(icon)};
            }
        }
#endif
        return request.kind=="cover"?read_capture_fallback():ArtSource{};
    }
    auto ucp_rev=revision(ucp);
    std::string lang_key;
    for(const auto* l:context.languages)if(*l){if(!lang_key.empty())lang_key+=",";lang_key+=l;}
    auto ukey=std::to_string(profile)+":"+npwr+":"+lang_key;
    auto name=(request.kind=="cover"||request.kind=="background")?"game":"trop"+request.key.substr(10)+".png";
    Entry entry{0,0};
    bool ucp_hit=false,entry_found=false;
    {
        std::lock_guard<std::mutex> lock(artwork_cache_mutex);
        auto it=ucp_cache.find(ukey);
        if(it!=ucp_cache.end()&&it->second.rev==ucp_rev&&ucp.stable()){
            it->second.touched=++artwork_cache_tick;
            ucp_hit=true;
            auto f=it->second.entries.find(name);
            if(f!=it->second.entries.end()){entry=f->second;entry_found=true;}
        }
    }
    if(!ucp_hit){
        Json conf,meta;std::map<std::string,Entry> entries;
        if(!package(ucp,context,conf,meta,entries,false)||text(conf,"trophyNpCommId",12)!=npwr
           ||!conf.contains("trophySetVersion")||!conf.contains("trophyDefinitionRevision")||!ucp.stable()){
            return request.kind=="cover"?read_capture_fallback():ArtSource{};
        }
        auto f=entries.find(name);
        if(f!=entries.end()){entry=f->second;entry_found=true;}
        std::lock_guard<std::mutex> lock(artwork_cache_mutex);
        ucp_cache[ukey]={ucp_rev,std::move(entries),++artwork_cache_tick};
        trim_lru(ucp_cache,16);
    }
    if(!entry_found)return request.kind=="cover"?read_capture_fallback():ArtSource{};
    auto bytes=ucp.read(entry.offset,entry.size,context);
    if(bytes.empty()||bytes!=ucp.read(entry.offset,entry.size,context)||!same_profile(profile))return {};
    return {"png",std::move(bytes)};
}
std::string collect(const Roots& roots,unsigned profile,std::atomic<bool>& cancel,int budget_ms,const PageRequest& page) {
    auto resolve_custom_capture_link=[&](const Json& item)->std::string{
        auto lnk=text(item,"linkedCaptureTitleId",140);
        if(lnk.empty())lnk=text(item,"linkedTitleId",140);
        if(identifier(lnk,"PPSA",9)||identifier(lnk,"CUSA",9))return lnk;
        if(lnk.starts_with("_QkVidEdt/")&&safe_media_segment(lnk.substr(10)))return lnk;
        return {};
    };
    if(page.kind=="media-index"){
        if(!same_profile(profile))return "{}";
        Context context{cancel,Clock::now()+std::chrono::milliseconds(std::min(budget_ms,2400))};
        const bool all_profiles=include_all_profiles(roots);
        if(roots.media.empty()){
            Json resp={
                {"mode","live"},{"games",Json::array()},{"trophies",Json::array()},{"memories",Json::array()},
                {"indexed",false},{"partial",true},{"allProfiles",all_profiles},{"mediaIndex",Json::object()},
                {"diagnostics",Json::array({"MEDIA_INDEX:NO_MEDIA_ROOT"})}
            };
            return resp.dump();
        }
        std::set<std::string> wanted_ids;
        std::map<std::string,std::string> norm_titles;
        std::map<std::string,std::string> explicit_links;
        std::map<std::string,std::vector<std::string>> custom_capture_map;
        std::set<std::string> custom_id_set;
        std::vector<std::string> custom_ids;
        std::vector<std::string> game_order;
        std::set<std::string> game_order_seen;
        auto push_order=[&](const std::string& id){
            if(!id.empty()&&game_order_seen.insert(id).second)game_order.push_back(id);
        };
        auto add_title=[&](const std::string& id,const std::string& title){
            if(title.empty()||title==id)return;
            auto nt=normalize_title_match(title);
            if(nt.size()>=3)norm_titles.emplace(nt,id);
        };
        auto register_custom_link=[&](const std::string& cid,const std::string& linked_cap){
            if(cid.empty()||linked_cap.empty())return;
            if(identifier(linked_cap,"PPSA",9)||identifier(linked_cap,"CUSA",9)){
                wanted_ids.insert(linked_cap);
                auto& vec=custom_capture_map[linked_cap];
                if(std::find(vec.begin(),vec.end(),cid)==vec.end())vec.push_back(cid);
                push_order(linked_cap);
            }else if(linked_cap.starts_with("_QkVidEdt/")&&safe_media_segment(linked_cap.substr(10))){
                explicit_links.emplace(linked_cap,cid);
            }
        };
        std::string custom_rev;
#ifdef TROFY_DISK_HELPER
        {
            custom_rev=custom_games_revision();
            auto custom_store=Json::parse(load_custom_games_json(),nullptr,false);
            if(custom_store.is_object()&&custom_store.contains("games")&&custom_store["games"].is_array()){
                for(const auto& item:custom_store["games"]){
                    if(!item.is_object())continue;
                    auto cid=text(item,"id",9);
                    if(!identifier(cid,"CUST",9))continue;
                    if(custom_id_set.insert(cid).second)custom_ids.push_back(cid);
                    wanted_ids.insert(cid);
                    add_title(cid,text(item,"title",120));
                    register_custom_link(cid,resolve_custom_capture_link(item));
                }
            }
        }
#endif
        if(!roots.cache.empty()){
            File cache(roots.cache+"/index.json",4*1024*1024);
            auto cached=parse(cache.read(0,cache.fd<0?0:cache.original.st_size,context),4*1024*1024);
            if(cached.is_object()&&cached.contains("games")&&cached["games"].is_array()){
                for(const auto& g:cached["games"]){
                    auto id=text(g,"id",9);
                    if(identifier(id,"CUST",9)){
                        if(custom_id_set.insert(id).second)custom_ids.push_back(id);
                        wanted_ids.insert(id);
                        add_title(id,text(g,"title",120));
                        register_custom_link(id,resolve_custom_capture_link(g));
                        continue;
                    }
                    if(!identifier(id,"PPSA",9)&&!identifier(id,"CUSA",9))continue;
                    wanted_ids.insert(id);
                    push_order(id);
                    add_title(id,text(g,"title",120));
                    auto link=resolve_custom_capture_link(g);
                    if(!link.empty())explicit_links.emplace(link,id);
                }
            }
        }
        if(!roots.metadata.empty()&&context.alive()){
            unsigned meta_scanned=0;bool meta_partial=false;
            for(const auto& id:direct_entries(roots.metadata,context,meta_scanned,meta_partial,1024)){
                if(identifier(id,"PPSA",9)||identifier(id,"CUSA",9)){
                    wanted_ids.insert(id);
                    push_order(id);
                }
            }
        }
        bool index_partial=false;
        Json all_memories=Json::array();
        std::set<std::string> seen_keys;
        if(context.alive()){
            // 1. Query av_content.db ONCE read-only for the entire library.
            scan_av_content_db(roots,profile,all_profiles,wanted_ids,norm_titles,explicit_links,context,seen_keys,all_memories,8192);
            // 2. Discover which wanted title IDs actually have media directories.
            std::set<std::string> media_game_set;
            for(const auto& category:{std::string("photo"),std::string("video")}){
                for(const auto& app_ns:{std::string("NPXS40087"),std::string("NPXS20001")}){
                    if(!context.alive()){index_partial=true;break;}
                    unsigned ns_scanned=0;bool ns_partial=false;
                    for(const auto& id:direct_entries(roots.media+"/"+category+"/"+app_ns,context,ns_scanned,ns_partial,2048)){
                        if(!context.alive()){index_partial=true;break;}
                        if(wanted_ids.contains(id))media_game_set.insert(id);
                    }
                    if(ns_partial)index_partial=true;
                }
            }
            // Scan custom-linked and recently played games first.
            std::vector<std::string> media_games;
            for(const auto& id:game_order){
                if(media_game_set.erase(id))media_games.push_back(id);
            }
            for(const auto& id:media_game_set)media_games.push_back(id);
            // 3. Scan NPXS40087 .meta entries with a PER-GAME scan counter so
            // earlier games with many captures can never starve later games.
            for(const auto& id:media_games){
                if(!context.alive()||all_memories.size()>=8192){index_partial=true;break;}
                unsigned game_scanned=0;bool game_partial=false;
                for(const auto& category:{std::string("photo"),std::string("video")}){
                    if(!context.alive()){index_partial=true;break;}
                    auto dir=roots.media+"/"+category+"/NPXS40087/"+id;
                    for(const auto& shard:direct_entries(dir,context,game_scanned,game_partial,2048)){
                        if(!context.alive()){index_partial=true;break;}
                        if(shard.size()!=3||shard.find_first_not_of("0123456789abcdef")!=std::string::npos)continue;
                        auto shard_entries=direct_entries(dir+"/"+shard,context,game_scanned,game_partial,4096);
                        for(const auto& filename:shard_entries){
                            if(!context.alive()||all_memories.size()>=8192){index_partial=true;break;}
                            if(filename.size()!=29||filename.substr(24)!=".meta"||!capture_base(filename.substr(0,24)))continue;
                            auto base=filename.substr(0,24);
                            auto path=dir+"/"+shard+"/"+base;
                            if(!all_profiles&&!capture_owner(path+".dat",profile,context))continue;
                            std::string suffix;
                            const uint64_t media_cap=category=="photo"?capture_source_limit:8*1024*1024*1024ULL;
                            struct stat media_st{};
                            auto matched_ext=find_meta_media_ext(shard_entries,base,category);
                            if(!matched_ext.empty()){
                                File media(path+"."+matched_ext,media_cap);
                                if(media.fd>=0&&media.original.st_size>0){suffix=matched_ext;media_st=media.original;}
                            }
                            if(suffix.empty()){
                                auto extensions=category=="photo"?std::vector<std::string>{"jxr","png","jpg","jpeg","JXR","PNG","JPG","JPEG"}:std::vector<std::string>{"webm","mp4","WEBM","MP4","mkv","mov"};
                                for(const auto& ext:extensions){
                                    File media(path+"."+ext,media_cap);
                                    if(media.fd>=0&&media.original.st_size>0){suffix=ext;media_st=media.original;break;}
                                }
                            }
                            if(suffix.empty())continue;
                            auto key=category+"/NPXS40087/"+id+"/"+shard+"/"+base+"."+suffix;
                            if(!seen_keys.insert(key).second)continue;
                            std::string date;
                            uint64_t duration=0;
                            File meta(path+".meta",16384);
                            auto bytes=meta.read(0,meta.fd>=0?meta.original.st_size:0,context);
                            if(!bytes.empty()){
                                auto data=parse(bytes);
                                auto meta_id=text(data,"appVerTitleId",9);
                                if(!all_profiles&&meta_id!=id&&!(meta_id.empty()&&identifier(id,"NPXS",9))){seen_keys.erase(key);continue;}
                                if(data.contains("segmentInfo")){
                                    auto start=integer(data["segmentInfo"],"start",32503680000000ULL);
                                    if(start!=UINT64_MAX)date=capture_date(start);
                                    auto end=integer(data["segmentInfo"],"end",32503680000000ULL);
                                    if(end!=UINT64_MAX&&end>start)duration=end-start;
                                }
                            }else if(!all_profiles){
                                seen_keys.erase(key);continue;
                            }
                            if(date.empty())date=capture_date_from_stat(media_st,base+"."+suffix);
                            auto low_suffix=lower_ascii_str(suffix);
                            const bool is_vid=media_ext_is_video(low_suffix);
                            all_memories.push_back({
                                {"id",std::move(key)},{"gameId",id},{"title",is_vid?"Clipe de jogo":"Captura de tela"},
                                {"kind",is_vid?"video":"image"},{"format",std::move(low_suffix)},{"hdr",false},
                                {"date",std::move(date)},{"durationMs",duration},{"trophyIds",Json::array()}
                            });
                        }
                    }
                }
                if(game_partial)index_partial=true;
            }
            // 4. Scan direct NPXS40087/NPXS20001/_QkVidEdt/custom folders with per-game scan counters.
            std::vector<DirectMediaCandidate> direct_items;
            constexpr std::size_t max_direct_items=4096;
            for(const auto& id:media_games){
                if(!context.alive()||direct_items.size()>=max_direct_items){index_partial=true;break;}
                unsigned game_scanned=0;bool dir_partial=false;
                for(const auto& app_ns:{std::string("NPXS40087"),std::string("NPXS20001")}){
                    for(const auto& category:{std::string("photo"),std::string("video")}){
                        if(!context.alive()||direct_items.size()>=max_direct_items){index_partial=true;break;}
                        std::string rel=category+"/"+app_ns+"/"+id;
                        scan_direct_dir(roots.media+"/"+rel,rel,id,category,0,game_scanned,dir_partial,context,seen_keys,direct_items,max_direct_items,4096,false,all_profiles,profile);
                    }
                }
                if(dir_partial)index_partial=true;
            }
            for(const auto& category:{std::string("video"),std::string("photo")}){
                if(!context.alive()||direct_items.size()>=max_direct_items){index_partial=true;break;}
                std::set<std::string> top_folders={"_QkVidEdt"};
                unsigned top_scanned=0;bool top_partial=false;
                for(const auto& ns:direct_entries(roots.media+"/"+category,context,top_scanned,top_partial,128)){
                    if(!safe_media_segment(ns)||ns=="NPXS40087"||ns=="NPXS20001"||ns=="thumbnails"||ns=="cache")continue;
                    top_folders.insert(ns);
                }
                if(top_partial)index_partial=true;
                for(const auto& ns_name:top_folders){
                    if(!context.alive()||direct_items.size()>=max_direct_items){index_partial=true;break;}
                    const bool is_qk=(ns_name=="_QkVidEdt");
                    const std::string ns_abs=roots.media+"/"+category+"/"+ns_name;
                    unsigned ns_scanned=0;bool ns_partial=false;
                    for(const auto& sub:direct_entries(ns_abs,context,ns_scanned,ns_partial,512)){
                        if(!context.alive()||direct_items.size()>=max_direct_items){index_partial=true;break;}
                        if(!safe_media_segment(sub))continue;
                        std::string matched=match_capture_subfolder(ns_name,sub,wanted_ids,explicit_links,norm_titles);
                        if(matched.empty())continue;
                        std::string rel=category+"/"+ns_name+"/"+sub;
                        unsigned sub_scanned=0;bool dir_partial=false;
                        scan_direct_dir(ns_abs+"/"+sub,rel,matched,category,0,sub_scanned,dir_partial,context,seen_keys,direct_items,max_direct_items,4096,is_qk,all_profiles,profile);
                        if(dir_partial)index_partial=true;
                    }
                    if(ns_partial)index_partial=true;
                }
            }
            for(auto& item:direct_items){
                if(all_memories.size()>=8192){index_partial=true;break;}
                if(!seen_keys.insert(item.key).second)continue;
                all_memories.push_back({
                    {"id",std::move(item.key)},{"gameId",std::move(item.game_id)},{"title",std::move(item.title)},
                    {"kind",media_ext_is_video(item.format)?"video":"image"},{"format",item.format},{"hdr",item.format=="jxr"},
                    {"date",std::move(item.date)},{"durationMs",0},{"trophyIds",Json::array()}
                });
            }
        }else{
            index_partial=true;
        }
#ifdef TROFY_DISK_HELPER
        for(const auto& cid:custom_ids){
            if(!context.alive()){index_partial=true;break;}
            collect_custom_gallery(roots,cid,context,all_memories,256);
        }
#endif
        struct GameBucket : trofy::MediaCounts {std::set<std::string> seen;std::vector<Json> items;};
        std::map<std::string,GameBucket> buckets;
        // A complete index also identifies games with zero captures.
        for(const auto& gid:wanted_ids)buckets.try_emplace(gid);
        for(const auto& gid:custom_ids)buckets.try_emplace(gid);
        if(!context.alive())index_partial=true;
        auto push_bucket=[&](const std::string& target_gid,Json item){
            auto mid=item.value("id",std::string{});
            if(target_gid.empty()||mid.empty())return;
            auto& b=buckets[target_gid];
            if(!b.seen.insert(mid).second)return;
            b.add(media_item_is_video(item));
            b.items.push_back(std::move(item));
        };
        for(auto& mem:all_memories){
            auto gid=text(mem,"gameId",9);
            if(gid.empty())continue;
            if(auto cm=custom_capture_map.find(gid);cm!=custom_capture_map.end()){
                // Mirror linked captures under every custom game referencing this title ID.
                for(const auto& cid:cm->second){
                    Json copy=mem;copy["gameId"]=cid;
                    push_bucket(cid,std::move(copy));
                }
            }
            push_bucket(gid,std::move(mem));
        }
        Json index_obj=Json::object();
        constexpr std::size_t max_bytes=1800*1024;
        std::size_t est_bytes=128;
        unsigned total_items=0;
        for(auto& [gid,b]:buckets){
            std::sort(b.items.begin(),b.items.end(),[](const Json& a,const Json& c){
                auto ad=a.value("date",""),cd=c.value("date","");
                return ad==cd?a.value("id","")>c.value("id",""):ad>cd;
            });
            Json slice=Json::array();
            const std::size_t keep=std::min<std::size_t>(b.items.size(),36);
            for(std::size_t i=0;i<keep;i++){
                const std::size_t sz=b.items[i].dump().size()+2;
                if(est_bytes+sz>max_bytes)break;
                est_bytes+=sz;
                slice.push_back(std::move(b.items[i]));
            }
            const bool more=slice.size()<b.total;
            total_items+=b.total;
            index_obj[gid]={{"total",b.total},{"photos",b.photos},{"videos",b.videos},{"memories",std::move(slice)},{"mediaMore",more},{"mediaCursor",more?("p:"+std::to_string(slice.size())):""},{"countsComplete",!index_partial}};
        }
        Json resp={
            {"mode","live"},{"games",Json::array()},{"trophies",Json::array()},{"memories",Json::array()},
            {"indexed",true},{"partial",index_partial},{"allProfiles",all_profiles},{"customRev",custom_rev},
            {"mediaIndex",std::move(index_obj)},
            {"diagnostics",Json::array({std::string("MEDIA_INDEX:")+(index_partial?"PARTIAL:":"OK:")+std::to_string(buckets.size())+":"+std::to_string(total_items)})}
        };
        return resp.dump();
    }
    bool demand=!page.game.empty();
    if(demand&&identifier(page.game,"CUST",9)){
#ifdef TROFY_DISK_HELPER
        if(same_profile(profile)&&(page.kind=="game"||page.kind=="media"||page.kind.substr(0,7)=="trophy:")){
            Context ctx{cancel,Clock::now()+std::chrono::milliseconds(budget_ms)};
            auto custom_store=Json::parse(load_custom_games_json(),nullptr,false);
            if(custom_store.is_object()&&custom_store.contains("games")&&custom_store["games"].is_array()){
                for(const auto& item:custom_store["games"]){
                    if(!item.is_object()||text(item,"id",9)!=page.game)continue;
                    auto npwr=text(item,"linked_npwr",12);if(npwr.empty())npwr=text(item,"trophyNpwrId",12);
                    if(!identifier(npwr,"NPWR",12))npwr.clear();
                    auto cplat=text(item,"platform",4);if(cplat!="PS4"&&cplat!="PS5")cplat="PS5";
                    auto ctitle=text(item,"title",120);if(ctitle.empty())ctitle=page.game;
                    auto linked_cap=resolve_custom_capture_link(item);
                    const bool is_real_cap=identifier(linked_cap,"PPSA",9)||identifier(linked_cap,"CUSA",9);
                    const bool is_qk_cap=linked_cap.starts_with("_QkVidEdt/")&&safe_media_segment(linked_cap.substr(10));
                    if(page.kind=="game"){
                        if(npwr.empty())break;
                        auto summary=read_any_trophy_set(roots,npwr,cplat,ctx,page.game,true);
                        if(!summary.valid||summary.total==0){
                            auto fallback=load_portable_trophies_as_summary(npwr,page.game,true);
                            if(!fallback.valid||fallback.total==0)fallback=load_portable_trophies_as_summary(page.game,page.game,true);
                            if(fallback.valid)summary=std::move(fallback);
                        }
                        if(!summary.valid)break;
                        const std::int64_t mins=item.contains("minutes")&&item["minutes"].is_number_integer()?item["minutes"].get<std::int64_t>():0;
                        Json game={
                            {"detailLoaded",true},{"id",page.game},{"title",ctitle},{"platform",cplat},
                            {"minutes",mins},{"timeKnown",mins>0},{"earned",summary.earned},{"total",summary.total},
                            {"trophiesKnown",summary.total>0&&summary.unknown==0},{"unknownTrophies",summary.unknown},
                            {"hiddenCount",summary.hidden_count},{"platinum",summary.platinum},
                            {"trophyCounts",{{"platinum",summary.plat_earned},{"gold",summary.gold_earned},{"silver",summary.silver_earned},{"bronze",summary.bronze_earned}}},
                            {"lastPlayed",text(item,"lastPlayed",40)},{"genre",text(item,"genre",60)},
                            {"description",text(item,"description",400)},{"historical",false},{"custom",true},
                            {"hasTrophies",summary.total>0},{"trophyBinding",npwr},
                            {"linkedCaptureTitleId",linked_cap}
                        };
                        Json resp={{"mode","live"},{"games",Json::array({std::move(game)})},{"trophies",std::move(summary.trophies)},{"memories",Json::array()},{"partial",summary.unknown>0},{"diagnostics",Json::array({"CUSTOM:TROPHY_OK"})}};
                        auto out=resp.dump();
                        if(out.size()<=reader_max_bytes)return out;
                        break;
                    }
                    // media or trophy:<id> demand query for custom game
                    Json resp={{"mode","live"},{"games",Json::array()},{"trophies",Json::array()},{"memories",Json::array()},{"partial",false},{"diagnostics",Json::array()}};
                    if(!roots.media.empty()&&(is_real_cap||is_qk_cap||!ctitle.empty())){
                        const std::string target_id=is_real_cap?linked_cap:page.game;
                        Json gobj={{"id",target_id},{"title",ctitle}};
                        if(is_qk_cap)gobj["linkedCaptureTitleId"]=linked_cap;
                        resp["games"].push_back(std::move(gobj));
                        std::map<std::string,std::string> binds;
                        if(is_real_cap&&!npwr.empty()){
                            binds[target_id]=npwr;
                            if(page.kind.substr(0,7)=="trophy:"){
                                auto sum=read_any_trophy_set(roots,npwr,cplat,ctx,target_id,true);
                                if(sum.valid)resp["trophies"]=std::move(sum.trophies);
                            }
                        }
                        collect_captures(roots,profile,ctx,resp,binds,page.cursor,
                            page.kind=="media"?"":target_id+"-"+page.kind.substr(7),
                            page.kind=="media"?36u:12u,8192,800);
                        for(auto& mem:resp["memories"]){
                            mem["gameId"]=page.game;
                            if(mem.contains("trophyIds")&&mem["trophyIds"].is_array()){
                                for(auto& tid:mem["trophyIds"]){
                                    if(tid.is_string()){
                                        auto s=tid.get<std::string>();
                                        if(s.size()==14&&s[9]=='-')tid=page.game+s.substr(9);
                                    }
                                }
                            }
                        }
                    }
                    if(page.kind=="media"&&page.cursor.empty()){
                        const auto prior=resp["memories"].size();
                        collect_custom_gallery(roots,page.game,ctx,resp["memories"],256);
                        // Deduplicate by capture id and sort newest-first to match Play Hub Web 1-to-1.
                        std::set<std::string> dedup;
                        Json unique=Json::array();
                        for(auto& mem:resp["memories"]){
                            auto mid=mem.value("id",std::string{});
                            if(mid.empty()||!dedup.insert(mid).second)continue;
                            unique.push_back(std::move(mem));
                        }
                        resp["memories"]=std::move(unique);
                        if(ctx.alive()&&resp.value("mediaCountsComplete",prior==0)){
                            const auto added=resp["memories"].size()-prior;
                            resp["mediaPhotos"]=resp.value("mediaPhotos",0u)+added;
                            resp["mediaTotal"]=resp.value("mediaTotal",0u)+added;
                            if(!resp.contains("mediaVideos"))resp["mediaVideos"]=0;
                            resp["mediaCountsComplete"]=true;
                        }else resp["mediaCountsComplete"]=false;
                        std::sort(resp["memories"].begin(),resp["memories"].end(),[](const Json& a,const Json& b){
                            auto ad=a.value("date",""),bd=b.value("date","");
                            return ad==bd?a.value("id","")>b.value("id",""):ad>bd;
                        });
                    }
                    resp["games"]=Json::array();
                    resp["trophies"]=Json::array();
                    resp["diagnostics"].push_back("CUSTOM:MEDIA_OK");
                    auto out=resp.dump();
                    if(out.size()<=reader_max_bytes)return out;
                    break;
                }
            }
        }
#endif
        return "{\"mode\":\"live\",\"games\":[],\"trophies\":[],\"memories\":[],\"partial\":false,\"diagnostics\":[\"CUSTOM:VIEW_ONLY\"]}";
    }
    if(demand&&(!identifier(page.game,"PPSA",9)&&!identifier(page.game,"CUSA",9)))return "{}";
    if(page.cursor.size()>100||page.cursor.find("..")!=std::string::npos)return "{}";
    Context context{cancel,Clock::now()+std::chrono::milliseconds(budget_ms)};
    Json result={{"mode","live"},{"games",Json::array()},{"trophies",Json::array()},{"memories",Json::array()},{"partial",false}};
    if(!same_profile(profile))return "{}";
    Json cached;
    if(!roots.cache.empty()){
        File cache(roots.cache+"/index.json",4*1024*1024);
        cached=parse(cache.read(0,cache.fd<0?0:cache.original.st_size,context),4*1024*1024);
        if(!valid_catalog(cached)||!cached.contains("cacheProfile")||cached["cacheProfile"]!=profile)cached=Json();
    }
    std::map<std::string,Json> previous_games;
    if(cached.is_object()&&cached.contains("games")&&cached["games"].is_array())for(const auto& g:cached["games"])
        if(g.is_object()&&g.contains("id")&&g["id"].is_string()&&catalog_title(g["id"].get<std::string>()))previous_games[g["id"].get<std::string>()]=g;
    sqlite3_hard_heap_limit64(8*1024*1024);
    bool activity_partial=false;
    std::string activity_diagnostic;
    File activity_file(roots.activity,256*1024*1024);auto activity_revision=revision(activity_file);
    Json times=Json::object(),session_cache;
    bool reuse_activity=!demand&&cached.is_object()&&activity_revision!="absent"&&text(cached,"_activityRevision",200)==activity_revision&&cached.contains("_activity")&&cached["_activity"].is_object();
    if(reuse_activity){times=cached["_activity"];activity_diagnostic="DB:UNCHANGED";}
    else if(!demand)times=activity(roots.activity,profile,context,activity_partial,activity_diagnostic,cached,session_cache);
    result["partial"]=activity_partial;result["activityComplete"]=!activity_partial;
    if(!demand&&(!activity_partial||!times.empty())){result["_activity"]=times;result["_activityRevision"]=activity_partial?"":activity_revision;if(session_cache.is_object())result["_sessions"]=session_cache;else if(cached.is_object()&&cached.contains("_sessions"))result["_sessions"]=cached["_sessions"];}
    result["diagnostics"]=Json::array({activity_diagnostic});
    for(auto entry:{std::make_pair("STATE",roots.states),std::make_pair("CONF",roots.definitions)}){
        int fd=checked_open(entry.second,O_RDONLY|O_DIRECTORY);int error=fd<0?errno:0;
        if(fd>=0)close(fd);
        result["diagnostics"].push_back(std::string(entry.first)+(error?":OPEN:"+std::to_string(error):":OK"));
    }
    std::set<std::string> titles;
    for(auto i=times.begin();i!=times.end();++i)titles.insert(i.key());
    if(demand)titles.insert(page.game);
    else for(const auto& g:previous_games)titles.insert(g.first);
    // Enumerate just appmeta's direct title entries, never scan disks recursively.
    int dirfd=demand?-1:checked_open(roots.metadata,O_RDONLY|O_DIRECTORY);int metadata_error=dirfd<0?errno:0;
    DIR* dir=dirfd>=0?fdopendir(dirfd):nullptr;
    result["diagnostics"].push_back(metadata_error?"META:OPEN:"+std::to_string(metadata_error):dir?"META:OK":"META:ENUM:"+std::to_string(errno));
    if(!dir&&dirfd>=0)close(dirfd);
    bool index_complete=dir!=nullptr&&!activity_partial;
    if(dir){unsigned scanned=0;while(context.alive()){auto e=readdir(dir);if(!e)break;if(++scanned>2048){result["partial"]=true;index_complete=false;break;}
        std::string id=e->d_name;if(identifier(id,"PPSA",9)||identifier(id,"CUSA",9))titles.insert(id);}closedir(dir);}
    unsigned accepted=0,complete_details=0;size_t snapshot_bytes=0;
    std::map<std::string,std::string> game_bindings;
    std::set<std::string> real_npwrs;
#ifdef TROFY_DISK_HELPER
    Json playtime_overrides=Json::object();
    if(!demand){
        auto raw_po=Json::parse(load_playtime_overrides_json(),nullptr,false);
        if(raw_po.is_object()&&raw_po.contains("overrides")&&raw_po["overrides"].is_object())playtime_overrides=raw_po["overrides"];
    }
#endif
    auto last_played=[&](const std::string& id){
        if(times.contains(id)){auto s=text(times[id],"lastPlayed",40);if(!s.empty())return s;}
        if(previous_games.contains(id)){auto s=text(previous_games[id],"lastPlayed",40);if(s!="Indisponível")return s;}
        return std::string{};
    };
    std::vector<std::string> ordered(titles.begin(),titles.end());
    std::stable_sort(ordered.begin(),ordered.end(),[&](const auto& a,const auto& b){return last_played(a)>last_played(b);});
    for(const auto& title:ordered){
        if(!same_profile(profile)){cancel=true;return "{}";}
        if(!context.alive()||accepted>=1024){result["partial"]=true;break;}
        auto base=roots.metadata+"/"+title;File param(base+"/param.json",65536);
        if((title=="PPSA09111"||title=="PPSA99873"||title=="PLHB00001"))continue;
        auto config=parse(param.read(0,param.fd>=0?param.original.st_size:0,context));
        bool installed=text(config,"titleId",9)==title;
        if(!installed&&!times.contains(title)&&!previous_games.contains(title))continue;
        auto local=config.find("localizedParameters");std::string name;
        if(local!=config.end()&&local->is_object()){
            for(auto language:context.languages){auto item=local->find(language);if(item!=local->end()){name=text(*item,"titleName");if(!name.empty())break;}}
            if(name.empty()){auto def=text(*local,"defaultLanguage",15);auto item=local->find(def);if(item!=local->end())name=text(*item,"titleName");}
        }
        auto npwr=binding(base+"/trophy2/npbind.dat",context);if(npwr.empty())npwr=binding(base+"/uds/npbind.dat",context);
        if(npwr.empty()&&previous_games.contains(title)){
            auto previous=text(previous_games[title],"trophyBinding",12);
            if(identifier(previous,"NPWR",12))npwr=previous;
        }
        if(npwr.empty())npwr=binding_from_captures(roots,title,profile,context);
        if(name.empty()&&previous_games.contains(title)){
            auto prev_name=text(previous_games[title],"title");
            if(!prev_name.empty()&&prev_name!=title)name=prev_name;
        }
        // Homebrew convention used by the current loader ecosystem. These
        // reserved local title IDs do not represent retail game playtime.
        if(title.compare(0,6,"PPSA99")==0&&npwr.empty())continue;
        bool observed=times.contains(title)||installed||previous_games.contains(title);File state(roots.states+"/"+npwr+"/TRPTITLE.DAT",2*1024*1024);
        if(npwr.empty()||state.fd<0){if(!observed)continue;}
        Json trophies=Json::array();unsigned earned=0,total=0,unknown=0;
        // Small libraries retain complete counters without a second query.
        // Large catalogs prepare just the first visible group of definitions.
        bool detail_loaded=demand||accepted<1;
        bool detail_candidate=false;
        File definition(roots.definitions+"/"+npwr+"/TROPHY.UCP",64*1024*1024);
        auto source_revision=revision(param)+"/"+npwr+"/"+revision(state)+"/"+revision(definition);
        bool has_cached_revision=previous_games.contains(title)&&text(previous_games[title],"sourceRevision",250)==source_revision;
        bool reused_detail=has_cached_revision&&previous_games[title].value("detailLoaded",false);
        bool reused_summary=!reused_detail&&!detail_loaded&&has_cached_revision
            &&(previous_games[title].value("trophiesKnown",false)||previous_games[title].value("total",0u)>0);
        bool reused=reused_detail||reused_summary;
        if(reused){
            const auto& previous=previous_games[title];earned=previous.value("earned",0u);total=previous.value("total",0u);unknown=previous.value("unknownTrophies",0u);
            if(reused_detail){
                detail_loaded=true;
                if(cached.contains("trophies")&&cached["trophies"].is_array())for(const auto& t:cached["trophies"])if(t.is_object()&&text(t,"gameId",9)==title)trophies.push_back(t);
            }
            observed=true;
            game_bindings[title]=npwr;
        }
        std::vector<State> states;
        if(!reused&&!npwr.empty()&&state.fd>=0){
            auto bytes=state.read(0,state.original.st_size,context);
            if(!bytes.empty()&&bytes==state.read(0,state.original.st_size,context)&&decode_state(bytes,states)){
                total=states.size();for(const auto& item:states){earned+=item.earned==1;unknown+=item.earned==-1;}
                observed=true;
                // A completed set is a candidate. Only the validated grade below confirms a platinum.
                if(!detail_loaded&&earned==total&&complete_details<2){
                    ++complete_details;detail_loaded=true;detail_candidate=true;
                }
            }else states.clear();
        }
        if(!reused&&!npwr.empty()&&state.fd>=0&&detail_loaded){
            Json conf,metadata;File ucp(roots.definitions+"/"+npwr+"/TROPHY.UCP",64*1024*1024);
            std::map<std::string,Entry> icon_entries;
            bool valid=!states.empty()&&package(ucp,context,conf,metadata,icon_entries);
            auto schema=text(conf,"schemaVersion",5);
            valid=valid&&(schema=="0.90"||schema=="1.00")&&text(metadata,"schemaVersion",5)=="0.90"&&text(conf,"trophyNpCommId",12)==npwr
                &&conf.contains("platform")&&conf["platform"]==Json::array({"PS5"});
            for(auto key:{"trophyNpCommId","trophySetVersion","trophyDefinitionRevision"}){
                auto a=conf.find(key),b=metadata.find(key);valid=valid&&a!=conf.end()&&b!=metadata.end()&&*a==*b;}
            auto definitions=conf.find("trophies"),meta=metadata.find("metadata");
            Json names=Json::object();
            if(valid&&meta!=metadata.end()&&meta->is_object()){
                auto list=meta->find("trophyMetadata");valid=list!=meta->end()&&list->is_array()&&list->size()==states.size();
                if(valid)for(const auto& item:*list){auto id=text(item,"id",4);if(id.empty()||names.contains(id)){valid=false;break;}names[id]=item;}
            }else valid=false;
            valid=valid&&definitions!=conf.end()&&definitions->is_array()&&definitions->size()==states.size();
            if(valid){std::set<unsigned> ids;
                for(const auto& definition:*definitions){auto id=text(definition,"id",4),grade=text(definition,"grade",1);
                    if(id.size()!=4||id.find_first_not_of("0123456789")!=std::string::npos||!names.contains(id)){valid=false;break;}
                    unsigned index=static_cast<unsigned>(strtoul(id.c_str(),nullptr,10));
                    if(index>=states.size()||!ids.insert(index).second||grade.size()!=1||std::string("BSGP").find(grade)==std::string::npos){valid=false;break;}
                    auto label=text(names[id],"name");if(label.empty()){valid=false;break;}
                    auto status=states[index].earned;
                    const bool hidden=definition.is_object()&&definition.contains("hidden")&&definition["hidden"].is_boolean()&&definition["hidden"].get<bool>();
                    const char* tier=grade=="P"?"platinum":grade=="G"?"gold":grade=="S"?"silver":"bronze";
                    Json t={{"id",title+"-"+id},{"gameId",title},{"title",label},{"description",text(names[id],"detail",1000)},
                            {"tier",tier},{"earned",status==1},{"stateKnown",status!=-1},{"hidden",hidden}};
                    if(status==1&&!states[index].earned_at.empty())t["earnedAt"]=states[index].earned_at;
                    trophies.push_back(std::move(t));
                }
            }
            if(valid){
                total=states.size();if(unknown)result["partial"]=true;
                game_bindings[title]=npwr;
                if(name.empty()){
                    auto recovered=ucp_title_name(metadata);
                    if(!recovered.empty())name=recovered;
                }
            }else{
                trophies=Json::array();result["partial"]=true;
                detail_loaded=false;
                if(!detail_candidate)earned=total=unknown=0;
            }
            observed=true;
        }
        if(name.empty()&&!npwr.empty()&&context.alive()){
            Json conf,metadata;File ucp(roots.definitions+"/"+npwr+"/TROPHY.UCP",64*1024*1024);
            std::map<std::string,Entry> icon_entries;
            if(package(ucp,context,conf,metadata,icon_entries)&&text(conf,"trophyNpCommId",12)==npwr
               &&text(metadata,"trophyNpCommId",12)==npwr){
                auto recovered=ucp_title_name(metadata);
                if(!recovered.empty())name=recovered;
            }
        }
        if(!observed&&!demand)continue;if(name.empty())name=title;
        if(!npwr.empty())real_npwrs.insert(npwr);
        const double sys_minutes=times.contains(title)?times[title]["seconds"].get<double>()/60:0;
        const bool sys_time_known=times.contains(title)&&times[title]["sessions"].get<int>()>0;
        double display_minutes=sys_minutes;
        bool display_time_known=sys_time_known;
        bool playtime_overridden=false;
#ifdef TROFY_DISK_HELPER
        if(!demand&&playtime_overrides.contains(title)&&playtime_overrides[title].is_object()){
            const auto& ov=playtime_overrides[title];
            if(ov.contains("minutes")&&ov["minutes"].is_number_integer()){
                const auto ov_min=ov["minutes"].get<std::int64_t>();
                if(ov_min>=0&&ov_min<=6000000){
                    display_minutes=static_cast<double>(ov_min);
                    display_time_known=true;
                    playtime_overridden=true;
                }
            }
        }
#endif
        Json game={{"detailLoaded",detail_loaded},{"id",title},{"title",name},{"platform",title.substr(0,4)=="CUSA"?"PS4":"PS5"},
                   {"minutes",display_minutes},{"systemMinutes",sys_minutes},{"playtimeOverridden",playtime_overridden},
                   {"timeKnown",display_time_known},
                   {"earned",earned},{"total",total},{"trophiesKnown",total>0&&unknown==0},{"unknownTrophies",unknown},
                   {"lastPlayed",times.contains(title)&&!times[title]["lastPlayed"].get<std::string>().empty()?times[title]["lastPlayed"]:Json("Indisponível")},
                   {"genre",""},{"description",installed&&!times.contains(title)?"Instalado, sem sessão registrada.":"Dados locais do perfil. Horas baseadas nas sessões registradas."},
                   {"historical",!installed},{"trophyBinding",npwr},{"sourceRevision",source_revision}};
        if(!game["timeKnown"].get<bool>()||!total)result["partial"]=true;
        if(result["trophies"].size()+trophies.size()>4096){result["partial"]=true;break;}
        size_t encoded=game.dump().size()+trophies.dump().size();
        if(snapshot_bytes+encoded>2*1024*1024-8192){result["partial"]=true;break;}
        snapshot_bytes+=encoded;
        result["games"].push_back(game);for(auto& t:trophies)result["trophies"].push_back(t);accepted++;
    }
#ifdef TROFY_DISK_HELPER
    if(!demand){
        auto custom_store=Json::parse(load_custom_games_json(),nullptr,false);
        if(custom_store.is_object()&&custom_store.contains("games")&&custom_store["games"].is_array()){
            unsigned custom_added=0;
            for(const auto& item:custom_store["games"]){
                if(!item.is_object()||accepted>=1024)break;
                auto cid=text(item,"id",9);
                if(!identifier(cid,"CUST",9))continue;
                auto ctitle=text(item,"title",120);
                if(ctitle.empty())ctitle=cid;
                auto cplat=text(item,"platform",4);
                if(cplat!="PS4"&&cplat!="PS5")cplat="PS5";
                auto clast=text(item,"lastPlayed",40);
                auto cgenre=text(item,"genre",60);
                auto cdesc=text(item,"description",400);
                auto cbg=text(item,"backgroundFile",80);
                auto ccov=text(item,"coverFile",80);
                auto npwr=text(item,"linked_npwr",12);
                if(npwr.empty())npwr=text(item,"trophyNpwrId",12);
                if(!identifier(npwr,"NPWR",12))npwr.clear();
                auto linked_cap=resolve_custom_capture_link(item);
                std::int64_t cmins=0;
                if(item.contains("minutes")&&item["minutes"].is_number_integer()){
                    const auto raw_m=item["minutes"].get<std::int64_t>();
                    if(raw_m>=0&&raw_m<=6000000)cmins=raw_m;
                }
                unsigned corder=item.contains("order")&&item["order"].is_number_integer()
                    ?static_cast<unsigned>(std::max<std::int64_t>(0,item["order"].get<std::int64_t>())):custom_added;
                unsigned c_earned=0,c_total=0,c_unknown=0,c_hidden=0;
                unsigned c_plat=0,c_gold=0,c_silver=0,c_bronze=0;
                bool c_trophies_known=false,c_has_trophies=false,c_dup=false,c_detail=true,c_platinum=false;
                Json c_trophies=Json::array();
                if(!npwr.empty()&&context.alive()){
                    c_dup=real_npwrs.contains(npwr);
                    auto summary=read_any_trophy_set(roots,npwr,cplat,context,cid,true);
                    if(!summary.valid||summary.total==0){
                        auto fallback=load_portable_trophies_as_summary(npwr,cid,true);
                        if(!fallback.valid||fallback.total==0)fallback=load_portable_trophies_as_summary(cid,cid,true);
                        if(fallback.valid)summary=std::move(fallback);
                    }
                    if(summary.valid&&summary.total>0){
                        c_earned=summary.earned;
                        c_total=summary.total;
                        c_unknown=summary.unknown;
                        c_hidden=summary.hidden_count;
                        c_platinum=summary.platinum;
                        c_plat=summary.plat_earned;
                        c_gold=summary.gold_earned;
                        c_silver=summary.silver_earned;
                        c_bronze=summary.bronze_earned;
                        c_trophies_known=summary.unknown==0;
                        c_has_trophies=true;
                        if(summary.trophies.size()<=4096&&result["trophies"].size()+summary.trophies.size()<=4096){
                            c_trophies=std::move(summary.trophies);
                        }else{
                            c_detail=false;
                        }
                    }
                }
                Json cg={
                    {"detailLoaded",c_detail},{"id",cid},{"title",ctitle},{"platform",cplat},
                    {"minutes",cmins},{"timeKnown",cmins>0},{"earned",c_earned},{"total",c_total},
                    {"trophiesKnown",c_trophies_known},{"unknownTrophies",c_unknown},
                    {"hiddenCount",c_hidden},{"platinum",c_platinum},
                    {"trophyCounts",{{"platinum",c_plat},{"gold",c_gold},{"silver",c_silver},{"bronze",c_bronze}}},
                    {"lastPlayed",clast.empty()?Json("Indisponível"):Json(clast)},
                    {"genre",cgenre},
                    {"description",cdesc},
                    {"historical",false},{"custom",true},{"order",corder},
                    {"hasBackground",!cbg.empty()&&valid_custom_image_name(cbg)},
                    {"hasTrophies",c_has_trophies},{"trophyDuplicate",c_dup},
                    {"trophyBinding",c_has_trophies?npwr:std::string{}},
                    {"linkedCaptureTitleId",linked_cap},
                    {"sourceRevision","custom:"+ccov+":"+cbg+":"+npwr+":"+linked_cap+":"+std::to_string(cmins)+":"+std::to_string(c_earned)}
                };
                if(!npwr.empty()&&!c_dup&&c_has_trophies)game_bindings[cid]=npwr;
                size_t encoded=cg.dump().size()+(c_trophies.empty()?0:c_trophies.dump().size());
                if(snapshot_bytes+encoded>2*1024*1024-8192){
                    if(!c_trophies.empty()){
                        c_trophies=Json::array();
                        cg["detailLoaded"]=false;
                        encoded=cg.dump().size();
                    }
                    if(snapshot_bytes+encoded>2*1024*1024-8192){result["partial"]=true;break;}
                }
                snapshot_bytes+=encoded;
                result["games"].push_back(std::move(cg));
                for(auto& t:c_trophies)result["trophies"].push_back(std::move(t));
                accepted++;custom_added++;
            }
            if(custom_added)result["diagnostics"].push_back("CUSTOM:OK:"+std::to_string(custom_added));
        }
        // Zero-duplicate native game recovery from portable_catalog_snapshot.json
        auto portable_store=Json::parse(load_portable_catalog_json(),nullptr,false);
        if(portable_store.is_object()&&portable_store.contains("games")&&portable_store["games"].is_array()){
            std::set<std::string> present_ids;
            for(const auto& existing:result["games"])present_ids.insert(text(existing,"id",9));
            unsigned portable_added=0;
            for(const auto& pg:portable_store["games"]){
                if(!pg.is_object()||accepted>=1024)break;
                auto tid=text(pg,"originalTitleId",9);
                if((!identifier(tid,"PPSA",9)&&!identifier(tid,"CUSA",9))||present_ids.contains(tid))continue;
                if(tid=="PPSA09111"||tid=="PPSA99873"||tid=="PLHB00001")continue;
                present_ids.insert(tid);
                auto ptitle=text(pg,"title",120);if(ptitle.empty())ptitle=tid;
                auto pplat=text(pg,"platform",4);if(pplat!="PS4"&&pplat!="PS5")pplat=tid.starts_with("CUSA")?"PS4":"PS5";
                auto pnpwr=text(pg,"npCommId",12);if(!identifier(pnpwr,"NPWR",12))pnpwr.clear();
                auto plast=text(pg,"lastPlayed",40);
                std::int64_t pmins=0;
                if(pg.contains("minutes")&&pg["minutes"].is_number_integer()){
                    const auto m=pg["minutes"].get<std::int64_t>();
                    if(m>=0&&m<=6000000)pmins=m;
                }
                if(playtime_overrides.contains(tid)&&playtime_overrides[tid].is_object()&&playtime_overrides[tid].contains("minutes")&&playtime_overrides[tid]["minutes"].is_number_integer()){
                    const auto ov=playtime_overrides[tid]["minutes"].get<std::int64_t>();
                    if(ov>=0&&ov<=6000000)pmins=ov;
                }
                unsigned pearned=0,ptotal=0,punknown=0,phidden=0,pplat_c=0,pgold_c=0,psilver_c=0,pbronze_c=0;
                bool pplatinum=false,pknown=false;
                if(pg.contains("trophySummary")&&pg["trophySummary"].is_object()){
                    const auto& ts=pg["trophySummary"];
                    pearned=ts.value("earned",0u);
                    ptotal=ts.value("total",0u);
                    punknown=ts.value("unknownTrophies",0u);
                    phidden=ts.value("hiddenCount",0u);
                    pplat_c=ts.value("platinum",0u);
                    pgold_c=ts.value("gold",0u);
                    psilver_c=ts.value("silver",0u);
                    pbronze_c=ts.value("bronze",0u);
                    pplatinum=ts.value("platinumEarned",pplat_c>0);
                    pknown=ts.value("trophiesKnown",ptotal>0&&punknown==0);
                }
                Json rec={
                    {"detailLoaded",false},{"id",tid},{"title",ptitle},{"platform",pplat},
                    {"minutes",pmins},{"timeKnown",pmins>0},{"earned",pearned},{"total",ptotal},
                    {"trophiesKnown",pknown},{"unknownTrophies",punknown},{"hiddenCount",phidden},
                    {"platinum",pplatinum},
                    {"trophyCounts",{{"platinum",pplat_c},{"gold",pgold_c},{"silver",psilver_c},{"bronze",pbronze_c}}},
                    {"lastPlayed",plast.empty()?Json("Indisponível"):Json(plast)},
                    {"genre",text(pg,"genre",60)},{"description",text(pg,"description",400)},
                    {"historical",true},{"portableSnapshot",true},
                    {"hasTrophies",ptotal>0},{"trophyBinding",pnpwr},
                    {"sourceRevision","portable:"+tid+":"+std::to_string(pmins)+":"+std::to_string(pearned)}
                };
                if(!pnpwr.empty())game_bindings[tid]=pnpwr;
                size_t encoded=rec.dump().size();
                if(snapshot_bytes+encoded>2*1024*1024-8192){result["partial"]=true;break;}
                snapshot_bytes+=encoded;
                result["games"].push_back(std::move(rec));
                accepted++;portable_added++;
            }
            if(portable_added)result["diagnostics"].push_back("PORTABLE:OK:"+std::to_string(portable_added));
        }
    }
    if(demand&&result["trophies"].empty()){
        // Lazy-load portable trophy snapshot when live trophy DB is absent for a recovered native game.
        auto portable_store=Json::parse(load_portable_catalog_json(),nullptr,false);
        std::string tkey=page.game;
        if(portable_store.is_object()&&portable_store.contains("games")&&portable_store["games"].is_array()){
            for(const auto& pg:portable_store["games"]){
                if(!pg.is_object()||text(pg,"originalTitleId",9)!=page.game)continue;
                auto tf=text(pg,"trophyFile",80);
                if(tf.starts_with("portable_trophies/")&&tf.ends_with(".json")){
                    tkey=tf.substr(18,tf.size()-23);
                }else{
                    auto pnpwr=text(pg,"npCommId",12);
                    if(identifier(pnpwr,"NPWR",12))tkey=pnpwr;
                }
                break;
            }
        }
        auto fallback=load_portable_trophies_as_summary(tkey,page.game,true);
        if(!fallback.valid||fallback.total==0)fallback=load_portable_trophies_as_summary(page.game,page.game,true);
        if(fallback.valid){
            for(auto& t:fallback.trophies)result["trophies"].push_back(std::move(t));
            for(auto& g:result["games"]){
                if(text(g,"id",9)==page.game){
                    g["detailLoaded"]=true;
                    g["earned"]=fallback.earned;
                    g["total"]=fallback.total;
                    g["platinum"]=fallback.platinum;
                    g["trophiesKnown"]=fallback.total>0;
                    g["trophyCounts"]={{"platinum",fallback.plat_earned},{"gold",fallback.gold_earned},{"silver",fallback.silver_earned},{"bronze",fallback.bronze_earned}};
                }
            }
        }
    }
#endif
    std::sort(result["games"].begin(),result["games"].end(),[](const Json& a,const Json& b){
        auto ad=a["lastPlayed"].get<std::string>(),bd=b["lastPlayed"].get<std::string>();
        if(ad=="Indisponível")ad.clear();if(bd=="Indisponível")bd.clear();
        if(ad!=bd)return ad>bd;
        const bool ac=a.value("custom",false),bc=b.value("custom",false);
        if(ac&&bc){
            const auto ao=a.value("order",0u),bo=b.value("order",0u);
            if(ao!=bo)return ao<bo;
        }
        return a["id"].get<std::string>()<b["id"].get<std::string>();});
    if(demand&&(page.kind=="media"||page.kind.substr(0,7)=="trophy:")){
        // Historical games may have captures but no installed appmeta or
        // loaded trophy details. Scope the scan to the validated request ID.
        const bool media_only=page.kind=="media"&&result["games"].empty();
        if(media_only)result["games"].push_back({{"id",page.game},{"title",page.game}});
        collect_captures(roots,profile,context,result,game_bindings,page.cursor,
            page.kind=="media"?"":page.game+"-"+page.kind.substr(7));
        if(media_only)result["games"].clear();
    }
    result["detailsDeferred"]=!demand&&std::any_of(result["games"].begin(),result["games"].end(),[](const Json& game){return !game.value("detailLoaded",false);});
    result["indexComplete"]=!demand&&index_complete&&context.alive()&&accepted<1024;
    while(snapshot_bytes+result["memories"].dump().size()>2*1024*1024-8192&&!result["memories"].empty()){
        result["memories"].erase(result["memories"].end()-1);result["partial"]=true;
    }
    snapshot_bytes+=result["memories"].dump().size();
    result["diagnostics"].push_back("ART:ON_DEMAND");
    if(result["games"].empty())result["mode"]="unavailable";
    if(!context.alive())result["partial"]=true;
    result["diagnostics"].push_back("RESULT:"+std::to_string(accepted)+(context.alive()?":DONE":":DEADLINE"));
    if(result.dump().size()>reader_max_bytes){
        result["trophies"]=Json::array();for(auto& game:result["games"])game["detailLoaded"]=false;
        result["partial"]=true;result["diagnostics"].push_back("DETAILS:DEFERRED_FOR_BUDGET");
    }
    if(result.dump().size()>reader_max_bytes){
        // Keep the prior accounting base instead of saving totals without the
        // matching deduplication keys. A later query can safely replay the delta.
        result.erase("_activity");result.erase("_activityRevision");result.erase("_sessions");
        result["partial"]=true;result["diagnostics"].push_back("CACHE:HISTORY_LIMIT");
    }
#ifdef TROFY_READER_PAYLOAD
    result["diagnostics"].insert(result["diagnostics"].begin(),"SOURCE:LOCAL_READER");
#endif
    return same_profile(profile)?result.dump():"{}";
}
#ifndef TROFY_READER_PAYLOAD
namespace {std::atomic<bool> canceled{false},ready{false};std::mutex mutex;std::string completed;
pthread_t worker{};bool started=false;unsigned selected=0;
void* work(void*){char profile[9];snprintf(profile,sizeof(profile),"%08x",selected);
    Roots roots{"/system_data/priv/appmeta",std::string("/user/home/")+profile+"/trophy2/nobackup/data",
                "/user/trophy2/nobackup/conf","/system_data/priv/system_logger2/nobackup/database/sl2_log.db","/user/appmeta","/user/av_contents",std::string("/data/playhub/")+profile};
    std::string data;
#if !defined(TROFY_READER_TEST) && defined(TROFY_LOCAL_READER)
    // Use one consistent source. A nonempty sandbox-visible subset must not
    // suppress the foreground reader and masquerade as the whole collection.
    // A manual refresh of a loaded session already has its avatar and index.
    const bool initial=cached_catalog(selected).empty();
    data=read_through_loader(selected,canceled,3500,{"",initial?"startup":"",""});
#else
    data=collect(roots,selected,canceled,3500);
#endif
#if !defined(TROFY_READER_TEST)
    if(!canceled.load()&&same_profile(selected))data=update_catalog(selected,data);
#endif
    {std::lock_guard<std::mutex> lock(mutex);completed=std::move(data);}ready=true;return nullptr;}
}
void start_collection(unsigned profile){if(started)return;selected=profile;ready=false;canceled=false;
    pthread_attr_t attributes;int init=pthread_attr_init(&attributes);
    if(init){std::lock_guard<std::mutex> lock(mutex);completed="{\"mode\":\"unavailable\",\"games\":[],\"trophies\":[],\"memories\":[],\"diagnostics\":[\"THREAD:INIT:"+std::to_string(init)+"\"]}";ready=true;return;}
    int rc=pthread_attr_setstacksize(&attributes,2*1024*1024);if(!rc)rc=pthread_create(&worker,&attributes,work,nullptr);
    pthread_attr_destroy(&attributes);started=!rc;
    if(rc){std::lock_guard<std::mutex> lock(mutex);completed="{\"mode\":\"unavailable\",\"games\":[],\"trophies\":[],\"memories\":[],\"diagnostics\":[\"THREAD:CREATE:"+std::to_string(rc)+"\"]}";ready=true;}}
bool collection_ready(){return ready.load();}
std::string take_collection(){if(started&&ready){pthread_join(worker,nullptr);started=false;}std::lock_guard<std::mutex> lock(mutex);return std::move(completed);}
void stop_collection(){canceled=true;if(started){pthread_join(worker,nullptr);started=false;}}
void cancel_collection(){canceled=true;}
#endif
}
