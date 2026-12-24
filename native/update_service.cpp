// GPL-3.0-or-later. Confined updater store & validator.
// Only touches /data/playhub/update (own state) and validated /data/homebrew/.exfat targets.
#include "update_service.hpp"
#include "update_http.hpp"
#include <algorithm>
#include <array>
#include <cctype>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <dirent.h>
#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <unistd.h>
#include <vector>
extern "C" {
#include "sha256.h"
}

#ifdef TROFY_UPDATER_TEST
const char* trofy_update_test_root=nullptr;
#define real_open open
#define real_write write
#else
extern "C" int __real_open(const char*,int,...);
extern "C" ssize_t __real_write(int,const void*,size_t);
extern "C" int trofy_store_openat(int,const char*,int,...);
extern "C" int trofy_store_mkdirat(int,const char*,mode_t);
extern "C" int trofy_store_fstatat(int,const char*,struct stat*,int);
extern "C" int trofy_store_unlinkat(int,const char*,int);
extern "C" int trofy_store_renameat(int,const char*,int,const char*);
extern "C" int trofy_store_dup(int);
#define real_open __real_open
#define real_write __real_write
#define openat trofy_store_openat
#define mkdirat trofy_store_mkdirat
#define fstatat trofy_store_fstatat
#define unlinkat trofy_store_unlinkat
#define renameat trofy_store_renameat
#define dup trofy_store_dup
struct KernelNotifyRequest {
    char reserved[45];
    char message[3075];
};
extern "C" int sceKernelSendNotificationRequest(int device,KernelNotifyRequest* req,std::size_t size,int blocking);
#endif

namespace trofy {
namespace {
using Json=nlohmann::json;
constexpr std::uint64_t min_exfat_bytes=1024ULL*1024ULL;
constexpr std::uint64_t max_exfat_bytes=512ULL*1024ULL*1024ULL;
constexpr std::uint64_t extra_free_margin=32ULL*1024ULL*1024ULL;
constexpr std::size_t max_manifest_bytes=64*1024;
constexpr std::size_t scan_window_bytes=4*1024*1024;

struct FD {
    int n=-1;
    explicit FD(int v=-1):n(v){}
    ~FD(){if(n>=0)close(n);}
    FD(const FD&)=delete;
    FD& operator=(const FD&)=delete;
};

int open_data_root() {
#ifdef TROFY_UPDATER_TEST
    if(!trofy_update_test_root||!trofy_update_test_root[0])return -1;
    return real_open(trofy_update_test_root,O_RDONLY|O_DIRECTORY|O_NOFOLLOW|O_CLOEXEC);
#else
    return real_open("/data",O_RDONLY|O_DIRECTORY|O_NOFOLLOW|O_CLOEXEC);
#endif
}

int open_update_dir(bool create) {
    FD data(open_data_root());
    if(data.n<0)return -1;
    bool made_dir=false;
    if(create){
        if(!mkdirat(data.n,"playhub",0700))made_dir=true;
        else if(errno!=EEXIST)return -1;
    }
    FD app_dir(openat(data.n,"playhub",O_RDONLY|O_DIRECTORY|O_NOFOLLOW|O_CLOEXEC));
    if(app_dir.n<0)return -1;
    constexpr char magic[]="TROFY-OWNED-STORE-1\n";
    if(made_dir){
        FD marker(openat(app_dir.n,"owner",O_WRONLY|O_CREAT|O_EXCL|O_NOFOLLOW|O_CLOEXEC,0600));
        if(marker.n<0||real_write(marker.n,magic,sizeof(magic)-1)!=sizeof(magic)-1)return -1;
    }else{
        FD marker(openat(app_dir.n,"owner",O_RDONLY|O_NOFOLLOW|O_CLOEXEC));
        if(marker.n>=0){
            char check[sizeof(magic)]{};
            if(read(marker.n,check,sizeof(magic)-1)!=sizeof(magic)-1||std::memcmp(check,magic,sizeof(magic)-1)!=0)return -1;
        }
    }
    if(create&&mkdirat(app_dir.n,"update",0700)&&errno!=EEXIST)return -1;
    return openat(app_dir.n,"update",O_RDONLY|O_DIRECTORY|O_NOFOLLOW|O_CLOEXEC);
}

int open_homebrew_dir() {
    FD data(open_data_root());
    if(data.n<0)return -1;
    return openat(data.n,"homebrew",O_RDONLY|O_DIRECTORY|O_NOFOLLOW|O_CLOEXEC);
}

bool write_all(int fd,const void* data,std::size_t size) {
    auto p=static_cast<const unsigned char*>(data);
    while(size){
        auto chunk=std::min<std::size_t>(size,32768);
        auto n=real_write(fd,p,chunk);
        if(n<0&&errno==EINTR)continue;
        if(n<=0)return false;
        p+=n;size-=static_cast<std::size_t>(n);
    }
    return true;
}

std::string read_slot(int dir,const char* name,std::size_t limit) {
    FD fd(openat(dir,name,O_RDONLY|O_NOFOLLOW|O_CLOEXEC));
    if(fd.n<0)return {};
    struct stat st{};
    if(fstat(fd.n,&st)<0||!S_ISREG(st.st_mode)||static_cast<std::uint64_t>(st.st_size)>limit)return {};
    std::string out(static_cast<std::size_t>(st.st_size),'\0');
    std::size_t off=0;
    while(off<out.size()){
        auto n=read(fd.n,out.data()+off,out.size()-off);
        if(n<0&&errno==EINTR)continue;
        if(n<=0)return {};
        off+=static_cast<std::size_t>(n);
    }
    return out;
}

bool write_slot_atomic(int dir,const char* name,const std::string& content) {
    std::string tmp=std::string(name)+".tmp";
    (void)unlinkat(dir,tmp.c_str(),0);
    FD fd(openat(dir,tmp.c_str(),O_WRONLY|O_CREAT|O_EXCL|O_NOFOLLOW|O_CLOEXEC,0600));
    if(fd.n<0||!write_all(fd.n,content.data(),content.size())||fsync(fd.n)!=0){
        (void)unlinkat(dir,tmp.c_str(),0);
        return false;
    }
    close(fd.n);fd.n=-1;
    if(renameat(dir,tmp.c_str(),dir,name)!=0){
        (void)unlinkat(dir,tmp.c_str(),0);
        return false;
    }
    return true;
}

std::string hex_digest(const unsigned char* digest) {
    constexpr char alpha[]="0123456789abcdef";
    std::string out(64,'0');
    for(std::size_t i=0;i<32;i++){
        out[2*i]=alpha[digest[i]>>4];
        out[2*i+1]=alpha[digest[i]&15];
    }
    return out;
}

bool lowercase_hex64(const std::string& s,std::string& out) {
    if(s.size()!=64)return false;
    out.resize(64);
    for(std::size_t i=0;i<64;i++){
        unsigned char c=static_cast<unsigned char>(s[i]);
        if(c>='A'&&c<='F')c=static_cast<unsigned char>(c-'A'+'a');
        if(!((c>='0'&&c<='9')||(c>='a'&&c<='f')))return false;
        out[i]=static_cast<char>(c);
    }
    return true;
}

bool valid_filename_component(const std::string& name) {
    if(name.empty()||name.size()>128||name=="."||name==".."||name[0]=='.')return false;
    if(name.front()==' '||name.back()==' ')return false;
    if(name.find('/')!=name.npos||name.find('\\')!=name.npos||name.find("..")!=name.npos)return false;
    for(unsigned char c:name){
        if(!(std::isalnum(c)||c=='.'||c=='-'||c=='_'||c==' '||c=='('||c==')'))return false;
    }
    return true;
}

bool contains_bytes(const unsigned char* haystack,std::size_t hlen,const unsigned char* needle,std::size_t nlen) {
    if(!hlen||!nlen||hlen<nlen)return false;
    auto it=std::search(haystack,haystack+hlen,needle,needle+nlen);
    return it!=haystack+hlen;
}

bool verify_exfat_fd(int fd) {
    struct stat st{};
    if(fstat(fd,&st)<0||!S_ISREG(st.st_mode)||static_cast<std::uint64_t>(st.st_size)<min_exfat_bytes)return false;
    std::size_t to_read=static_cast<std::size_t>(std::min<std::uint64_t>(static_cast<std::uint64_t>(st.st_size),scan_window_bytes));
    std::vector<unsigned char> buf(to_read);
    std::size_t off=0;
    while(off<to_read){
        auto n=pread(fd,buf.data()+off,to_read-off,static_cast<off_t>(off));
        if(n<0&&errno==EINTR)continue;
        if(n<=0)return false;
        off+=static_cast<std::size_t>(n);
    }
    return exfat_contains_trofy_markers(buf.data(),buf.size());
}

bool compute_fd_sha256(int fd,std::uint64_t expected_size,std::string& out_hex) {
    struct stat st{};
    if(fstat(fd,&st)<0||!S_ISREG(st.st_mode))return false;
    std::uint64_t sz=static_cast<std::uint64_t>(st.st_size);
    if(expected_size&&sz!=expected_size)return false;
    SHA256_CTX ctx;sha256_init(&ctx);
    std::array<unsigned char,65536> buf{};
    std::uint64_t off=0;
    while(off<sz){
        auto n=pread(fd,buf.data(),static_cast<std::size_t>(std::min<std::uint64_t>(buf.size(),sz-off)),static_cast<off_t>(off));
        if(n<0&&errno==EINTR)continue;
        if(n<=0)return false;
        sha256_update(&ctx,buf.data(),static_cast<std::size_t>(n));
        off+=static_cast<std::uint64_t>(n);
    }
    unsigned char digest[32];sha256_final(&ctx,digest);
    out_hex=hex_digest(digest);
    return true;
}

struct HomebrewScan {
    std::string install_kind="external";
    std::string target_name;
    unsigned target_count=0;
    bool writable=false;
    std::uint64_t free_bytes=0;
};

std::string query_shadowmount_active_filename() {
    long status=0;
    char* body=nullptr;
    std::size_t len=0;
    int rc=trofy_shadowmount_request("/api/v1/games/info","{\"title_id\":\"PLHB00001\"}",2500,&status,&body,&len);
    std::string text;
    if(body){text.assign(body,len);std::free(body);}
    if(rc!=0||text.empty())return {};
    auto root=Json::parse(text,nullptr,false);
    if(!root.is_object())return {};
    std::string path;
    if(root.contains("path")&&root["path"].is_string())path=root["path"].get<std::string>();
    else if(root.contains("game")&&root["game"].is_object()&&root["game"].contains("path")&&root["game"]["path"].is_string()){
        path=root["game"]["path"].get<std::string>();
    }
    while(!path.empty()&&path.back()=='/')path.pop_back();
    auto slash=path.rfind('/');
    if(slash==path.npos||slash+1>=path.size())return {};
    std::string parent=path.substr(0,slash);
    if(parent!="/data/homebrew"&&!parent.ends_with("/homebrew"))return {};
    std::string fname=path.substr(slash+1);
    return is_safe_homebrew_exfat_name(fname)?fname:std::string{};
}

int query_shadowmount_image_mounted(const std::string& target_name) {
    long status=0;
    char* body=nullptr;
    std::size_t len=0;
    int rc=trofy_shadowmount_request("/api/v1/images","{}",4000,&status,&body,&len);
    std::string text;
    if(body){text.assign(body,len);std::free(body);}
    if(rc!=0||text.empty())return -1;
    auto root=Json::parse(text,nullptr,false);
    const Json* arr=nullptr;
    if(root.is_array())arr=&root;
    else if(root.is_object()&&root.contains("images")&&root["images"].is_array())arr=&root["images"];
    else if(root.is_object()&&root.contains("data")&&root["data"].is_array())arr=&root["data"];
    if(!arr)return -1;
    const std::string suffix="/"+target_name;
    for(const auto& item:*arr){
        if(!item.is_object())continue;
        std::string p=item.value("path","");
        if(p.empty())p=item.value("source_path","");
        while(!p.empty()&&p.back()=='/')p.pop_back();
        if(p=="/data/homebrew/"+target_name||(p.size()>suffix.size()&&p.ends_with(suffix))){
            if(item.value("mounted",false)||item.value("state","")=="mounted")return 1;
        }
    }
    return 0;
}

bool has_valid_staged_ready(int hb_dir,std::uint64_t expected_size,const std::string& expected_sha,const std::string& recorded_sha) {
    if(hb_dir<0||expected_size<min_exfat_bytes||expected_sha.size()!=64)return false;
    FD ready(openat(hb_dir,".trofy-update.ready",O_RDONLY|O_NOFOLLOW|O_CLOEXEC));
    if(ready.n<0||!verify_exfat_fd(ready.n))return false;
    struct stat st{};
    if(fstat(ready.n,&st)<0||!S_ISREG(st.st_mode)||static_cast<std::uint64_t>(st.st_size)!=expected_size)return false;
    if(recorded_sha==expected_sha)return true;
    std::string actual_sha;
    return compute_fd_sha256(ready.n,expected_size,actual_sha)&&actual_sha==expected_sha;
}

#ifndef TROFY_UPDATER_TEST
void send_ps5_notification(const std::string& text) {
    KernelNotifyRequest req{};
    std::snprintf(req.message,sizeof(req.message),"%s",text.c_str());
    (void)sceKernelSendNotificationRequest(0,&req,sizeof(req),0);
}
#endif

HomebrewScan scan_homebrew(int hb_dir) {
    HomebrewScan scan;
    if(hb_dir<0)return scan;
    struct statvfs vfs{};
    if(fstatvfs(hb_dir,&vfs)==0){
        scan.free_bytes=static_cast<std::uint64_t>(vfs.f_bavail)*static_cast<std::uint64_t>(vfs.f_frsize);
    }
    int dup_fd=dup(hb_dir);
    if(dup_fd<0)return scan;
    if(lseek(dup_fd,0,SEEK_SET)<0&&errno==ESPIPE){}
    DIR* dir=fdopendir(dup_fd);
    if(!dir){close(dup_fd);return scan;}
    std::vector<std::string> exfats;
    bool has_folder=false;
    for(dirent* ent=readdir(dir);ent;ent=readdir(dir)){
        std::string name=ent->d_name;
        if(name=="."||name==".."||name[0]=='.')continue;
        if(name=="PLHB00001"||name=="PPSA09111"){
            struct stat st{};
            if(fstatat(hb_dir,name.c_str(),&st,AT_SYMLINK_NOFOLLOW)==0&&S_ISDIR(st.st_mode)){
                has_folder=true;
            }
            continue;
        }
        if(!is_safe_homebrew_exfat_name(name))continue;
        struct stat st{};
        if(fstatat(hb_dir,name.c_str(),&st,AT_SYMLINK_NOFOLLOW)!=0||!S_ISREG(st.st_mode))continue;
        FD candidate(openat(hb_dir,name.c_str(),O_RDONLY|O_NOFOLLOW|O_CLOEXEC));
        if(candidate.n>=0&&verify_exfat_fd(candidate.n))exfats.push_back(name);
    }
    closedir(dir);
    std::sort(exfats.begin(),exfats.end());
    scan.target_count=static_cast<unsigned>(exfats.size()+(has_folder?1:0));
    if(exfats.size()>1&&!has_folder){
        std::string active=query_shadowmount_active_filename();
        if(!active.empty()&&std::find(exfats.begin(),exfats.end(),active)!=exfats.end()){
            exfats={active};
            scan.target_count=1;
        }
    }
    if(exfats.size()==1&&!has_folder){
        scan.install_kind="exfat";
        scan.target_name=exfats[0];
        FD test_rw(openat(hb_dir,scan.target_name.c_str(),O_RDWR|O_NOFOLLOW|O_CLOEXEC));
        scan.writable=(test_rw.n>=0)||(errno==ETXTBSY||errno==EBUSY);
    }else if(has_folder&&exfats.empty()){
        scan.install_kind="folder";
    }else if(scan.target_count>1){
        scan.install_kind="ambiguous";
    }
    return scan;
}

Json load_state(int udir) {
    auto text=read_slot(udir,"state.json",max_manifest_bytes);
    if(text.empty())return Json::object();
    auto parsed=Json::parse(text,nullptr,false);
    return parsed.is_object()?parsed:Json::object();
}

void save_state(int udir,const Json& state) {
    (void)write_slot_atomic(udir,"state.json",state.dump());
}

std::string resolve_target_filename(const std::string& current_name,const std::string& new_version) {
    (void)new_version;
    return current_name;
}

std::string format_status(const std::string& current_version,const Json& state,const HomebrewScan& scan) {
    Json out=Json::object();
    out["currentVersion"]=current_version;
    out["state"]=state.value("state","idle");
    out["available"]=state.value("available",false);
    out["latestVersion"]=state.value("latestVersion","");
    out["sha256"]=state.value("sha256","");
    out["size"]=state.value("size",static_cast<std::uint64_t>(0));
    out["bytesLoaded"]=state.value("bytesLoaded",static_cast<std::uint64_t>(0));
    out["bytesTotal"]=state.value("bytesTotal",static_cast<std::uint64_t>(0));
    out["stagedVersion"]=state.value("stagedVersion","");
    out["notes"]=state.contains("notes")&&state["notes"].is_array()?state["notes"]:Json::array();
    out["error"]=state.value("error","");
    out["checkedAt"]=state.value("checkedAt",static_cast<std::uint64_t>(0));
    out["installKind"]=scan.install_kind;
    out["targetName"]=scan.target_name;
    out["targetCount"]=scan.target_count;
    out["writable"]=scan.writable;
    out["freeBytes"]=scan.free_bytes;
    return out.dump();
}

std::string effective_url(const std::string& manifest_url) {
#ifdef TROFY_UPDATER_TEST
    if(const char* env=std::getenv("TROFY_TEST_UPDATE_URL");env&&env[0])return env;
#endif
    return manifest_url;
}

bool allow_loopback() {
#ifdef TROFY_UPDATER_TEST
    return true;
#else
    return false;
#endif
}

struct DownloadContext {
    int out_fd=-1;
    int udir=-1;
    SHA256_CTX sha{};
    std::uint64_t bytes_written=0;
    std::uint64_t max_bytes=0;
    Json* state=nullptr;
    bool write_failed=false;
};

int on_write(void* opaque,const void* data,std::size_t size) {
    auto* ctx=static_cast<DownloadContext*>(opaque);
    if(!ctx||ctx->out_fd<0||ctx->bytes_written+size>ctx->max_bytes){
        if(ctx)ctx->write_failed=true;
        return -1;
    }
    if(!write_all(ctx->out_fd,data,size)){ctx->write_failed=true;return -1;}
    sha256_update(&ctx->sha,static_cast<const unsigned char*>(data),size);
    ctx->bytes_written+=size;
    return 0;
}

void on_progress(long long loaded,long long total,void* opaque) {
    auto* ctx=static_cast<DownloadContext*>(opaque);
    if(!ctx||ctx->udir<0||!ctx->state)return;
    (*ctx->state)["state"]="downloading";
    (*ctx->state)["bytesLoaded"]=loaded>0?static_cast<std::uint64_t>(loaded):0ULL;
    if(total>0)(*ctx->state)["bytesTotal"]=static_cast<std::uint64_t>(total);
    save_state(ctx->udir,*ctx->state);
}

int on_cancel(void* opaque) {
    auto* ctx=static_cast<DownloadContext*>(opaque);
    if(!ctx||ctx->udir<0)return 0;
    struct stat st{};
    return fstatat(ctx->udir,"cancel",&st,AT_SYMLINK_NOFOLLOW)==0?1:0;
}
}

bool parse_semver(const std::string& text,SemVer& out) {
    out={};
    std::string s=text;
    if(!s.empty()&&(s[0]=='v'||s[0]=='V'))s.erase(0,1);
    if(s.empty()||s.size()>24)return false;
    unsigned nums[3]{};int part=0;bool any=false;
    for(char ch:s){
        if(ch>='0'&&ch<='9'){
            unsigned digit=static_cast<unsigned>(ch-'0');
            if(nums[part]>1000000u)return false;
            nums[part]=nums[part]*10u+digit;
            any=true;
        }else if(ch=='.'){
            if(!any||part>=2)return false;
            part++;any=false;
        }else{
            return false;
        }
    }
    if(!any||part!=2)return false;
    out={nums[0],nums[1],nums[2],true};
    return true;
}

bool is_newer_version(const std::string& candidate,const std::string& current) {
    SemVer a,b;
    if(!parse_semver(candidate,a)||!parse_semver(current,b))return false;
    if(a.major!=b.major)return a.major>b.major;
    if(a.minor!=b.minor)return a.minor>b.minor;
    return a.patch>b.patch;
}

bool is_safe_homebrew_exfat_name(const std::string& name) {
    if(!valid_filename_component(name)||name.size()<7)return false;
    std::string lower;
    lower.reserve(name.size());
    for(unsigned char c:name)lower.push_back(static_cast<char>(std::tolower(c)));
    if(!lower.ends_with(".exfat"))return false;
    if(lower.rfind("playhub",0)!=0&&lower.rfind("plhb00001",0)!=0&&lower.rfind("trofy",0)!=0&&lower.rfind("ppsa09111",0)!=0)return false;
    return true;
}

bool exfat_contains_trofy_markers(const unsigned char* bytes,std::size_t size) {
    if(!bytes||size<512)return false;
    static constexpr unsigned char exfat_hdr[]={0xEB,0x76,0x90,'E','X','F','A','T',' ',' ',' '};
    if(std::memcmp(bytes,exfat_hdr,sizeof(exfat_hdr))!=0)return false;
    static constexpr unsigned char ppsa_utf16[]={'P',0,'P',0,'S',0,'A',0,'0',0,'9',0,'1',0,'1',0,'1',0};
    static constexpr unsigned char eboot_utf16[]={'e',0,'b',0,'o',0,'o',0,'t',0,'.',0,'b',0,'i',0,'n',0};
    return contains_bytes(bytes,size,ppsa_utf16,sizeof(ppsa_utf16))
        &&contains_bytes(bytes,size,eboot_utf16,sizeof(eboot_utf16));
}

UpdateManifest parse_update_manifest(const std::string& json_text,const std::string& current_version,
                                     const std::string& language,bool allow_loopback_http) {
    UpdateManifest out;
    if(json_text.empty()||json_text.size()>max_manifest_bytes){out.error="UPDATE:MANIFEST_SIZE";return out;}
    auto root=Json::parse(json_text,nullptr,false);
    if(!root.is_object()){out.error="UPDATE:MANIFEST_JSON";return out;}
    if(!root.contains("version")||!root["version"].is_string()){out.error="UPDATE:MANIFEST_VERSION";return out;}
    std::string ver=root["version"].get<std::string>();
    SemVer parsed_ver;
    if(!parse_semver(ver,parsed_ver)){out.error="UPDATE:MANIFEST_VERSION";return out;}
    if(!root.contains("assets")||!root["assets"].is_object()||!root["assets"].contains("exfat")||!root["assets"]["exfat"].is_object()){
        out.error="UPDATE:MANIFEST_ASSETS";return out;
    }
    const auto& exfat=root["assets"]["exfat"];
    if(!exfat.contains("url")||!exfat["url"].is_string()||!exfat.contains("sha256")||!exfat["sha256"].is_string()
       ||!exfat.contains("size")||!exfat["size"].is_number_unsigned()){
        out.error="UPDATE:MANIFEST_EXFAT";return out;
    }
    std::string url=exfat["url"].get<std::string>();
    if(url.size()>512||!trofy_is_allowed_update_url(url.c_str(),allow_loopback_http?1:0)){
        out.error="UPDATE:MANIFEST_URL";return out;
    }
    std::string sha;
    if(!lowercase_hex64(exfat["sha256"].get<std::string>(),sha)){out.error="UPDATE:MANIFEST_SHA";return out;}
    std::uint64_t size=exfat["size"].get<std::uint64_t>();
    if(size<min_exfat_bytes||size>max_exfat_bytes){out.error="UPDATE:MANIFEST_SIZE_RANGE";return out;}
    std::string name=exfat.contains("name")&&exfat["name"].is_string()?exfat["name"].get<std::string>():"PlayHub.exfat";
    if(!is_safe_homebrew_exfat_name(name))name="PlayHub.exfat";
    std::vector<std::string> notes;
    if(root.contains("notes")&&root["notes"].is_object()){
        const auto& nmap=root["notes"];
        const Json* chosen=nullptr;
        if(!language.empty()&&nmap.contains(language)&&nmap[language].is_array())chosen=&nmap[language];
        else if(nmap.contains("pt-BR")&&nmap["pt-BR"].is_array())chosen=&nmap["pt-BR"];
        else if(nmap.contains("en")&&nmap["en"].is_array())chosen=&nmap["en"];
        if(chosen){
            for(const auto& entry:*chosen){
                if(!entry.is_string()||notes.size()>=4)continue;
                auto line=entry.get<std::string>();
                if(line.size()>160)line.resize(160);
                if(!line.empty())notes.push_back(std::move(line));
            }
        }
    }
    out.valid=true;
    out.version=std::to_string(parsed_ver.major)+"."+std::to_string(parsed_ver.minor)+"."+std::to_string(parsed_ver.patch);
    out.url=std::move(url);
    out.sha256=std::move(sha);
    out.name=std::move(name);
    out.size=size;
    out.notes=std::move(notes);
    (void)current_version;
    return out;
}

std::string update_status_json(const std::string& current_version) {
    FD udir(open_update_dir(true));
    FD hb(open_homebrew_dir());
    auto scan=scan_homebrew(hb.n);
    Json state=udir.n>=0?load_state(udir.n):Json::object();
    std::string cur_state=state.value("state","idle");
    if(udir.n>=0&&hb.n>=0&&(cur_state=="ready"||cur_state=="applied")){
        struct stat st{};
        if(cur_state=="ready"&&fstatat(hb.n,".trofy-update.ready",&st,AT_SYMLINK_NOFOLLOW)!=0){
            state["state"]="idle";
            state["stagedVersion"]="";
            state["stagedSha256"]="";
            save_state(udir.n,state);
            cur_state="idle";
        }else if(cur_state=="applied"&&!is_newer_version(state.value("appliedVersion",""),current_version)){
            state["state"]="idle";
            save_state(udir.n,state);
            cur_state="idle";
        }
    }
    if(udir.n>=0&&cur_state=="downloading"){
        FD lfd(openat(udir.n,"lock",O_CREAT|O_RDWR|O_NOFOLLOW|O_CLOEXEC,0600));
        if(lfd.n>=0&&flock(lfd.n,LOCK_EX|LOCK_NB)==0){
            flock(lfd.n,LOCK_UN);
            state["state"]="error";
            if(state.value("error","").empty())state["error"]="UPDATE:INTERRUPTED";
            save_state(udir.n,state);
        }
    }
    if(state.contains("latestVersion")&&state["latestVersion"].is_string()){
        const bool same_applied=(cur_state=="applied"&&state.value("appliedVersion","")==state["latestVersion"].get<std::string>());
        state["available"]=!same_applied&&is_newer_version(state["latestVersion"].get<std::string>(),current_version);
    }
    return format_status(current_version,state,scan);
}

std::string update_check_json(const std::string& current_version,const std::string& language,const std::string& manifest_url) {
    FD udir(open_update_dir(true));
    FD hb(open_homebrew_dir());
    auto scan=scan_homebrew(hb.n);
    Json state=udir.n>=0?load_state(udir.n):Json::object();
    if(state.value("state","")=="downloading")return format_status(current_version,state,scan);
    char* body=nullptr;std::size_t len=0;trofy_http_result_t res{};
    auto target_url=effective_url(manifest_url);
    std::string ua="PlayHub-PS5/"+current_version;
    int rc=trofy_update_http_get(target_url.c_str(),ua.c_str(),&body,&len,max_manifest_bytes,&res);
    std::string text;
    if(body){text.assign(body,len);std::free(body);}
    if(rc!=0){
        state["error"]=res.error[0]?std::string(res.error):"NET:FAILED";
        const std::string cur=state.value("state","");
        if(cur!="ready"&&cur!="downloading"&&cur!="applying")state["state"]="error";
        if(udir.n>=0)save_state(udir.n,state);
        return format_status(current_version,state,scan);
    }
    auto parsed=parse_update_manifest(text,current_version,language,allow_loopback());
    if(!parsed.valid){
        state["error"]=parsed.error;
        const std::string cur=state.value("state","");
        if(cur!="ready"&&cur!="downloading"&&cur!="applying")state["state"]="error";
        if(udir.n>=0)save_state(udir.n,state);
        return format_status(current_version,state,scan);
    }
    bool newer=is_newer_version(parsed.version,current_version);
    bool already_staged=newer&&has_valid_staged_ready(hb.n,parsed.size,parsed.sha256,state.value("stagedSha256",""));
    state["latestVersion"]=parsed.version;
    state["url"]=parsed.url;
    state["sha256"]=parsed.sha256;
    state["size"]=parsed.size;
    state["notes"]=parsed.notes;
    state["available"]=newer;
    state["checkedAt"]=static_cast<std::uint64_t>(std::time(nullptr));
    state["error"]="";
    if(already_staged){
        state["state"]="ready";
        state["bytesLoaded"]=parsed.size;
        state["bytesTotal"]=parsed.size;
        state["stagedVersion"]=parsed.version;
        state["stagedSha256"]=parsed.sha256;
    }else{
        state["state"]="idle";
        state["bytesLoaded"]=0ULL;
        state["bytesTotal"]=parsed.size;
        state["stagedVersion"]="";
        state["stagedSha256"]="";
    }
    if(udir.n>=0)save_state(udir.n,state);
    return format_status(current_version,state,scan);
}

std::string update_begin_download(const std::string& current_version,const std::string& language,
                                  const std::string& manifest_url,bool* started_worker) {
    if(started_worker)*started_worker=false;
    (void)language;(void)manifest_url;
    FD udir(open_update_dir(true));
    FD hb(open_homebrew_dir());
    auto scan=scan_homebrew(hb.n);
    if(udir.n<0||hb.n<0||!scan.writable||scan.install_kind!="exfat"){
        return Json{{"started",false},{"error","UPDATE:UNSUPPORTED_INSTALL"}}.dump();
    }
    Json state=load_state(udir.n);
    if(state.value("state","")=="downloading"){
        return Json{{"started",false},{"error","UPDATE:BUSY"}}.dump();
    }
    std::string url=state.value("url","");
    std::string sha=state.value("sha256","");
    std::string latest=state.value("latestVersion","");
    std::uint64_t size=state.value("size",static_cast<std::uint64_t>(0));
    if(!is_newer_version(latest,current_version)||!trofy_is_allowed_update_url(url.c_str(),allow_loopback()?1:0)
       ||sha.size()!=64||size<min_exfat_bytes||size>max_exfat_bytes){
        return Json{{"started",false},{"error","UPDATE:NO_CANDIDATE"}}.dump();
    }
    if(scan.free_bytes<size+extra_free_margin){
        return Json{{"started",false},{"error","UPDATE:DISK_FULL"}}.dump();
    }
    (void)unlinkat(udir.n,"cancel",0);
    state["state"]="downloading";
    state["bytesLoaded"]=0ULL;
    state["bytesTotal"]=size;
    state["error"]="";
    save_state(udir.n,state);
    if(started_worker)*started_worker=true;
    return Json{{"started",true}}.dump();
}

void update_run_download_job(const std::string& current_version,const std::string& language,
                             const std::string& manifest_url) {
    (void)language;(void)manifest_url;
    FD udir(open_update_dir(true));
    FD hb(open_homebrew_dir());
    if(udir.n<0||hb.n<0)return;
    FD lock_fd(openat(udir.n,"lock",O_CREAT|O_RDWR|O_NOFOLLOW|O_CLOEXEC,0600));
    if(lock_fd.n<0||flock(lock_fd.n,LOCK_EX|LOCK_NB)!=0)return;
    Json state=load_state(udir.n);
    std::string url=state.value("url","");
    std::string expected_sha=state.value("sha256","");
    std::string latest=state.value("latestVersion","");
    std::uint64_t expected_size=state.value("size",static_cast<std::uint64_t>(0));
    auto fail=[&](const std::string& code){
        (void)unlinkat(hb.n,".trofy-update.part",0);
        (void)unlinkat(udir.n,"cancel",0);
        state["state"]="error";
        state["error"]=code;
        save_state(udir.n,state);
    };
    if(!trofy_is_allowed_update_url(url.c_str(),allow_loopback()?1:0)||expected_sha.size()!=64||expected_size<min_exfat_bytes){
        fail("UPDATE:INVALID_PARAMS");return;
    }
    (void)unlinkat(hb.n,".trofy-update.part",0);
    (void)unlinkat(hb.n,".trofy-update.ready",0);
    FD part(openat(hb.n,".trofy-update.part",O_RDWR|O_CREAT|O_EXCL|O_NOFOLLOW|O_CLOEXEC,0644));
    if(part.n<0){fail("DISK:CREATE_PART");return;}
    DownloadContext ctx;
    ctx.out_fd=part.n;ctx.udir=udir.n;ctx.max_bytes=expected_size;ctx.state=&state;
    sha256_init(&ctx.sha);
    trofy_http_result_t res{};
    std::string ua="PlayHub-PS5/"+current_version;
    int rc=trofy_update_http_download(url.c_str(),ua.c_str(),on_write,&ctx,on_progress,&ctx,on_cancel,&ctx,&res);
    if(rc!=0||ctx.write_failed){
        close(part.n);part.n=-1;
        fail(res.error[0]?std::string(res.error):"NET:DOWNLOAD");return;
    }
    if(ctx.bytes_written!=expected_size){
        close(part.n);part.n=-1;
        fail("UPDATE:SIZE_MISMATCH");return;
    }
    unsigned char digest[32];sha256_final(&ctx.sha,digest);
    std::string actual_sha=hex_digest(digest);
    if(actual_sha!=expected_sha){
        close(part.n);part.n=-1;
        fail("UPDATE:SHA256_MISMATCH");return;
    }
    if(fsync(part.n)!=0||!verify_exfat_fd(part.n)){
        close(part.n);part.n=-1;
        fail("UPDATE:INVALID_EXFAT");return;
    }
    close(part.n);part.n=-1;
    if(renameat(hb.n,".trofy-update.part",hb.n,".trofy-update.ready")!=0){
        fail("DISK:STAGE_RENAME");return;
    }
    state["state"]="ready";
    state["bytesLoaded"]=expected_size;
    state["bytesTotal"]=expected_size;
    state["stagedVersion"]=latest;
    state["stagedSha256"]=actual_sha;
    state["error"]="";
    save_state(udir.n,state);
}

std::string update_request_cancel(const std::string& current_version) {
    (void)current_version;
    FD udir(open_update_dir(true));
    if(udir.n>=0){
        FD cfd(openat(udir.n,"cancel",O_WRONLY|O_CREAT|O_NOFOLLOW|O_CLOEXEC,0600));
        if(cfd.n>=0)(void)real_write(cfd.n,"1",1);
    }
    return Json{{"canceling",true}}.dump();
}

std::string update_begin_apply(const std::string& current_version,std::string* staged_ready_name,
                               std::string* existing_target,std::string* final_target,
                               std::string* expected_sha256,std::string* staged_version) {
    (void)current_version;
    FD udir(open_update_dir(true));
    FD hb(open_homebrew_dir());
    auto scan=scan_homebrew(hb.n);
    if(udir.n<0||hb.n<0||!scan.writable||scan.install_kind!="exfat"){
        return Json{{"applying",false},{"error","UPDATE:UNSUPPORTED_INSTALL"}}.dump();
    }
    Json state=load_state(udir.n);
    if(state.value("state","")!="ready"){
        return Json{{"applying",false},{"error","UPDATE:NOT_STAGED"}}.dump();
    }
    std::string expected_sha=state.value("stagedSha256","");
    std::string ver=state.value("stagedVersion","");
    std::uint64_t size=state.value("size",static_cast<std::uint64_t>(0));
    if(expected_sha.size()!=64||ver.empty()){
        return Json{{"applying",false},{"error","UPDATE:INVALID_STAGE"}}.dump();
    }
    FD ready(openat(hb.n,".trofy-update.ready",O_RDONLY|O_NOFOLLOW|O_CLOEXEC));
    if(ready.n<0||!verify_exfat_fd(ready.n)){
        return Json{{"applying",false},{"error","UPDATE:STAGE_MISSING"}}.dump();
    }
    std::string actual_sha;
    if(!compute_fd_sha256(ready.n,size,actual_sha)||actual_sha!=expected_sha){
        return Json{{"applying",false},{"error","UPDATE:SHA256_MISMATCH"}}.dump();
    }
    std::string dst=resolve_target_filename(scan.target_name,ver);
    if(dst!=scan.target_name){
        struct stat st{};
        if(fstatat(hb.n,dst.c_str(),&st,AT_SYMLINK_NOFOLLOW)==0)dst=scan.target_name;
    }
    if(staged_ready_name)*staged_ready_name=".trofy-update.ready";
    if(existing_target)*existing_target=scan.target_name;
    if(final_target)*final_target=dst;
    if(expected_sha256)*expected_sha256=expected_sha;
    if(staged_version)*staged_version=ver;
    state["state"]="applying";
    state["error"]="";
    save_state(udir.n,state);
    return Json{{"applying",true}}.dump();
}

#ifndef TROFY_UPDATER_TEST
static std::string format_installed_notification(const std::string& lang,const std::string& version) {
    if(lang=="pt-BR")return "Play Hub v"+version+" instalada! Já pode abrir o Play Hub.";
    if(lang=="es")return "¡Play Hub v"+version+" instalada! Ya puedes abrir Play Hub.";
    if(lang=="fr")return "Play Hub v"+version+" installée ! Vous pouvez ouvrir Play Hub.";
    if(lang=="de")return "Play Hub v"+version+" installiert! Du kannst Play Hub jetzt öffnen.";
    if(lang=="it")return "Play Hub v"+version+" installata! Ora puoi aprire Play Hub.";
    if(lang=="ru")return "Play Hub v"+version+" установлена! Можно открыть Play Hub.";
    if(lang=="ko")return "Play Hub v"+version+" 설치 완료! 이제 Play Hub를 열 수 있습니다.";
    if(lang=="zh-CN")return "Play Hub v"+version+" 已安装！现在可以打开 Play Hub。";
    if(lang=="ja")return "Play Hub v"+version+" をインストールしました！Play Hubを開けます。";
    return "Play Hub v"+version+" installed! You can open Play Hub now.";
}

static std::string format_failed_notification(const std::string& lang,const std::string& code) {
    if(lang=="pt-BR")return "Play Hub: falha ao aplicar atualização ("+code+").";
    if(lang=="es")return "Play Hub: error al aplicar la actualización ("+code+").";
    if(lang=="fr")return "Play Hub : échec de la mise à jour ("+code+").";
    if(lang=="de")return "Play Hub: Update fehlgeschlagen ("+code+").";
    if(lang=="it")return "Play Hub: aggiornamento non riuscito ("+code+").";
    if(lang=="ru")return "Play Hub: ошибка обновления ("+code+").";
    if(lang=="ko")return "Play Hub: 업데이트 적용 실패 ("+code+").";
    if(lang=="zh-CN")return "Play Hub：更新失败（"+code+"）。";
    if(lang=="ja")return "Play Hub: 更新の適用に失敗しました ("+code+")。";
    return "Play Hub: update failed ("+code+").";
}
#endif

void update_finish_apply(const std::string& current_version,const std::string& target_name,
                         const std::string& final_name,const std::string& staged_sha256,
                         const std::string& staged_version,unsigned delay_ms,
                         const std::string& language) {
    (void)current_version;
    if(delay_ms)usleep(delay_ms*1000u);
#ifndef TROFY_UPDATER_TEST
    trofy_stop_local_web();
#endif
    FD udir(open_update_dir(true));
    FD hb(open_homebrew_dir());
    if(udir.n<0||hb.n<0)return;
    FD lock_fd(openat(udir.n,"lock",O_CREAT|O_RDWR|O_NOFOLLOW|O_CLOEXEC,0600));
    if(lock_fd.n<0||flock(lock_fd.n,LOCK_EX|LOCK_NB)!=0)return;
    Json state=load_state(udir.n);
    auto fail=[&](const std::string& code,bool keep_ready){
        state["state"]=keep_ready?"ready":"error";
        state["error"]=code;
        save_state(udir.n,state);
#ifndef TROFY_UPDATER_TEST
        send_ps5_notification(format_failed_notification(language,code));
#else
        (void)language;
#endif
    };
    FD ready(openat(hb.n,".trofy-update.ready",O_RDONLY|O_NOFOLLOW|O_CLOEXEC));
    std::string actual_sha;
    if(ready.n<0||!verify_exfat_fd(ready.n)||!compute_fd_sha256(ready.n,0,actual_sha)||actual_sha!=staged_sha256){
        fail("UPDATE:STAGE_VERIFY_FAILED",false);return;
    }
    close(ready.n);ready.n=-1;

    int mounted_state=query_shadowmount_image_mounted(target_name);
    bool sm_reachable=(mounted_state>=0);
    long sm_unmount_status=0;
    bool sm_unmounted=false;
    for(unsigned waited=0;waited<25000u;waited+=700u){
        long st=0;
        if(trofy_shadowmount_post("/api/v1/games/unmount","{\"title_id\":\"PLHB00001\"}",3000,&st)==0){
            sm_unmount_status=st;
            sm_unmounted=true;
            sm_reachable=true;
        }else if(st>0){
            sm_unmount_status=st;
            sm_reachable=true;
        }
        mounted_state=query_shadowmount_image_mounted(target_name);
        if(mounted_state>=0)sm_reachable=true;
        if(mounted_state==0)break;
        if(mounted_state==-1&&(!sm_reachable||sm_unmounted))break;
        usleep(700*1000u);
    }
    if(mounted_state==1){
        fail("UPDATE:IMAGE_BUSY",true);return;
    }
    if(sm_unmounted||mounted_state==0)usleep(500*1000u);

    (void)unlinkat(hb.n,".trofy-update.bak",0);
    int backup_rc=-1;
    for(int attempt=0;attempt<10;attempt++){
        backup_rc=renameat(hb.n,target_name.c_str(),hb.n,".trofy-update.bak");
        if(backup_rc==0)break;
        if(errno!=EBUSY&&errno!=ETXTBSY&&errno!=EAGAIN)break;
        usleep(400*1000u);
    }
    if(backup_rc!=0){
        fail("DISK:BACKUP_FAILED:"+std::to_string(errno),true);return;
    }
    const std::string& dst_name=final_name.empty()?target_name:final_name;
    if(renameat(hb.n,".trofy-update.ready",hb.n,dst_name.c_str())!=0){
        int rep_err=errno;
        (void)renameat(hb.n,".trofy-update.bak",hb.n,target_name.c_str());
        fail("DISK:REPLACE_FAILED:"+std::to_string(rep_err),true);return;
    }
    (void)unlinkat(hb.n,".trofy-update.bak",0);
    (void)fsync(hb.n);

    std::string sm_state="unavailable";
    if(sm_reachable){
        long sm_scan_status=0,sm_mount_status=0;
        bool sm_scanned=(trofy_shadowmount_post("/api/v1/scan","{\"reset_attempts\":true}",5000,&sm_scan_status)==0);
        if(!sm_scanned)sm_scanned=(trofy_shadowmount_post("/api/v1/scan","{}",5000,&sm_scan_status)==0);
        bool sm_mounted=false;
        for(int attempt=0;attempt<10;attempt++){
            usleep(700*1000u);
            sm_mount_status=0;
            if(trofy_shadowmount_post("/api/v1/games/mount","{\"title_id\":\"PLHB00001\",\"mode\":\"ro\"}",4000,&sm_mount_status)==0){
                sm_mounted=true;
                break;
            }
            if(query_shadowmount_image_mounted(dst_name)==1){
                sm_mounted=true;
                break;
            }
            if(sm_mount_status==0)break;
        }
        std::string codes=" ("+std::to_string(sm_unmount_status)+"/"+std::to_string(sm_scan_status)+"/"+std::to_string(sm_mount_status)+")";
        if(sm_mounted)sm_state="remounted"+codes;
        else if(sm_scanned)sm_state="scanned"+codes;
        else if(sm_unmounted)sm_state="unmounted"+codes;
        else sm_state="reachable"+codes;
    }
    state["state"]="applied";
    state["available"]=false;
    state["appliedVersion"]=staged_version;
    state["appliedSha256"]=staged_sha256;
    state["shadowmount"]=sm_state;
    state["stagedVersion"]="";
    state["stagedSha256"]="";
    state["error"]="";
    save_state(udir.n,state);
#ifndef TROFY_UPDATER_TEST
    send_ps5_notification(format_installed_notification(language,staged_version));
#endif
}
}
