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
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstring>
#include <cstdio>
#include <ctime>
#include <fcntl.h>
#include <mutex>
#include <set>
#include <sys/stat.h>
#include <unistd.h>
#include <dirent.h>
#ifdef TROFY_DISK_HELPER
#define STB_IMAGE_WRITE_IMPLEMENTATION
#define STB_IMAGE_WRITE_STATIC
#define STBI_WRITE_NO_STDIO
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wunused-function"
#pragma clang diagnostic ignored "-Wmissing-field-initializers"
#include "stb_image_write.h"
#pragma clang diagnostic pop
#endif
#include <vector>
// The only bypass of write barriers: fixed basenames under a verified directory
// descriptor rooted at /data/playhub. No API exposes paths or descriptors to JS.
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
bool is_hex_profile_dir(const std::string& name){
    if(name.size()!=8)return false;
    for(char c:name){
        if(!((c>='0'&&c<='9')||(c>='a'&&c<='f')||(c>='A'&&c<='F')))return false;
    }
    return true;
}
bool copy_file_readonly_locked(int src_dir,int dst_dir,const std::string& name,std::vector<unsigned char>& buf,
                               std::uint64_t& copied_bytes,std::uint64_t byte_limit,
                               std::chrono::steady_clock::time_point deadline,bool& hit_limit,bool& wrote_any){
    if(copied_bytes>=byte_limit||std::chrono::steady_clock::now()>=deadline){hit_limit=true;return false;}
    struct stat src_st{};
    if(fstatat(src_dir,name.c_str(),&src_st,AT_SYMLINK_NOFOLLOW)||!S_ISREG(src_st.st_mode)||src_st.st_nlink!=1||src_st.st_size<0)return false;
    if(static_cast<std::uint64_t>(src_st.st_size)>16ULL*1024*1024)return false;
    struct stat dst_st{};
    if(!fstatat(dst_dir,name.c_str(),&dst_st,AT_SYMLINK_NOFOLLOW))return false;
    if(copied_bytes+static_cast<std::uint64_t>(src_st.st_size)>byte_limit){hit_limit=true;return false;}
    FD sf(openat(src_dir,name.c_str(),O_RDONLY|O_NOFOLLOW|O_CLOEXEC));
    if(sf.value<0)return false;
    std::string tmp=name+".tmp";
    FD df(openat(dst_dir,tmp.c_str(),O_WRONLY|O_CREAT|O_TRUNC|O_NOFOLLOW|O_CLOEXEC,0600));
    if(df.value<0)return false;
    bool ok=true;
    std::uint64_t file_bytes=0;
    for(;;){
        if(std::chrono::steady_clock::now()>=deadline){hit_limit=true;ok=false;break;}
        auto r=read(sf.value,buf.data(),buf.size());
        if(r==0)break;
        if(r<0){ok=false;break;}
        ssize_t off=0;
        while(off<r){
            auto w=real_write(df.value,buf.data()+off,static_cast<size_t>(r-off));
            if(w<=0){ok=false;break;}
            off+=w;
        }
        if(!ok)break;
        file_bytes+=static_cast<std::uint64_t>(r);
        if(copied_bytes+file_bytes>byte_limit){hit_limit=true;ok=false;break;}
    }
    if(ok)ok=!fsync(df.value);
    if(ok)ok=!renameat(dst_dir,tmp.c_str(),dst_dir,name.c_str());
    if(ok){copied_bytes+=file_bytes;wrote_any=true;return true;}
    (void)unlinkat(dst_dir,tmp.c_str(),0);
    return false;
}
bool is_stale_update_cache_name(const std::string& name){
    std::string lower;lower.reserve(name.size());
    for(char c:name)lower.push_back((c>='A'&&c<='Z')?static_cast<char>(c-'A'+'a'):c);
    if(lower=="update")return true;
    if(lower.starts_with("update")&&lower.ends_with(".json"))return true;
    if(lower.ends_with("-update.json")||lower.ends_with("_update.json"))return true;
    if(lower=="release.json"||lower=="releases.json"||lower=="latest_release.json"||lower=="latest-release.json"||
       lower=="release_cache.json"||lower=="release-cache.json"||lower=="release_meta.json"||lower=="release-meta.json"||
       lower=="release_metadata.json"||lower=="release-metadata.json")return true;
    if(lower.starts_with(".trofy-update.")||lower.starts_with(".playhub-update."))return true;
    if(lower.ends_with(".exfat")||lower.ends_with(".exfat.part")||lower.ends_with(".exfat.ready")||lower.ends_with(".exfat.bak"))return true;
    return false;
}
void remove_dir_contents_locked(int dir_fd,int depth,bool& removed_any){
    if(depth>2)return;
    FD scan_fd(dup(dir_fd));
    DIR* dir=scan_fd.value>=0?fdopendir(scan_fd.value):nullptr;
    if(!dir)return;
    scan_fd.value=-1;
    std::vector<std::string> names;
    while(auto e=readdir(dir)){
        std::string n=e->d_name;
        if(n=="."||n=="..")continue;
        if(names.size()<1024)names.push_back(std::move(n));
    }
    closedir(dir);
    for(const auto& n:names){
        struct stat st{};
        if(fstatat(dir_fd,n.c_str(),&st,AT_SYMLINK_NOFOLLOW))continue;
        if(S_ISDIR(st.st_mode)){
            FD sub(openat(dir_fd,n.c_str(),O_RDONLY|O_DIRECTORY|O_NOFOLLOW|O_CLOEXEC));
            if(sub.value>=0)remove_dir_contents_locked(sub.value,depth+1,removed_any);
            if(!unlinkat(dir_fd,n.c_str(),AT_REMOVEDIR))removed_any=true;
        }else if(S_ISREG(st.st_mode)){
            if(!unlinkat(dir_fd,n.c_str(),0))removed_any=true;
        }
    }
}
void cleanup_stale_update_cache_locked(int playhub_fd){
    static std::uint64_t cleaned_dev=0,cleaned_ino=0;
    struct stat root_st{};
    if(fstat(playhub_fd,&root_st))return;
    const auto dev=static_cast<std::uint64_t>(root_st.st_dev);
    const auto ino=static_cast<std::uint64_t>(root_st.st_ino);
    if(cleaned_dev==dev&&cleaned_ino==ino)return;
    FD scan_fd(dup(playhub_fd));
    DIR* dir=scan_fd.value>=0?fdopendir(scan_fd.value):nullptr;
    if(!dir)return;
    scan_fd.value=-1;
    std::vector<std::string> names;
    while(auto e=readdir(dir)){
        std::string n=e->d_name;
        if(n=="."||n==".."||n=="owner"||n==".migrated_from_trofy")continue;
        if(names.size()<4096)names.push_back(std::move(n));
    }
    closedir(dir);
    bool removed_any=false;
    for(const auto& n:names){
        struct stat st{};
        if(fstatat(playhub_fd,n.c_str(),&st,AT_SYMLINK_NOFOLLOW))continue;
        if(n=="update"&&S_ISDIR(st.st_mode)){
            FD udir(openat(playhub_fd,n.c_str(),O_RDONLY|O_DIRECTORY|O_NOFOLLOW|O_CLOEXEC));
            if(udir.value>=0)remove_dir_contents_locked(udir.value,0,removed_any);
            if(!unlinkat(playhub_fd,n.c_str(),AT_REMOVEDIR))removed_any=true;
        }else if(is_stale_update_cache_name(n)&&S_ISREG(st.st_mode)){
            if(!unlinkat(playhub_fd,n.c_str(),0))removed_any=true;
        }else if(is_hex_profile_dir(n)&&S_ISDIR(st.st_mode)){
            FD pdir(openat(playhub_fd,n.c_str(),O_RDONLY|O_DIRECTORY|O_NOFOLLOW|O_CLOEXEC));
            if(pdir.value<0)continue;
            FD pscan_fd(dup(pdir.value));
            DIR* pscan=pscan_fd.value>=0?fdopendir(pscan_fd.value):nullptr;
            if(!pscan)continue;
            pscan_fd.value=-1;
            std::vector<std::string> pnames;
            while(auto pe=readdir(pscan)){
                std::string pn=pe->d_name;
                if(pn=="."||pn=="..")continue;
                if(is_stale_update_cache_name(pn)&&pnames.size()<256)pnames.push_back(std::move(pn));
            }
            closedir(pscan);
            bool profile_removed=false;
            for(const auto& pn:pnames){
                struct stat pst{};
                if(fstatat(pdir.value,pn.c_str(),&pst,AT_SYMLINK_NOFOLLOW))continue;
                if(pn=="update"&&S_ISDIR(pst.st_mode)){
                    FD udir(openat(pdir.value,pn.c_str(),O_RDONLY|O_DIRECTORY|O_NOFOLLOW|O_CLOEXEC));
                    if(udir.value>=0)remove_dir_contents_locked(udir.value,0,profile_removed);
                    if(!unlinkat(pdir.value,pn.c_str(),AT_REMOVEDIR))profile_removed=true;
                }else if(S_ISREG(pst.st_mode)){
                    if(!unlinkat(pdir.value,pn.c_str(),0))profile_removed=true;
                }
            }
            if(profile_removed){(void)fsync(pdir.value);removed_any=true;}
        }
    }
    if(removed_any)(void)fsync(playhub_fd);
    cleaned_dev=dev;cleaned_ino=ino;
}
void copy_dir_readonly_locked(int src_dir,int dst_dir,int depth,std::vector<unsigned char>& buf,
                              std::uint64_t& copied_bytes,std::uint64_t byte_limit,
                              std::chrono::steady_clock::time_point deadline,bool& hit_limit){
    if(depth>3||hit_limit||copied_bytes>=byte_limit||std::chrono::steady_clock::now()>=deadline){if(depth<=3)hit_limit=true;return;}
    FD scan_fd(dup(src_dir));
    DIR* dir=scan_fd.value>=0?fdopendir(scan_fd.value):nullptr;
    if(!dir)return;
    scan_fd.value=-1;
    std::vector<std::string> names;
    while(auto e=readdir(dir)){
        std::string n=e->d_name;
        if(n=="."||n==".."||(depth==0&&(n=="owner"||n==".migrated_from_trofy"))||n.ends_with(".tmp")||n.ends_with(".argb")||is_stale_update_cache_name(n))continue;
        if(names.size()<4096)names.push_back(std::move(n));
    }
    closedir(dir);
    bool wrote_any=false;
    for(const auto& n:names){
        if(hit_limit||copied_bytes>=byte_limit||std::chrono::steady_clock::now()>=deadline){hit_limit=true;break;}
        struct stat st{};
        if(fstatat(src_dir,n.c_str(),&st,AT_SYMLINK_NOFOLLOW))continue;
        if(S_ISDIR(st.st_mode)){
            if(mkdirat(dst_dir,n.c_str(),0700)&&errno!=EEXIST)continue;
            FD ssub(openat(src_dir,n.c_str(),O_RDONLY|O_DIRECTORY|O_NOFOLLOW|O_CLOEXEC));
            FD dsub(openat(dst_dir,n.c_str(),O_RDONLY|O_DIRECTORY|O_NOFOLLOW|O_CLOEXEC));
            if(ssub.value>=0&&dsub.value>=0)copy_dir_readonly_locked(ssub.value,dsub.value,depth+1,buf,copied_bytes,byte_limit,deadline,hit_limit);
        }else if(S_ISREG(st.st_mode)){
            (void)copy_file_readonly_locked(src_dir,dst_dir,n,buf,copied_bytes,byte_limit,deadline,hit_limit,wrote_any);
        }
    }
    if(wrote_any)(void)fsync(dst_dir);
}
void write_migration_marker_locked(int playhub_fd){
    constexpr char done[]="1\n";
    FD mf(openat(playhub_fd,".migrated_from_trofy",O_WRONLY|O_CREAT|O_EXCL|O_NOFOLLOW|O_CLOEXEC,0600));
    if(mf.value>=0){(void)real_write(mf.value,done,sizeof done-1);(void)fsync(mf.value);(void)fsync(playhub_fd);}
}
void migrate_from_legacy_trofy_locked(int data_fd,int playhub_fd,bool newly_created){
    struct stat st_done{};
    if(!newly_created&&fstatat(playhub_fd,".migrated_from_trofy",&st_done,AT_SYMLINK_NOFOLLOW)==0)return;
    FD legacy(openat(data_fd,"trofy",O_RDONLY|O_DIRECTORY|O_NOFOLLOW|O_CLOEXEC));
    if(legacy.value<0){
        write_migration_marker_locked(playhub_fd);
        return;
    }
    // Single heap buffer avoids stack growth; strict budget prevents blowing the 3s/5s helper deadline.
    constexpr std::uint64_t max_bytes=24ULL*1024*1024;
    const auto deadline=std::chrono::steady_clock::now()+std::chrono::milliseconds(900);
    std::vector<unsigned char> buf(65536);
    std::uint64_t copied=0;
    bool hit_limit=false,wrote_root=false;
    // Phase 1: Critical root JSON and profile metadata first so startup never stalls on artwork caches.
    for(const char* priority:{"preferences.json","custom_games.json","playtime_overrides.json",
                              "ps4_trophy_progress.json","wrapped_profile.json",
                              "wrapped_avatar.png","wrapped_avatar.jpg","portable_catalog_snapshot.json"}){
        (void)copy_file_readonly_locked(legacy.value,playhub_fd,priority,buf,copied,max_bytes,deadline,hit_limit,wrote_root);
        if(hit_limit)break;
    }
    if(wrote_root)(void)fsync(playhub_fd);
    // Phase 2: Per-profile preferences.json and index.json (skipping bulky re-generable *.argb caches).
    if(!hit_limit){
        FD scan_fd(dup(legacy.value));
        DIR* dir=scan_fd.value>=0?fdopendir(scan_fd.value):nullptr;
        if(dir){
            scan_fd.value=-1;
            std::vector<std::string> profiles;
            while(auto e=readdir(dir)){
                std::string n=e->d_name;
                if(is_hex_profile_dir(n)&&profiles.size()<64)profiles.push_back(std::move(n));
            }
            closedir(dir);
            for(const auto& p:profiles){
                if(hit_limit||std::chrono::steady_clock::now()>=deadline){hit_limit=true;break;}
                if(mkdirat(playhub_fd,p.c_str(),0700)&&errno!=EEXIST)continue;
                FD sp(openat(legacy.value,p.c_str(),O_RDONLY|O_DIRECTORY|O_NOFOLLOW|O_CLOEXEC));
                FD dp(openat(playhub_fd,p.c_str(),O_RDONLY|O_DIRECTORY|O_NOFOLLOW|O_CLOEXEC));
                if(sp.value<0||dp.value<0)continue;
                bool wrote_p=false;
                for(const char* pf:{"preferences.json","index.json"}){
                    (void)copy_file_readonly_locked(sp.value,dp.value,pf,buf,copied,max_bytes,deadline,hit_limit,wrote_p);
                    if(hit_limit)break;
                }
                if(wrote_p)(void)fsync(dp.value);
            }
        }
    }
    // Phase 3: Remaining user media/portable directories (still skipping *.argb, *.tmp, and update cache files).
    if(!hit_limit){
        for(const char* sub:{"custom_covers","custom_backgrounds","custom_gallery","portable_trophies","portable_covers"}){
            if(hit_limit||std::chrono::steady_clock::now()>=deadline){hit_limit=true;break;}
            struct stat st{};
            if(fstatat(legacy.value,sub,&st,AT_SYMLINK_NOFOLLOW)||!S_ISDIR(st.st_mode))continue;
            if(mkdirat(playhub_fd,sub,0700)&&errno!=EEXIST)continue;
            FD ss(openat(legacy.value,sub,O_RDONLY|O_DIRECTORY|O_NOFOLLOW|O_CLOEXEC));
            FD ds(openat(playhub_fd,sub,O_RDONLY|O_DIRECTORY|O_NOFOLLOW|O_CLOEXEC));
            if(ss.value>=0&&ds.value>=0)copy_dir_readonly_locked(ss.value,ds.value,1,buf,copied,max_bytes,deadline,hit_limit);
        }
    }
    if(!hit_limit)write_migration_marker_locked(playhub_fd);
}
int global_root(bool create){
#ifdef TROFY_STORE_TEST
    FD data(real_open(::trofy_store_test_root,O_RDONLY|O_DIRECTORY|O_NOFOLLOW|O_CLOEXEC));
#else
    FD data(real_open("/data",O_RDONLY|O_DIRECTORY|O_NOFOLLOW|O_CLOEXEC));
#endif
    if(data.value<0)return -1;
    bool made=false;if(create){if(!mkdirat(data.value,"playhub",0700))made=true;else if(errno!=EEXIST)return -1;}
    FD root(openat(data.value,"playhub",O_RDONLY|O_DIRECTORY|O_NOFOLLOW|O_CLOEXEC));if(root.value<0)return -1;
    constexpr char magic[]="TROFY-OWNED-STORE-1\n";
    if(made){FD marker(openat(root.value,"owner",O_WRONLY|O_CREAT|O_EXCL|O_NOFOLLOW|O_CLOEXEC,0600));if(marker.value<0||real_write(marker.value,magic,sizeof magic-1)!=sizeof magic-1||fsync(marker.value))return -1;}
    FD marker(openat(root.value,"owner",O_RDONLY|O_NOFOLLOW|O_CLOEXEC));char check[sizeof magic]{};
    struct stat marker_stat{};
    if(marker.value<0||fstat(marker.value,&marker_stat)||!S_ISREG(marker_stat.st_mode)||marker_stat.st_nlink!=1||read(marker.value,check,sizeof check)!=sizeof magic-1||memcmp(check,magic,sizeof magic-1)){errno=EPERM;return -1;}
    if(create){
        migrate_from_legacy_trofy_locked(data.value,root.value,made);
        cleanup_stale_update_cache_locked(root.value);
    }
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
bool valid_capture_link(const std::string& link){
    if(link.empty())return false;
    if(real_catalog_title(link))return true;
    constexpr const char* prefix="_QkVidEdt/";
    if(!link.starts_with(prefix))return false;
    auto seg=link.substr(10);
    if(seg.empty()||seg.size()>120||seg[0]=='.'||seg=="."||seg=="..")return false;
    if(seg.find('/')!=std::string::npos||seg.find('\\')!=std::string::npos||seg.find("..")!=std::string::npos)return false;
    for(unsigned char c:seg)if(c<0x20||c==0x7f)return false;
    return true;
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
    if(!valid_capture_link(linked_capture))linked_capture.clear();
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
namespace { void purge_legacy_thumb_cache_locked(); }
bool initialize_store(unsigned profile){std::lock_guard<std::mutex> lock(store_mutex);FD dir(directory(profile,true));if(dir.value>=0)purge_legacy_thumb_cache_locked();disk_diagnostic=dir.value>=0?"CACHE:DISK":"CACHE:UNAVAILABLE:"+std::to_string(errno);return dir.value>=0;}
const char* store_mode(){return disk_diagnostic.c_str();}
bool store_ready(){return true;}
int preferences_state(){return 0;}
void store_startup_failed(){}
void store_tick(){}
void store_stop(){}
std::string cached_catalog(unsigned profile){std::lock_guard<std::mutex> lock(store_mutex);auto j=catalog(profile);if(!j.is_object())return {};j["partial"]=true;j["fromCache"]=true;j["diagnostics"]=CatalogJson::array({"CACHE:AWAITING_REFRESH"});return j.dump();}
std::string public_catalog(const std::string& bytes){auto j=parse_catalog(bytes);if(!valid_catalog(j))return bytes;for(auto key:{"_activity","_activityRevision","_sessions","_store"})j.erase(key);for(auto& g:j["games"]){g.erase("sourceRevision");g.erase("trophyBinding");g.erase("customTitle");g.erase("coverFile");g.erase("backgroundFile");g.erase("trophyNpwrId");g.erase("linked_npwr");g.erase("linkedTitleId");}return j.dump();}
std::string update_catalog(unsigned profile,const std::string& fresh){
    std::lock_guard<std::mutex> lock(store_mutex);
    auto value=parse_catalog(fresh);
    auto old=catalog(profile);
    if(!valid_catalog(value)||value.value("mode","")=="unavailable"){
        if(valid_catalog(old)){old["partial"]=true;old["fromCache"]=true;old["diagnostics"]=CatalogJson::array({"CACHE:REFRESH_INVALID"});return old.dump();}
        return fresh;
    }
    auto merged=merge_catalog(old,value,profile);
    const bool is_media_page=value.contains("mediaCursor")||value.contains("mediaMore")||value.contains("mediaCountsComplete");
    auto disk=merged;
    if(is_media_page){
        std::set<std::string> game_ids;
        for(const auto& g:disk["games"])if(g.is_object()&&g.contains("id")&&g["id"].is_string())game_ids.insert(g["id"].get<std::string>());
        disk["memories"]=merge_recent_memories(
            valid_catalog(old)&&old.value("cacheProfile",0u)==profile&&old.contains("memories")?old["memories"]:CatalogJson::array(),
            value.contains("memories")?value["memories"]:CatalogJson::array(),
            game_ids,12);
    }
    remember_revisions(profile,disk);
    auto disk_bytes=disk.dump();
    auto bytes=is_media_page?merged.dump():disk_bytes;
    if(disk_bytes.size()>index_limit||!write_slot(profile,"index.json",disk_bytes.data(),disk_bytes.size())){
        merged["diagnostics"].push_back("CACHE:WRITE_UNAVAILABLE");
        return merged.dump();
    }
    return bytes;
}
void update_recent_memories(unsigned profile,const std::string& payload){
    std::lock_guard<std::mutex> lock(store_mutex);
    auto old=catalog(profile);
    if(!valid_catalog(old)||old.value("cacheProfile",0u)!=profile)return;
    auto parsed=parse_catalog(payload);
    if(!parsed.is_object())return;
    CatalogJson incoming=CatalogJson::array();
    if(parsed.contains("mediaIndex")&&parsed["mediaIndex"].is_object()){
        for(auto it=parsed["mediaIndex"].begin();it!=parsed["mediaIndex"].end();++it){
            if(!it.value().is_object()||!it.value().contains("memories")||!it.value()["memories"].is_array())continue;
            for(const auto& m:it.value()["memories"])incoming.push_back(m);
        }
    }else if(parsed.contains("memories")&&parsed["memories"].is_array()){
        incoming=parsed["memories"];
    }
    if(incoming.empty())return;
    std::set<std::string> game_ids;
    for(const auto& g:old["games"])if(g.is_object()&&g.contains("id")&&g["id"].is_string())game_ids.insert(g["id"].get<std::string>());
    auto next=merge_recent_memories(old.contains("memories")?old["memories"]:CatalogJson::array(),incoming,game_ids,12);
    if(old.contains("memories")&&old["memories"]==next)return;
    old["memories"]=std::move(next);
    auto bytes=old.dump();
    if(bytes.size()<=index_limit)(void)write_slot(profile,"index.json",bytes.data(),bytes.size());
}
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
CatalogJson read_ps4_progress_store_locked(){
    CatalogJson out={{"schemaVersion",1},{"updatedAt",now_iso_utc()},{"sets",CatalogJson::object()}};
    FD root(global_root(false));
    if(root.value<0)return out;
    auto bytes=read_fd_slot(root.value,"ps4_trophy_progress.json",custom_json_limit);
    if(bytes.empty())return out;
    auto parsed=CatalogJson::parse(bytes.begin(),bytes.end(),nullptr,false);
    if(!parsed.is_object()||!parsed.contains("sets")||!parsed["sets"].is_object())return out;
    for(auto it=parsed["sets"].begin();it!=parsed["sets"].end();++it){
        if(!valid_npwr_str(it.key())||!it.value().is_object())continue;
        CatalogJson earned_ids=CatalogJson::array();
        std::set<std::string> seen;
        if(it.value().contains("earnedIds")&&it.value()["earnedIds"].is_array()){
            for(const auto& v:it.value()["earnedIds"]){
                if(!v.is_string())continue;
                auto tid=v.get<std::string>();
                if(tid.size()==4&&tid.find_first_not_of("0123456789")==std::string::npos&&seen.insert(tid).second){
                    earned_ids.push_back(std::move(tid));
                }
            }
        }
        CatalogJson earned_at=CatalogJson::object();
        if(it.value().contains("earnedAt")&&it.value()["earnedAt"].is_object()){
            for(auto ait=it.value()["earnedAt"].begin();ait!=it.value()["earnedAt"].end();++ait){
                if(!seen.contains(ait.key())||!ait.value().is_string())continue;
                auto d=ait.value().get<std::string>();
                if(valid_iso_date(d)&&!d.empty())earned_at[ait.key()]=std::move(d);
            }
        }
        auto src=it.value().value("source",std::string("manual"));
        if(src!="manual"&&src!="db_upload")src="manual";
        out["sets"][it.key()]={
            {"source",std::move(src)},
            {"earnedIds",std::move(earned_ids)},
            {"earnedAt",std::move(earned_at)},
            {"updatedAt",it.value().value("updatedAt",std::string{})}
        };
    }
    if(parsed.contains("updatedAt")&&parsed["updatedAt"].is_string())out["updatedAt"]=parsed["updatedAt"];
    return out;
}
std::string load_ps4_progress_json(){
    std::lock_guard<std::mutex> lock(store_mutex);
    return read_ps4_progress_store_locked().dump(-1,' ',false,CatalogJson::error_handler_t::replace);
}
std::string ps4_progress_revision(){
    std::lock_guard<std::mutex> lock(store_mutex);
    FD root(global_root(false));
    if(root.value<0)return "absent";
    struct stat st{};
    if(fstatat(root.value,"ps4_trophy_progress.json",&st,AT_SYMLINK_NOFOLLOW)||!S_ISREG(st.st_mode)||st.st_nlink!=1)return "absent";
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
bool valid_portable_key(const std::string& k){
    if(k.empty()||k.size()>32||k[0]=='.'||k[0]=='-')return false;
    for(char c:k){
        if(!((c>='A'&&c<='Z')||(c>='a'&&c<='z')||(c>='0'&&c<='9')||c=='_'||c=='-'))return false;
    }
    return true;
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
    if(!linked_capture.empty()&&!valid_capture_link(linked_capture))return 400;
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
            if(!cap.empty()&&!valid_capture_link(cap))return 400;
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
int save_custom_gallery_image(const std::string& id,const unsigned char* bytes,std::size_t size,std::string& out_filename){
    if(!custom_catalog_title(id)||!bytes||!size)return 400;
    if(size>4*1024*1024)return 413;
    auto fmt=detect_image_format(bytes,size);
    if(fmt.empty())return 415;
    std::lock_guard<std::mutex> lock(store_mutex);
    auto store=read_custom_store_locked();
    bool exists=false;
    for(const auto& g:store["games"])if(g.is_object()&&g.value("id","")==id){exists=true;break;}
    if(!exists)return 404;
    FD root(global_root(true));
    if(root.value<0)return 500;
    if(mkdirat(root.value,"custom_gallery",0700)&&errno!=EEXIST)return 500;
    FD gal_root(openat(root.value,"custom_gallery",O_RDONLY|O_DIRECTORY|O_NOFOLLOW|O_CLOEXEC));
    if(gal_root.value<0)return 500;
    if(mkdirat(gal_root.value,id.c_str(),0700)&&errno!=EEXIST)return 500;
    FD gdir(openat(gal_root.value,id.c_str(),O_RDONLY|O_DIRECTORY|O_NOFOLLOW|O_CLOEXEC));
    if(gdir.value<0)return 500;
    const auto ts=static_cast<unsigned long long>(std::time(nullptr));
    std::string filename;
    for(unsigned seq=1;seq<=999;++seq){
        char buf[64]{};
        snprintf(buf,sizeof buf,"shot_%llu_%03u.%s",ts,seq,fmt.c_str());
        struct stat st{};
        if(fstatat(gdir.value,buf,&st,AT_SYMLINK_NOFOLLOW)&&errno==ENOENT){filename=buf;break;}
    }
    if(filename.empty())return 409;
    if(!write_fd_slot(gdir.value,filename,bytes,size,nullptr,0,64*1024*1024))return errno==ENOSPC?507:500;
    out_filename=filename;
    return 200;
}
bool write_ps4_progress_store_locked(CatalogJson& store){
    store["schemaVersion"]=1;
    store["updatedAt"]=now_iso_utc();
    auto bytes=store.dump(2,' ',false,CatalogJson::error_handler_t::replace);
    if(bytes.size()>custom_json_limit)return false;
    FD root(global_root(true));
    if(root.value<0)return false;
    return write_fd_slot(root.value,"ps4_trophy_progress.json",bytes.data(),bytes.size(),nullptr,0,disk_limit);
}
int save_ps4_progress_set(const std::string& npwr,const std::string& body_json,std::string& out_json){
    if(!valid_npwr_str(npwr))return 400;
    auto input=CatalogJson::parse(body_json,nullptr,false);
    if(!input.is_object())return 400;
    std::lock_guard<std::mutex> lock(store_mutex);
    auto store=read_ps4_progress_store_locked();
    if(input.contains("reset")&&input["reset"].is_boolean()&&input["reset"].get<bool>()){
        store["sets"].erase(npwr);
        if(!write_ps4_progress_store_locked(store))return 500;
        out_json=CatalogJson{{"npwrId",npwr},{"reset",true},{"earnedIds",CatalogJson::array()}}.dump(-1,' ',false,CatalogJson::error_handler_t::replace);
        return 200;
    }
    if(!input.contains("earnedIds")||!input["earnedIds"].is_array()||input["earnedIds"].size()>1000)return 400;
    CatalogJson earned_ids=CatalogJson::array();
    std::set<std::string> seen;
    for(const auto& v:input["earnedIds"]){
        if(!v.is_string())continue;
        auto tid=v.get<std::string>();
        if(tid.size()==4&&tid.find_first_not_of("0123456789")==std::string::npos&&seen.insert(tid).second){
            earned_ids.push_back(std::move(tid));
        }
    }
    CatalogJson earned_at=CatalogJson::object();
    if(input.contains("earnedAt")&&input["earnedAt"].is_object()){
        for(auto it=input["earnedAt"].begin();it!=input["earnedAt"].end();++it){
            if(!seen.contains(it.key())||!it.value().is_string())continue;
            auto d=it.value().get<std::string>();
            if(valid_iso_date(d)&&!d.empty())earned_at[it.key()]=std::move(d);
        }
    }
    auto src=input.value("source",std::string("manual"));
    if(src!="manual"&&src!="db_upload")src="manual";
    CatalogJson entry={
        {"source",std::move(src)},
        {"earnedIds",std::move(earned_ids)},
        {"earnedAt",std::move(earned_at)},
        {"updatedAt",now_iso_utc()}
    };
    store["sets"][npwr]=entry;
    if(!write_ps4_progress_store_locked(store))return 500;
    entry["npwrId"]=npwr;
    out_json=entry.dump(-1,' ',false,CatalogJson::error_handler_t::replace);
    return 200;
}
int write_ps4_import_temp(const unsigned char* bytes,std::size_t size,std::string& out_path){
    out_path.clear();
    if(!bytes||size<100||size>32*1024*1024)return 400;
    if(std::memcmp(bytes,"SQLite format 3",16)!=0)return 415;
    std::lock_guard<std::mutex> lock(store_mutex);
    FD root(global_root(true));
    if(root.value<0)return 500;
    if(!write_fd_slot(root.value,".ps4_import_tmp.db",bytes,size,nullptr,0,disk_limit))return errno==ENOSPC?507:500;
#ifdef TROFY_STORE_TEST
    out_path=std::string(::trofy_store_test_root)+"/playhub/.ps4_import_tmp.db";
#else
    out_path="/data/playhub/.ps4_import_tmp.db";
#endif
    return 200;
}
void remove_ps4_import_temp(){
    std::lock_guard<std::mutex> lock(store_mutex);
    FD root(global_root(false));
    if(root.value>=0)(void)unlinkat(root.value,".ps4_import_tmp.db",0);
}
bool valid_theme_id(const std::string& id){
    static constexpr const char* themes[]={"blue","oled","crimson","gold","cyber","nordic","emerald","sakura","ps2","frost"};
    for(const char* t:themes)if(id==t)return true;
    return false;
}
bool valid_theme_mode(const std::string& mode){
    return mode=="dark"||mode=="light";
}
bool valid_ui_layout(const std::string& v){
    static constexpr const char* layouts[]={"classic","horizon","switch","steamdeck","xmb_split","bento","cinema","trophy_hunter","collectors_wall","compact_list"};
    for(const char* l:layouts)if(v==l)return true;
    return false;
}
bool valid_playtime_format(const std::string& v){
    return v=="human"||v=="exact";
}
bool valid_card_shape(const std::string& v){
    return v=="rounded"||v=="sharp";
}
bool valid_cover_stats_mode(const std::string& v){
    return v=="always"||v=="focus";
}
CatalogJson read_global_prefs_locked(){
    CatalogJson out={
        {"theme","blue"},
        {"themeMode","dark"},
        {"includeAllProfiles",true},
        {"uiLayout","classic"},
        {"playtimeFormat","human"},
        {"cardShape","rounded"},
        {"coverStatsMode","always"},
        {"updatedAt",now_iso_utc()}
    };
    FD root(global_root(false));
    if(root.value<0)return out;
    auto bytes=read_fd_slot(root.value,"preferences.json",16384);
    if(bytes.empty())return out;
    auto parsed=CatalogJson::parse(bytes.begin(),bytes.end(),nullptr,false);
    if(!parsed.is_object())return out;
    std::string theme="blue";
    if(parsed.contains("theme")&&parsed["theme"].is_string()){
        auto t=parsed["theme"].get<std::string>();
        if(valid_theme_id(t)){theme=t;out["theme"]=t;}
    }
    if(parsed.contains("themeMode")&&parsed["themeMode"].is_string()){
        auto m=parsed["themeMode"].get<std::string>();
        if(valid_theme_mode(m))out["themeMode"]=m;
    }else if(theme=="frost"){
        out["themeMode"]="light";
    }
    if(parsed.contains("includeAllProfiles")&&parsed["includeAllProfiles"].is_boolean()){
        out["includeAllProfiles"]=parsed["includeAllProfiles"].get<bool>();
    }
    if(parsed.contains("uiLayout")&&parsed["uiLayout"].is_string()){
        auto v=parsed["uiLayout"].get<std::string>();
        if(valid_ui_layout(v))out["uiLayout"]=v;
    }
    if(parsed.contains("playtimeFormat")&&parsed["playtimeFormat"].is_string()){
        auto v=parsed["playtimeFormat"].get<std::string>();
        if(valid_playtime_format(v))out["playtimeFormat"]=v;
    }
    if(parsed.contains("cardShape")&&parsed["cardShape"].is_string()){
        auto v=parsed["cardShape"].get<std::string>();
        if(valid_card_shape(v))out["cardShape"]=v;
    }
    if(parsed.contains("coverStatsMode")&&parsed["coverStatsMode"].is_string()){
        auto v=parsed["coverStatsMode"].get<std::string>();
        if(valid_cover_stats_mode(v))out["coverStatsMode"]=v;
    }
    if(parsed.contains("updatedAt")&&parsed["updatedAt"].is_string())out["updatedAt"]=parsed["updatedAt"];
    return out;
}
bool write_global_prefs_locked(CatalogJson& prefs){
    prefs["updatedAt"]=now_iso_utc();
    auto bytes=prefs.dump(2,' ',false,CatalogJson::error_handler_t::replace);
    if(bytes.size()>16384)return false;
    FD root(global_root(true));
    if(root.value<0)return false;
    return write_fd_slot(root.value,"preferences.json",bytes.data(),bytes.size(),nullptr,0,disk_limit);
}
std::string load_global_preferences_json(){
    std::lock_guard<std::mutex> lock(store_mutex);
    return read_global_prefs_locked().dump(-1,' ',false,CatalogJson::error_handler_t::replace);
}
int save_global_preferences(unsigned profile,const std::string& body_json,std::string& out_json){
    auto input=CatalogJson::parse(body_json,nullptr,false);
    if(!input.is_object())return 400;
    std::lock_guard<std::mutex> lock(store_mutex);
    auto prefs=read_global_prefs_locked();
    if(input.contains("theme")&&input["theme"].is_string()){
        auto t=input["theme"].get<std::string>();
        if(!valid_theme_id(t))return 400;
        prefs["theme"]=t;
    }
    if(input.contains("themeMode")&&input["themeMode"].is_string()){
        auto m=input["themeMode"].get<std::string>();
        if(!valid_theme_mode(m))return 400;
        prefs["themeMode"]=m;
    }
    if(input.contains("includeAllProfiles")&&input["includeAllProfiles"].is_boolean()){
        prefs["includeAllProfiles"]=input["includeAllProfiles"].get<bool>();
    }
    if(input.contains("uiLayout")&&input["uiLayout"].is_string()){
        auto v=input["uiLayout"].get<std::string>();
        if(!valid_ui_layout(v))return 400;
        prefs["uiLayout"]=v;
    }
    if(input.contains("playtimeFormat")&&input["playtimeFormat"].is_string()){
        auto v=input["playtimeFormat"].get<std::string>();
        if(!valid_playtime_format(v))return 400;
        prefs["playtimeFormat"]=v;
    }
    if(input.contains("cardShape")&&input["cardShape"].is_string()){
        auto v=input["cardShape"].get<std::string>();
        if(!valid_card_shape(v))return 400;
        prefs["cardShape"]=v;
    }
    if(input.contains("coverStatsMode")&&input["coverStatsMode"].is_string()){
        auto v=input["coverStatsMode"].get<std::string>();
        if(!valid_cover_stats_mode(v))return 400;
        prefs["coverStatsMode"]=v;
    }
    if(!write_global_prefs_locked(prefs))return 500;
    // Also mirror shared display preferences into the active profile preferences if present so TV UI picks it up live.
    auto pbytes=read_slot(profile,"preferences.json",4096);
    if(!pbytes.empty()){
        auto pp=CatalogJson::parse(pbytes.begin(),pbytes.end(),nullptr,false);
        if(pp.is_object()){
            pp["theme"]=prefs["theme"];
            pp["themeMode"]=prefs["themeMode"];
            pp["includeAllProfiles"]=prefs["includeAllProfiles"];
            pp["uiLayout"]=prefs["uiLayout"];
            pp["playtimeFormat"]=prefs["playtimeFormat"];
            pp["cardShape"]=prefs["cardShape"];
            pp["coverStatsMode"]=prefs["coverStatsMode"];
            auto dumped=pp.dump();
            if(dumped.size()<=4096)(void)write_slot(profile,"preferences.json",dumped.data(),dumped.size());
        }
    }
    out_json=prefs.dump(-1,' ',false,CatalogJson::error_handler_t::replace);
    return 200;
}
CatalogJson read_wrapped_profile_locked(){
    CatalogJson out={{"displayName",""},{"avatarFile",""},{"updatedAt",now_iso_utc()}};
    FD root(global_root(false));
    if(root.value<0)return out;
    auto bytes=read_fd_slot(root.value,"wrapped_profile.json",16384);
    if(bytes.empty())return out;
    auto parsed=CatalogJson::parse(bytes.begin(),bytes.end(),nullptr,false);
    if(!parsed.is_object())return out;
    out["displayName"]=clean_text(parsed.value("displayName",std::string{}),48);
    auto af=parsed.value("avatarFile",std::string{});
    if(af=="wrapped_avatar.png"||af=="wrapped_avatar.jpg")out["avatarFile"]=af;
    if(parsed.contains("updatedAt")&&parsed["updatedAt"].is_string())out["updatedAt"]=parsed["updatedAt"];
    return out;
}
bool write_wrapped_profile_locked(CatalogJson& profile){
    profile["updatedAt"]=now_iso_utc();
    auto bytes=profile.dump(2,' ',false,CatalogJson::error_handler_t::replace);
    if(bytes.size()>16384)return false;
    FD root(global_root(true));
    if(root.value<0)return false;
    return write_fd_slot(root.value,"wrapped_profile.json",bytes.data(),bytes.size(),nullptr,0,disk_limit);
}
std::string load_wrapped_profile_json(){
    std::lock_guard<std::mutex> lock(store_mutex);
    return read_wrapped_profile_locked().dump(-1,' ',false,CatalogJson::error_handler_t::replace);
}
int save_wrapped_profile(const std::string& body_json,std::string& out_json){
    auto input=CatalogJson::parse(body_json,nullptr,false);
    if(!input.is_object())return 400;
    std::lock_guard<std::mutex> lock(store_mutex);
    auto wp=read_wrapped_profile_locked();
    if(input.contains("displayName")&&input["displayName"].is_string()){
        wp["displayName"]=clean_text(input["displayName"].get<std::string>(),48);
    }
    if(input.contains("clearAvatar")&&input["clearAvatar"].is_boolean()&&input["clearAvatar"].get<bool>()){
        FD root(global_root(false));
        if(root.value>=0){
            (void)unlinkat(root.value,"wrapped_avatar.png",0);
            (void)unlinkat(root.value,"wrapped_avatar.jpg",0);
        }
        wp["avatarFile"]="";
    }
    if(!write_wrapped_profile_locked(wp))return 500;
    out_json=wp.dump(-1,' ',false,CatalogJson::error_handler_t::replace);
    return 200;
}
int save_wrapped_avatar(const unsigned char* bytes,std::size_t size,std::string& out_filename){
    if(!bytes||!size)return 400;
    if(size>custom_media_upload_limit)return 413;
    auto fmt=detect_image_format(bytes,size);
    if(fmt.empty())return 415;
    std::lock_guard<std::mutex> lock(store_mutex);
    FD root(global_root(true));
    if(root.value<0)return 500;
    const std::string filename=fmt=="png"?"wrapped_avatar.png":"wrapped_avatar.jpg";
    const std::string other=fmt=="png"?"wrapped_avatar.jpg":"wrapped_avatar.png";
    if(!write_fd_slot(root.value,filename,bytes,size,nullptr,0,disk_limit))return errno==ENOSPC?507:500;
    (void)unlinkat(root.value,other.c_str(),0);
    auto wp=read_wrapped_profile_locked();
    wp["avatarFile"]=filename;
    if(!write_wrapped_profile_locked(wp))return 500;
    out_filename=filename;
    return 200;
}
bool read_wrapped_avatar(std::vector<unsigned char>& out_bytes,std::string& out_format,std::string& out_rev){
    out_bytes.clear();out_format.clear();out_rev.clear();
    std::lock_guard<std::mutex> lock(store_mutex);
    FD root(global_root(false));
    if(root.value<0)return false;
    for(const char* name:{"wrapped_avatar.png","wrapped_avatar.jpg"}){
        auto b=read_fd_slot(root.value,name,custom_media_disk_limit,&out_rev);
        if(!b.empty()){
            auto fmt=detect_image_format(b.data(),b.size());
            if(!fmt.empty()){out_bytes=std::move(b);out_format=std::move(fmt);return true;}
        }
    }
    return false;
}
#endif
std::string profile_avatar_key(unsigned profile){
    char buf[9]{};
    std::snprintf(buf,sizeof buf,"%08x",profile);
    return buf;
}
bool valid_profile_key(const std::string& key){
    if(key.empty()||key.size()>32||key[0]=='.'||key=="."||key=="..")return false;
    for(unsigned char c:key){
        const bool ok=(c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||c=='_'||c=='-';
        if(!ok)return false;
    }
    return true;
}
#ifdef TROFY_DISK_HELPER
namespace {
int profile_avatars_dir(bool create){
    FD root(global_root(create));
    if(root.value<0)return -1;
    if(create&&mkdirat(root.value,"profile_avatars",0700)&&errno!=EEXIST)return -1;
    return openat(root.value,"profile_avatars",O_RDONLY|O_DIRECTORY|O_NOFOLLOW|O_CLOEXEC);
}
std::string format_stat_rev(const char* name,const struct stat& st){
    return std::string(name)+"|"+std::to_string(st.st_ino)+"|"+std::to_string(st.st_size)
        +"|"+std::to_string(static_cast<std::int64_t>(st.st_mtim.tv_sec))+"."+std::to_string(static_cast<std::int64_t>(st.st_mtim.tv_nsec));
}
}
int save_profile_avatar(const std::string& profile_key,const unsigned char* bytes,std::size_t size,std::string& out_filename,std::string& out_rev){
    out_filename.clear();out_rev.clear();
    if(!valid_profile_key(profile_key))return 400;
    if(!bytes||!size)return 400;
    constexpr std::size_t avatar_upload_limit=2*1024*1024;
    if(size>avatar_upload_limit)return 413;
    auto fmt=detect_image_format(bytes,size);
    if(fmt.empty())return 415;
    std::lock_guard<std::mutex> lock(store_mutex);
    FD dir(profile_avatars_dir(true));
    if(dir.value<0)return 500;
    const std::string ext=fmt=="png"?"png":"jpg";
    const std::string other_ext=fmt=="png"?"jpg":"png";
    const std::string filename=profile_key+"."+ext;
    const std::string other=profile_key+"."+other_ext;
    if(!write_fd_slot(dir.value,filename,bytes,size,nullptr,0,disk_limit))return errno==ENOSPC?507:500;
    (void)unlinkat(dir.value,other.c_str(),0);
    struct stat st{};
    if(!fstatat(dir.value,filename.c_str(),&st,AT_SYMLINK_NOFOLLOW)&&S_ISREG(st.st_mode)){
        out_rev=format_stat_rev(filename.c_str(),st);
    }
    out_filename=filename;
    return 200;
}
bool read_profile_avatar(const std::string& profile_key,std::vector<unsigned char>& out_bytes,std::string& out_format,std::string& out_rev){
    out_bytes.clear();out_format.clear();out_rev.clear();
    if(!valid_profile_key(profile_key))return false;
    std::lock_guard<std::mutex> lock(store_mutex);
    FD dir(profile_avatars_dir(false));
    if(dir.value<0)return false;
    for(const char* ext:{"jpg","png"}){
        const std::string name=profile_key+"."+ext;
        std::string rev;
        auto b=read_fd_slot(dir.value,name,custom_media_disk_limit,&rev);
        if(!b.empty()){
            auto fmt=detect_image_format(b.data(),b.size());
            if(!fmt.empty()){
                struct stat st{};
                if(!fstatat(dir.value,name.c_str(),&st,AT_SYMLINK_NOFOLLOW)&&S_ISREG(st.st_mode)){
                    out_rev=format_stat_rev(name.c_str(),st);
                }else{
                    out_rev=name+"|"+rev;
                }
                out_bytes=std::move(b);
                out_format=std::move(fmt);
                return true;
            }
        }
    }
    return false;
}
int delete_profile_avatar(const std::string& profile_key){
    if(!valid_profile_key(profile_key))return 400;
    std::lock_guard<std::mutex> lock(store_mutex);
    FD dir(profile_avatars_dir(false));
    if(dir.value<0)return 200;
    for(const char* ext:{"jpg","png"}){
        const std::string name=profile_key+"."+ext;
        if(unlinkat(dir.value,name.c_str(),0)&&errno!=ENOENT)return 500;
    }
    return 200;
}
std::string profile_avatar_revision(const std::string& profile_key){
    if(!valid_profile_key(profile_key))return {};
    std::lock_guard<std::mutex> lock(store_mutex);
    FD dir(profile_avatars_dir(false));
    if(dir.value<0)return {};
    for(const char* ext:{"jpg","png"}){
        const std::string name=profile_key+"."+ext;
        struct stat st{};
        if(!fstatat(dir.value,name.c_str(),&st,AT_SYMLINK_NOFOLLOW)&&S_ISREG(st.st_mode)&&st.st_nlink==1&&st.st_size>0){
            return format_stat_rev(name.c_str(),st);
        }
    }
    return {};
}
#endif
#ifdef TROFY_WEB_HELPER
bool valid_portable_cover_name(const std::string& n){
    auto dot=n.rfind('.');
    if(dot==std::string::npos||dot==0||dot==n.size()-1)return false;
    auto ext=n.substr(dot+1);
    if(ext!="jpg"&&ext!="jpeg"&&ext!="png"&&ext!="webp")return false;
    return valid_portable_key(n.substr(0,dot));
}
bool valid_backup_rel_path(const std::string& p){
    if(p.empty()||p.size()>140||p[0]=='/'||p[0]=='.'||p.find("..")!=std::string::npos||p.find('\\')!=std::string::npos)return false;
    if(p=="custom_games.json"||p=="playtime_overrides.json"||p=="ps4_trophy_progress.json"||p=="preferences.json"
       ||p=="wrapped_profile.json"||p=="wrapped_avatar.png"||p=="wrapped_avatar.jpg"
       ||p=="profile_preferences.json"||p=="portable_catalog_snapshot.json")return true;
    if(p.starts_with("custom_covers/")){
        return valid_custom_image_name(p.substr(14));
    }
    if(p.starts_with("custom_backgrounds/")){
        return valid_custom_image_name(p.substr(19));
    }
    if(p.starts_with("custom_gallery/")){
        auto rest=p.substr(15);
        auto slash=rest.find('/');
        if(slash!=9||rest.find('/',slash+1)!=std::string::npos)return false;
        return custom_catalog_title(rest.substr(0,9))&&valid_custom_image_name(rest.substr(10));
    }
    if(p.starts_with("portable_trophies/")){
        auto name=p.substr(18);
        if(!name.ends_with(".json"))return false;
        return valid_portable_key(name.substr(0,name.size()-5));
    }
    if(p.starts_with("portable_covers/")){
        return valid_portable_cover_name(p.substr(16));
    }
    if(p.starts_with("profile_avatars/")){
        auto name=p.substr(16);
        auto dot=name.rfind('.');
        if(dot==std::string::npos||dot==0||dot==name.size()-1)return false;
        auto ext=name.substr(dot+1);
        return (ext=="jpg"||ext=="png")&&valid_profile_key(name.substr(0,dot));
    }
    return false;
}
bool collect_backup_files(unsigned profile,std::vector<BackupFileEntry>& out_files){
    out_files.clear();
    std::lock_guard<std::mutex> lock(store_mutex);
    FD root(global_root(false));
    if(root.value<0)return true;
    std::size_t total_bytes=0;
    constexpr std::size_t max_total=56*1024*1024;
    auto push_from_dir=[&](int dir_fd,const std::string& disk_name,const std::string& archive_path,std::size_t max_sz){
        auto b=read_fd_slot(dir_fd,disk_name,max_sz);
        if(!b.empty()&&total_bytes+b.size()<=max_total){
            total_bytes+=b.size();
            out_files.push_back({archive_path,std::move(b)});
        }
    };
    for(const char* name:{"custom_games.json","playtime_overrides.json","ps4_trophy_progress.json","preferences.json","wrapped_profile.json"}){
        push_from_dir(root.value,name,name,custom_json_limit);
    }
    for(const char* name:{"wrapped_avatar.png","wrapped_avatar.jpg"}){
        push_from_dir(root.value,name,name,custom_media_disk_limit);
    }
    {
        FD pdir(directory(profile,false));
        if(pdir.value>=0)push_from_dir(pdir.value,"preferences.json","profile_preferences.json",4096);
    }
    for(const char* img_dir:{"custom_covers","custom_backgrounds"}){
        FD cdir(openat(root.value,img_dir,O_RDONLY|O_DIRECTORY|O_NOFOLLOW|O_CLOEXEC));
        if(cdir.value>=0){
            FD scan_fd(dup(cdir.value));
            DIR* dir=scan_fd.value>=0?fdopendir(scan_fd.value):nullptr;
            if(dir){
                scan_fd.value=-1;
                std::vector<std::string> names;
                while(auto e=readdir(dir)){
                    std::string n=e->d_name;
                    if(valid_custom_image_name(n))names.push_back(std::move(n));
                }
                closedir(dir);
                std::sort(names.begin(),names.end());
                for(const auto& n:names)push_from_dir(cdir.value,n,std::string(img_dir)+"/"+n,custom_media_disk_limit);
            }
        }
    }
    {
        FD avdir(openat(root.value,"profile_avatars",O_RDONLY|O_DIRECTORY|O_NOFOLLOW|O_CLOEXEC));
        if(avdir.value>=0){
            FD scan_fd(dup(avdir.value));
            DIR* dir=scan_fd.value>=0?fdopendir(scan_fd.value):nullptr;
            if(dir){
                scan_fd.value=-1;
                std::vector<std::string> names;
                while(auto e=readdir(dir)){
                    std::string n=e->d_name;
                    auto dot=n.rfind('.');
                    if(dot!=std::string::npos&&dot>0&&dot<n.size()-1){
                        auto ext=n.substr(dot+1);
                        if((ext=="jpg"||ext=="png")&&valid_profile_key(n.substr(0,dot)))names.push_back(std::move(n));
                    }
                }
                closedir(dir);
                std::sort(names.begin(),names.end());
                for(const auto& n:names)push_from_dir(avdir.value,n,"profile_avatars/"+n,custom_media_disk_limit);
            }
        }
    }
    {
        FD gal(openat(root.value,"custom_gallery",O_RDONLY|O_DIRECTORY|O_NOFOLLOW|O_CLOEXEC));
        if(gal.value>=0){
            FD scan_fd(dup(gal.value));
            DIR* dir=scan_fd.value>=0?fdopendir(scan_fd.value):nullptr;
            if(dir){
                scan_fd.value=-1;
                std::vector<std::string> cids;
                while(auto e=readdir(dir)){
                    std::string cid=e->d_name;
                    if(custom_catalog_title(cid))cids.push_back(std::move(cid));
                }
                closedir(dir);
                std::sort(cids.begin(),cids.end());
                for(const auto& cid:cids){
                    FD sub(openat(gal.value,cid.c_str(),O_RDONLY|O_DIRECTORY|O_NOFOLLOW|O_CLOEXEC));
                    if(sub.value<0)continue;
                    FD sfd(dup(sub.value));
                    DIR* sdir=sfd.value>=0?fdopendir(sfd.value):nullptr;
                    if(!sdir)continue;
                    sfd.value=-1;
                    std::vector<std::string> names;
                    while(auto e=readdir(sdir)){
                        std::string n=e->d_name;
                        if(valid_custom_image_name(n))names.push_back(std::move(n));
                    }
                    closedir(sdir);
                    std::sort(names.begin(),names.end());
                    for(const auto& n:names)push_from_dir(sub.value,n,"custom_gallery/"+cid+"/"+n,custom_media_disk_limit);
                }
            }
        }
    }
    return true;
}
void save_safety_snapshot_locked(int root_fd){
    if(mkdirat(root_fd,".backup_snapshot",0700)&&errno!=EEXIST)return;
    FD snap(openat(root_fd,".backup_snapshot",O_RDONLY|O_DIRECTORY|O_NOFOLLOW|O_CLOEXEC));
    if(snap.value<0)return;
    for(const char* name:{"custom_games.json","playtime_overrides.json","ps4_trophy_progress.json","preferences.json","wrapped_profile.json","portable_catalog_snapshot.json"}){
        auto b=read_fd_slot(root_fd,name,2*1024*1024);
        if(!b.empty())(void)write_fd_slot(snap.value,name,b.data(),b.size(),nullptr,0,16*1024*1024);
    }
}
void clear_dir_images_locked(int dir_fd){
    FD scan_fd(dup(dir_fd));
    DIR* dir=scan_fd.value>=0?fdopendir(scan_fd.value):nullptr;
    if(!dir)return;
    scan_fd.value=-1;
    std::vector<std::string> names;
    while(auto e=readdir(dir)){
        std::string n=e->d_name;
        if(n!="."&&n!=".."&&valid_custom_image_name(n))names.push_back(std::move(n));
    }
    closedir(dir);
    for(const auto& n:names)(void)unlinkat(dir_fd,n.c_str(),0);
}
void clear_dir_matching_locked(int dir_fd,bool json_only){
    FD scan_fd(dup(dir_fd));
    DIR* dir=scan_fd.value>=0?fdopendir(scan_fd.value):nullptr;
    if(!dir)return;
    scan_fd.value=-1;
    std::vector<std::string> names;
    while(auto e=readdir(dir)){
        std::string n=e->d_name;
        if(n=="."||n=="..")continue;
        const bool ok=json_only?(n.ends_with(".json")&&valid_portable_key(n.substr(0,n.size()-5))):valid_portable_cover_name(n);
        if(ok)names.push_back(std::move(n));
    }
    closedir(dir);
    for(const auto& n:names)(void)unlinkat(dir_fd,n.c_str(),0);
}
int apply_backup_files(unsigned profile,const std::vector<BackupFileEntry>& files,bool replace_mode,std::string& out_summary_json){
    for(const auto& f:files){
        if(!valid_backup_rel_path(f.path)||f.bytes.empty()||f.bytes.size()>custom_media_disk_limit)return 400;
    }
    std::lock_guard<std::mutex> lock(store_mutex);
    FD root(global_root(true));
    if(root.value<0)return 500;
    save_safety_snapshot_locked(root.value);

    unsigned added_games=0,added_overrides=0,restored_files=0,skipped_files=0;
    auto find_file=[&](const std::string& p)->const BackupFileEntry*{
        for(const auto& f:files)if(f.path==p)return &f;
        return nullptr;
    };

    if(replace_mode){
        if(mkdirat(root.value,"custom_covers",0700)&&errno!=EEXIST)return 500;
        FD cdir(openat(root.value,"custom_covers",O_RDONLY|O_DIRECTORY|O_NOFOLLOW|O_CLOEXEC));
        if(cdir.value>=0)clear_dir_images_locked(cdir.value);
        FD bdir(openat(root.value,"custom_backgrounds",O_RDONLY|O_DIRECTORY|O_NOFOLLOW|O_CLOEXEC));
        if(bdir.value>=0)clear_dir_images_locked(bdir.value);
        FD gal(openat(root.value,"custom_gallery",O_RDONLY|O_DIRECTORY|O_NOFOLLOW|O_CLOEXEC));
        if(gal.value>=0){
            FD gscan(dup(gal.value));
            DIR* dir=gscan.value>=0?fdopendir(gscan.value):nullptr;
            if(dir){
                gscan.value=-1;
                std::vector<std::string> cids;
                while(auto e=readdir(dir)){std::string cid=e->d_name;if(custom_catalog_title(cid))cids.push_back(cid);}
                closedir(dir);
                for(const auto& cid:cids){
                    FD sub(openat(gal.value,cid.c_str(),O_RDONLY|O_DIRECTORY|O_NOFOLLOW|O_CLOEXEC));
                    if(sub.value>=0)clear_dir_images_locked(sub.value);
                }
            }
        }
        FD ptdir(openat(root.value,"portable_trophies",O_RDONLY|O_DIRECTORY|O_NOFOLLOW|O_CLOEXEC));
        if(ptdir.value>=0)clear_dir_matching_locked(ptdir.value,true);
        FD pcdir(openat(root.value,"portable_covers",O_RDONLY|O_DIRECTORY|O_NOFOLLOW|O_CLOEXEC));
        if(pcdir.value>=0)clear_dir_matching_locked(pcdir.value,false);
        (void)unlinkat(root.value,"wrapped_avatar.png",0);
        (void)unlinkat(root.value,"wrapped_avatar.jpg",0);
    }

    // 1. custom_games.json
    if(auto* cf=find_file("custom_games.json")){
        auto incoming=CatalogJson::parse(cf->bytes.begin(),cf->bytes.end(),nullptr,false);
        if(incoming.is_object()&&incoming.contains("games")&&incoming["games"].is_array()){
            CatalogJson target=replace_mode?CatalogJson{{"schemaVersion",1},{"updatedAt",now_iso_utc()},{"games",CatalogJson::array()}}:read_custom_store_locked();
            std::set<std::string> existing;
            for(const auto& g:target["games"])existing.insert(g.value("id",""));
            unsigned idx=static_cast<unsigned>(target["games"].size());
            for(const auto& item:incoming["games"]){
                if(target["games"].size()>=custom_games_max)break;
                auto norm=normalize_custom_entry(item,idx++);
                if(norm.is_null()||!norm.is_object())continue;
                auto gid=norm.value("id","");
                if(existing.contains(gid)){++skipped_files;continue;}
                existing.insert(gid);
                target["games"].push_back(std::move(norm));
                ++added_games;
            }
            if(!write_custom_store_locked(target))return 500;
            ++restored_files;
        }
    }

    // 2. playtime_overrides.json
    if(auto* pf=find_file("playtime_overrides.json")){
        auto incoming=CatalogJson::parse(pf->bytes.begin(),pf->bytes.end(),nullptr,false);
        if(incoming.is_object()&&incoming.contains("overrides")&&incoming["overrides"].is_object()){
            CatalogJson target=replace_mode?CatalogJson{{"schemaVersion",1},{"updatedAt",now_iso_utc()},{"overrides",CatalogJson::object()}}:read_playtime_store_locked();
            for(auto it=incoming["overrides"].begin();it!=incoming["overrides"].end();++it){
                if(!real_catalog_title(it.key())||!it.value().is_object()||!it.value().contains("minutes")||!it.value()["minutes"].is_number_integer())continue;
                if(!replace_mode&&target["overrides"].contains(it.key()))continue;
                auto m=it.value()["minutes"].get<std::int64_t>();
                if(m<0||m>6000000)continue;
                target["overrides"][it.key()]={{"minutes",m},{"hours",m/60},{"extraMinutes",m%60},{"updatedAt",it.value().value("updatedAt",now_iso_utc())}};
                ++added_overrides;
            }
            if(!write_playtime_store_locked(target))return 500;
            ++restored_files;
        }
    }

    // 2b. ps4_trophy_progress.json
    if(auto* psf=find_file("ps4_trophy_progress.json")){
        auto incoming=CatalogJson::parse(psf->bytes.begin(),psf->bytes.end(),nullptr,false);
        if(incoming.is_object()&&incoming.contains("sets")&&incoming["sets"].is_object()){
            CatalogJson target=replace_mode?CatalogJson{{"schemaVersion",1},{"updatedAt",now_iso_utc()},{"sets",CatalogJson::object()}}:read_ps4_progress_store_locked();
            for(auto it=incoming["sets"].begin();it!=incoming["sets"].end();++it){
                if(!valid_npwr_str(it.key())||!it.value().is_object())continue;
                if(!replace_mode&&target["sets"].contains(it.key()))continue;
                target["sets"][it.key()]=it.value();
            }
            if(!write_ps4_progress_store_locked(target))return 500;
            ++restored_files;
        }
    }

    // 2c. portable_catalog_snapshot.json (v2 cross-PS5 native game snapshot)
    if(auto* snf=find_file("portable_catalog_snapshot.json")){
        auto incoming=CatalogJson::parse(snf->bytes.begin(),snf->bytes.end(),nullptr,false);
        if(incoming.is_object()&&incoming.contains("games")&&incoming["games"].is_array()&&snf->bytes.size()<=2*1024*1024){
            CatalogJson target={{"schemaVersion",2},{"updatedAt",now_iso_utc()},{"games",CatalogJson::array()}};
            std::set<std::string> seen;
            if(!replace_mode){
                auto existing_bytes=read_fd_slot(root.value,"portable_catalog_snapshot.json",2*1024*1024);
                auto cur=existing_bytes.empty()?CatalogJson{}:CatalogJson::parse(existing_bytes.begin(),existing_bytes.end(),nullptr,false);
                if(cur.is_object()&&cur.contains("games")&&cur["games"].is_array()){
                    for(const auto& item:cur["games"]){
                        if(!item.is_object())continue;
                        auto tid=item.value("originalTitleId",std::string{});
                        if(real_catalog_title(tid)&&seen.insert(tid).second)target["games"].push_back(item);
                    }
                }
            }
            for(const auto& item:incoming["games"]){
                if(!item.is_object()||target["games"].size()>=1024)continue;
                auto tid=item.value("originalTitleId",std::string{});
                if(!real_catalog_title(tid))continue;
                if(!seen.insert(tid).second){++skipped_files;continue;}
                target["games"].push_back(item);
            }
            auto dumped=target.dump(-1,' ',false,CatalogJson::error_handler_t::replace);
            if(dumped.size()<=2*1024*1024&&write_fd_slot(root.value,"portable_catalog_snapshot.json",dumped.data(),dumped.size(),nullptr,0,disk_limit)){
                ++restored_files;
            }
        }
    }

    // 3. Global preferences.json (theme + themeMode + includeAllProfiles + UI layout/polish)
    if(auto* gf=find_file("preferences.json")){
        auto incoming=CatalogJson::parse(gf->bytes.begin(),gf->bytes.end(),nullptr,false);
        if(incoming.is_object()){
            auto cur=read_global_prefs_locked();
            struct stat st{};
            const bool exists=fstatat(root.value,"preferences.json",&st,AT_SYMLINK_NOFOLLOW)==0;
            if(replace_mode||!exists){
                if(incoming.contains("theme")&&incoming["theme"].is_string()&&valid_theme_id(incoming["theme"].get<std::string>()))cur["theme"]=incoming["theme"];
                if(incoming.contains("themeMode")&&incoming["themeMode"].is_string()&&valid_theme_mode(incoming["themeMode"].get<std::string>()))cur["themeMode"]=incoming["themeMode"];
                if(incoming.contains("includeAllProfiles")&&incoming["includeAllProfiles"].is_boolean())cur["includeAllProfiles"]=incoming["includeAllProfiles"];
                if(incoming.contains("uiLayout")&&incoming["uiLayout"].is_string()&&valid_ui_layout(incoming["uiLayout"].get<std::string>()))cur["uiLayout"]=incoming["uiLayout"];
                if(incoming.contains("playtimeFormat")&&incoming["playtimeFormat"].is_string()&&valid_playtime_format(incoming["playtimeFormat"].get<std::string>()))cur["playtimeFormat"]=incoming["playtimeFormat"];
                if(incoming.contains("cardShape")&&incoming["cardShape"].is_string()&&valid_card_shape(incoming["cardShape"].get<std::string>()))cur["cardShape"]=incoming["cardShape"];
                if(incoming.contains("coverStatsMode")&&incoming["coverStatsMode"].is_string()&&valid_cover_stats_mode(incoming["coverStatsMode"].get<std::string>()))cur["coverStatsMode"]=incoming["coverStatsMode"];
                (void)write_global_prefs_locked(cur);
                ++restored_files;
            }
        }
    }

    // 4. wrapped_profile.json
    if(auto* wf=find_file("wrapped_profile.json")){
        auto incoming=CatalogJson::parse(wf->bytes.begin(),wf->bytes.end(),nullptr,false);
        if(incoming.is_object()){
            struct stat st{};
            const bool exists=fstatat(root.value,"wrapped_profile.json",&st,AT_SYMLINK_NOFOLLOW)==0;
            if(replace_mode||!exists){
                auto cur=read_wrapped_profile_locked();
                cur["displayName"]=clean_text(incoming.value("displayName",std::string{}),48);
                auto af=incoming.value("avatarFile",std::string{});
                if(af=="wrapped_avatar.png"||af=="wrapped_avatar.jpg"||af.empty())cur["avatarFile"]=af;
                (void)write_wrapped_profile_locked(cur);
                ++restored_files;
            }
        }
    }

    // 5. profile_preferences.json (ALWAYS preserve live web pairing block so session never drops!)
    if(auto* ppf=find_file("profile_preferences.json")){
        auto incoming=CatalogJson::parse(ppf->bytes.begin(),ppf->bytes.end(),nullptr,false);
        if(incoming.is_object()&&replace_mode){
            auto live_bytes=read_slot(profile,"preferences.json",4096);
            auto live_prefs=!live_bytes.empty()?CatalogJson::parse(live_bytes.begin(),live_bytes.end(),nullptr,false):CatalogJson{};
            if(live_prefs.is_object()&&live_prefs.contains("web"))incoming["web"]=live_prefs["web"];
            else incoming.erase("web");
            auto dumped=incoming.dump();
            if(dumped.size()<=4096)(void)write_slot(profile,"preferences.json",dumped.data(),dumped.size());
        }
    }

    // 6. Media & portable snapshot files
    for(const auto& f:files){
        if(f.path=="wrapped_avatar.png"||f.path=="wrapped_avatar.jpg"){
            if(detect_image_format(f.bytes.data(),f.bytes.size()).empty())continue;
            struct stat st{};
            if(!replace_mode&&fstatat(root.value,f.path.c_str(),&st,AT_SYMLINK_NOFOLLOW)==0){++skipped_files;continue;}
            if(write_fd_slot(root.value,f.path,f.bytes.data(),f.bytes.size(),nullptr,0,disk_limit))++restored_files;
        }else if(f.path.starts_with("custom_covers/")){
            if(detect_image_format(f.bytes.data(),f.bytes.size()).empty())continue;
            auto name=f.path.substr(14);
            if(mkdirat(root.value,"custom_covers",0700)&&errno!=EEXIST)continue;
            FD cdir(openat(root.value,"custom_covers",O_RDONLY|O_DIRECTORY|O_NOFOLLOW|O_CLOEXEC));
            if(cdir.value<0)continue;
            struct stat st{};
            if(!replace_mode&&fstatat(cdir.value,name.c_str(),&st,AT_SYMLINK_NOFOLLOW)==0){++skipped_files;continue;}
            if(write_fd_slot(cdir.value,name,f.bytes.data(),f.bytes.size(),nullptr,0,custom_covers_quota))++restored_files;
        }else if(f.path.starts_with("custom_backgrounds/")){
            if(detect_image_format(f.bytes.data(),f.bytes.size()).empty())continue;
            auto name=f.path.substr(19);
            if(mkdirat(root.value,"custom_backgrounds",0700)&&errno!=EEXIST)continue;
            FD bdir(openat(root.value,"custom_backgrounds",O_RDONLY|O_DIRECTORY|O_NOFOLLOW|O_CLOEXEC));
            if(bdir.value<0)continue;
            struct stat st{};
            if(!replace_mode&&fstatat(bdir.value,name.c_str(),&st,AT_SYMLINK_NOFOLLOW)==0){++skipped_files;continue;}
            if(write_fd_slot(bdir.value,name,f.bytes.data(),f.bytes.size(),nullptr,0,custom_covers_quota))++restored_files;
        }else if(f.path.starts_with("custom_gallery/")){
            if(detect_image_format(f.bytes.data(),f.bytes.size()).empty())continue;
            auto rest=f.path.substr(15);
            auto cid=rest.substr(0,9);
            auto name=rest.substr(10);
            if(mkdirat(root.value,"custom_gallery",0700)&&errno!=EEXIST)continue;
            FD gal(openat(root.value,"custom_gallery",O_RDONLY|O_DIRECTORY|O_NOFOLLOW|O_CLOEXEC));
            if(gal.value<0)continue;
            if(mkdirat(gal.value,cid.c_str(),0700)&&errno!=EEXIST)continue;
            FD sub(openat(gal.value,cid.c_str(),O_RDONLY|O_DIRECTORY|O_NOFOLLOW|O_CLOEXEC));
            if(sub.value<0)continue;
            struct stat st{};
            if(!replace_mode&&fstatat(sub.value,name.c_str(),&st,AT_SYMLINK_NOFOLLOW)==0){++skipped_files;continue;}
            if(write_fd_slot(sub.value,name,f.bytes.data(),f.bytes.size(),nullptr,0,64*1024*1024))++restored_files;
        }else if(f.path.starts_with("portable_trophies/")){
            if(f.bytes.size()>custom_json_limit)continue;
            auto parsed=CatalogJson::parse(f.bytes.begin(),f.bytes.end(),nullptr,false);
            if(!parsed.is_object())continue;
            auto name=f.path.substr(18);
            if(mkdirat(root.value,"portable_trophies",0700)&&errno!=EEXIST)continue;
            FD tdir(openat(root.value,"portable_trophies",O_RDONLY|O_DIRECTORY|O_NOFOLLOW|O_CLOEXEC));
            if(tdir.value<0)continue;
            struct stat st{};
            if(!replace_mode&&fstatat(tdir.value,name.c_str(),&st,AT_SYMLINK_NOFOLLOW)==0){++skipped_files;continue;}
            if(write_fd_slot(tdir.value,name,f.bytes.data(),f.bytes.size(),nullptr,0,64*1024*1024))++restored_files;
        }else if(f.path.starts_with("portable_covers/")){
            if(detect_image_format(f.bytes.data(),f.bytes.size()).empty())continue;
            auto name=f.path.substr(16);
            if(mkdirat(root.value,"portable_covers",0700)&&errno!=EEXIST)continue;
            FD pcdir(openat(root.value,"portable_covers",O_RDONLY|O_DIRECTORY|O_NOFOLLOW|O_CLOEXEC));
            if(pcdir.value<0)continue;
            struct stat st{};
            if(!replace_mode&&fstatat(pcdir.value,name.c_str(),&st,AT_SYMLINK_NOFOLLOW)==0){++skipped_files;continue;}
            if(write_fd_slot(pcdir.value,name,f.bytes.data(),f.bytes.size(),nullptr,0,64*1024*1024))++restored_files;
        }else if(f.path.starts_with("profile_avatars/")){
            if(detect_image_format(f.bytes.data(),f.bytes.size()).empty())continue;
            auto name=f.path.substr(16);
            if(mkdirat(root.value,"profile_avatars",0700)&&errno!=EEXIST)continue;
            FD avdir(openat(root.value,"profile_avatars",O_RDONLY|O_DIRECTORY|O_NOFOLLOW|O_CLOEXEC));
            if(avdir.value<0)continue;
            struct stat st{};
            if(!replace_mode&&fstatat(avdir.value,name.c_str(),&st,AT_SYMLINK_NOFOLLOW)==0){++skipped_files;continue;}
            if(write_fd_slot(avdir.value,name,f.bytes.data(),f.bytes.size(),nullptr,0,disk_limit))++restored_files;
        }
    }

    out_summary_json=CatalogJson{
        {"ok",true},{"mode",replace_mode?"replace":"merge"},
        {"addedGames",added_games},{"addedOverrides",added_overrides},
        {"restoredFiles",restored_files},{"skippedFiles",skipped_files},
        {"snapshotSaved",true}
    }.dump(-1,' ',false,CatalogJson::error_handler_t::replace);
    return 200;
}
#endif
std::string load_portable_catalog_json(){
    std::lock_guard<std::mutex> lock(store_mutex);
    FD root(global_root(false));
    auto bytes=read_fd_slot(root.value,"portable_catalog_snapshot.json",2*1024*1024);
    if(bytes.empty())return "{\"schemaVersion\":2,\"games\":[]}";
    return std::string(bytes.begin(),bytes.end());
}
std::string portable_catalog_revision(){
    std::lock_guard<std::mutex> lock(store_mutex);
    FD root(global_root(false));
    if(root.value<0)return "absent";
    struct stat st{};
    if(fstatat(root.value,"portable_catalog_snapshot.json",&st,AT_SYMLINK_NOFOLLOW)||!S_ISREG(st.st_mode)||st.st_nlink!=1)return "absent";
    return std::to_string(st.st_ino)+":"+std::to_string(st.st_size)+":"+std::to_string(st.st_mtim.tv_sec)+":"+std::to_string(st.st_mtim.tv_nsec);
}
std::string read_portable_trophies_json(const std::string& safe_key){
    if(!valid_portable_key(safe_key))return {};
    std::lock_guard<std::mutex> lock(store_mutex);
    FD root(global_root(false));
    if(root.value<0)return {};
    FD tdir(openat(root.value,"portable_trophies",O_RDONLY|O_DIRECTORY|O_NOFOLLOW|O_CLOEXEC));
    if(tdir.value<0)return {};
    auto bytes=read_fd_slot(tdir.value,safe_key+".json",custom_json_limit);
    if(bytes.empty())return {};
    return std::string(bytes.begin(),bytes.end());
}
bool read_portable_cover(const std::string& title_id,std::vector<unsigned char>& out_bytes,std::string& out_format,std::string& out_rev){
    out_bytes.clear();out_format.clear();out_rev.clear();
    if(!valid_portable_key(title_id))return false;
    std::lock_guard<std::mutex> lock(store_mutex);
    FD root(global_root(false));
    if(root.value<0)return false;
    FD cdir(openat(root.value,"portable_covers",O_RDONLY|O_DIRECTORY|O_NOFOLLOW|O_CLOEXEC));
    if(cdir.value<0)return false;
    for(const char* ext:{"jpg","jpeg","png","webp"}){
        std::string rev;
        auto b=read_fd_slot(cdir.value,title_id+"."+ext,custom_media_disk_limit,&rev);
        if(!b.empty()){
            auto fmt=detect_image_format(b.data(),b.size());
            if(!fmt.empty()){out_bytes=std::move(b);out_format=std::move(fmt);out_rev=std::move(rev);return true;}
        }
    }
    return false;
}
bool save_preferences(unsigned profile,const std::string& value){
    if(value.empty()||value.size()>4096)return false;
    auto j=CatalogJson::parse(value,nullptr,false);
    if(!j.is_object()||j.size()>32)return false;
    std::lock_guard<std::mutex> lock(store_mutex);
    const bool ok=write_slot(profile,"preferences.json",value.data(),value.size());
    if(ok){
        // Mirror shared display preferences to /data/playhub/preferences.json.
        FD root(global_root(true));
        if(root.value>=0){
            CatalogJson g={
                {"theme","blue"},
                {"themeMode","dark"},
                {"includeAllProfiles",true},
                {"uiLayout","classic"},
                {"playtimeFormat","human"},
                {"cardShape","rounded"},
                {"coverStatsMode","always"},
                {"updatedAt",now_iso_utc()}
            };
            static constexpr const char* themes[]={"blue","oled","crimson","gold","cyber","nordic","emerald","sakura","ps2","frost"};
            static constexpr const char* layouts[]={"classic","horizon","switch","steamdeck","xmb_split","bento","cinema","trophy_hunter","collectors_wall","compact_list"};
            auto existing=read_fd_slot(root.value,"preferences.json",16384);
            if(!existing.empty()){
                auto ep=CatalogJson::parse(existing.begin(),existing.end(),nullptr,false);
                if(ep.is_object()){
                    if(ep.contains("theme")&&ep["theme"].is_string()){
                        auto t=ep["theme"].get<std::string>();
                        for(const char* allowed:themes)if(t==allowed){g["theme"]=t;break;}
                    }
                    if(ep.contains("themeMode")&&ep["themeMode"].is_string()&&(ep["themeMode"]=="dark"||ep["themeMode"]=="light"))g["themeMode"]=ep["themeMode"];
                    if(ep.contains("includeAllProfiles")&&ep["includeAllProfiles"].is_boolean())g["includeAllProfiles"]=ep["includeAllProfiles"];
                    if(ep.contains("uiLayout")&&ep["uiLayout"].is_string()){
                        auto v=ep["uiLayout"].get<std::string>();
                        for(const char* allowed:layouts)if(v==allowed){g["uiLayout"]=v;break;}
                    }
                    if(ep.contains("playtimeFormat")&&ep["playtimeFormat"].is_string()&&(ep["playtimeFormat"]=="human"||ep["playtimeFormat"]=="exact"))g["playtimeFormat"]=ep["playtimeFormat"];
                    if(ep.contains("cardShape")&&ep["cardShape"].is_string()&&(ep["cardShape"]=="rounded"||ep["cardShape"]=="sharp"))g["cardShape"]=ep["cardShape"];
                    if(ep.contains("coverStatsMode")&&ep["coverStatsMode"].is_string()&&(ep["coverStatsMode"]=="always"||ep["coverStatsMode"]=="focus"))g["coverStatsMode"]=ep["coverStatsMode"];
                }
            }
            if(j.contains("theme")&&j["theme"].is_string()){
                auto t=j["theme"].get<std::string>();
                for(const char* allowed:themes)if(t==allowed){g["theme"]=t;break;}
            }
            if(j.contains("themeMode")&&j["themeMode"].is_string()){
                auto m=j["themeMode"].get<std::string>();
                if(m=="dark"||m=="light")g["themeMode"]=m;
            }
            if(j.contains("includeAllProfiles")&&j["includeAllProfiles"].is_boolean()){
                g["includeAllProfiles"]=j["includeAllProfiles"].get<bool>();
            }
            if(j.contains("uiLayout")&&j["uiLayout"].is_string()){
                auto v=j["uiLayout"].get<std::string>();
                for(const char* allowed:layouts)if(v==allowed){g["uiLayout"]=v;break;}
            }
            if(j.contains("playtimeFormat")&&j["playtimeFormat"].is_string()){
                auto v=j["playtimeFormat"].get<std::string>();
                if(v=="human"||v=="exact")g["playtimeFormat"]=v;
            }
            if(j.contains("cardShape")&&j["cardShape"].is_string()){
                auto v=j["cardShape"].get<std::string>();
                if(v=="rounded"||v=="sharp")g["cardShape"]=v;
            }
            if(j.contains("coverStatsMode")&&j["coverStatsMode"].is_string()){
                auto v=j["coverStatsMode"].get<std::string>();
                if(v=="always"||v=="focus")g["coverStatsMode"]=v;
            }
            auto dumped=g.dump(2,' ',false,CatalogJson::error_handler_t::replace);
            if(dumped.size()<=16384)(void)write_fd_slot(root.value,"preferences.json",dumped.data(),dumped.size(),nullptr,0,disk_limit);
        }
    }
    return ok;
}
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
namespace {
constexpr std::uint64_t thumb_cache_quota=1024ULL*1024*1024;
constexpr unsigned thumb_cache_max_files=4096;
std::atomic<bool> legacy_thumb_purged{false};
bool valid_thumb_hex(const std::string& hex){
    if(hex.size()!=32)return false;
    for(char c:hex)if(!((c>='0'&&c<='9')||(c>='a'&&c<='f')))return false;
    return true;
}
void purge_legacy_thumb_cache_locked(){
    if(legacy_thumb_purged.exchange(true))return;
    FD root(global_root(false));
    if(root.value<0)return;
    FD base(openat(root.value,"thumb_cache",O_RDONLY|O_DIRECTORY|O_NOFOLLOW|O_CLOEXEC));
    if(base.value<0)return;
    FD scan_fd(dup(base.value));
    DIR* scan=scan_fd.value>=0?fdopendir(scan_fd.value):nullptr;
    if(!scan)return;
    scan_fd.value=-1;
    std::vector<std::string> stale;
    while(auto e=readdir(scan)){
        std::string n=e->d_name;
        if(n=="."||n==".."||n=="v2")continue;
        struct stat st{};
        if(fstatat(base.value,n.c_str(),&st,AT_SYMLINK_NOFOLLOW)||!S_ISREG(st.st_mode))continue;
        stale.push_back(std::move(n));
    }
    closedir(scan);
    for(const auto& name:stale)(void)unlinkat(base.value,name.c_str(),0);
}
int thumb_cache_dir(bool create){
    FD root(global_root(create));if(root.value<0)return -1;
    if(create&&mkdirat(root.value,"thumb_cache",0700)&&errno!=EEXIST)return -1;
    FD base(openat(root.value,"thumb_cache",O_RDONLY|O_DIRECTORY|O_NOFOLLOW|O_CLOEXEC));
    if(base.value<0)return -1;
    if(create&&mkdirat(base.value,"v2",0700)&&errno!=EEXIST)return -1;
    return openat(base.value,"v2",O_RDONLY|O_DIRECTORY|O_NOFOLLOW|O_CLOEXEC);
}
void evict_thumb_cache_locked(int dir_fd,std::uint64_t incoming_bytes){
    struct Entry {std::string name;std::uint64_t size;std::int64_t sec;std::int64_t nsec;};
    FD scan_fd(dup(dir_fd));
    DIR* scan=scan_fd.value>=0?fdopendir(scan_fd.value):nullptr;
    if(!scan)return;
    scan_fd.value=-1;
    std::vector<Entry> entries;
    std::uint64_t total=0;
    while(auto e=readdir(scan)){
        std::string n=e->d_name;
        if(n=="."||n=="..")continue;
        struct stat st{};
        if(fstatat(dir_fd,n.c_str(),&st,AT_SYMLINK_NOFOLLOW)||!S_ISREG(st.st_mode)||st.st_nlink!=1)continue;
        const auto sz=static_cast<std::uint64_t>(std::max<off_t>(0,st.st_size));
        total+=sz;
        entries.push_back({std::move(n),sz,static_cast<std::int64_t>(st.st_mtim.tv_sec),static_cast<std::int64_t>(st.st_mtim.tv_nsec)});
    }
    closedir(scan);
    if(total+incoming_bytes<=thumb_cache_quota&&entries.size()<thumb_cache_max_files)return;
    std::sort(entries.begin(),entries.end(),[](const Entry& a,const Entry& b){
        return a.sec==b.sec?a.nsec<b.nsec:a.sec<b.sec;
    });
    std::size_t count=entries.size();
    for(const auto& item:entries){
        if(total+incoming_bytes<=thumb_cache_quota&&count<thumb_cache_max_files)break;
        if(!unlinkat(dir_fd,item.name.c_str(),0)){total=total>item.size?total-item.size:0;if(count)count--;}
    }
}
}
bool cached_thumb(const std::string& key_hex,OriginalImage& image,std::size_t budget){
    image={};
    if(!valid_thumb_hex(key_hex))return false;
    const std::string name=key_hex+".tftc";
    FD file(-1);
    {
        std::lock_guard<std::mutex> lock(store_mutex);
        purge_legacy_thumb_cache_locked();
        FD dir(thumb_cache_dir(false));
        if(dir.value<0)return false;
        file.value=openat(dir.value,name.c_str(),O_RDONLY|O_NOFOLLOW|O_CLOEXEC);
    }
    struct stat before{},after{};
    unsigned header[6]{};
    if(file.value<0||fstat(file.value,&before)||!S_ISREG(before.st_mode)||before.st_nlink!=1
       ||read(file.value,header,sizeof header)!=sizeof header||memcmp(header,"TFTC",4)||header[1]!=2)return false;
    const unsigned w=header[2],h=header[3];
    const auto pixels=static_cast<std::size_t>(w)*h;
    if(!w||!h||w>8192||h>8192||pixels>original_image_pixels||pixels>budget/4
       ||before.st_size<=static_cast<off_t>(sizeof header))return false;
#ifdef TROFY_DISK_HELPER
    if(header[5]==94){
        if(w>thumb_cache_max_w||h>thumb_cache_max_h||before.st_size>4*1024*1024)return false;
        std::vector<unsigned char> jpg(before.st_size-sizeof header);
        for(std::size_t pos=0;pos<jpg.size();){
            auto n=read(file.value,jpg.data()+pos,jpg.size()-pos);
            if(n<=0)return false;
            pos+=static_cast<std::size_t>(n);
        }
        OriginalImage decoded;
        if(fstat(file.value,&after)||before.st_size!=after.st_size||before.st_mtime!=after.st_mtime
           ||!original_raster(jpg,decoded,pixels)||decoded.width!=w||decoded.height!=h)return false;
        image=std::move(decoded);return true;
    }
#endif
    if(header[5]||before.st_size!=static_cast<off_t>(sizeof header+pixels*4))return false;
    image.width=w;image.height=h;image.opaque=header[4]==1;
    image.argb.resize(pixels);
    auto bytes=reinterpret_cast<unsigned char*>(image.argb.data());
    std::size_t at=0;
    while(at<pixels*4){
        auto n=read(file.value,bytes+at,std::min<std::size_t>(65536,pixels*4-at));
        if(n<=0){image={};return false;}
        at+=static_cast<std::size_t>(n);
    }
    if(fstat(file.value,&after)||before.st_size!=after.st_size||before.st_mtime!=after.st_mtime){image={};return false;}
    return true;
}
#ifdef TROFY_DISK_HELPER
bool save_gallery_jpeg(const std::string& key_hex,const OriginalImage& image){
    if(!valid_thumb_hex(key_hex)||!image.width||!image.height||image.width>thumb_cache_max_w
       ||image.height>thumb_cache_max_h||image.argb.size()!=std::size_t(image.width)*image.height)return false;
    std::vector<unsigned char> rgb;
    rgb.reserve(image.argb.size()*3);
    for(auto pixel:image.argb){
        rgb.push_back(pixel>>16);rgb.push_back(pixel>>8);rgb.push_back(pixel);
    }
    std::vector<unsigned char> jpg;
    auto append=[](void* ctx,void* data,int count){
        auto& out=*static_cast<std::vector<unsigned char>*>(ctx);
        auto bytes=static_cast<unsigned char*>(data);
        out.insert(out.end(),bytes,bytes+count);
    };
    if(!stbi_write_jpg_to_func(append,&jpg,image.width,image.height,3,rgb.data(),94)
       ||jpg.empty()||jpg.size()+24>4*1024*1024)return false;
    unsigned header[]={0,2,image.width,image.height,1,94};
    memcpy(header,"TFTC",4);
    std::lock_guard<std::mutex> lock(store_mutex);
    FD dir(thumb_cache_dir(true));
    if(dir.value<0)return false;
    evict_thumb_cache_locked(dir.value,sizeof header+jpg.size());
    return write_fd_slot(dir.value,key_hex+".tftc",header,sizeof header,jpg.data(),jpg.size(),thumb_cache_quota);
}
#endif
bool save_thumb(const std::string& key_hex,const OriginalImage& image){
    if(!valid_thumb_hex(key_hex)||!image.width||!image.height
       ||image.argb.size()!=static_cast<std::size_t>(image.width)*image.height
       ||image.argb.size()>original_image_pixels)return false;
    const std::string name=key_hex+".tftc";
    const std::uint64_t total_bytes=24ULL+image.argb.size()*4ULL;
    if(total_bytes>36ULL*1024*1024)return false;
    unsigned header[6]{};
    memcpy(header,"TFTC",4);header[1]=2;header[2]=image.width;header[3]=image.height;header[4]=image.opaque?1:0;header[5]=0;
    std::lock_guard<std::mutex> lock(store_mutex);
    purge_legacy_thumb_cache_locked();
    FD dir(thumb_cache_dir(true));
    if(dir.value<0)return false;
    evict_thumb_cache_locked(dir.value,total_bytes);
    return write_fd_slot(dir.value,name,header,sizeof header,image.argb.data(),image.argb.size()*4,thumb_cache_quota);
}
#ifdef TROFY_DISK_HELPER
namespace {
constexpr std::uint64_t cover_cache_quota=64ULL*1024*1024;
constexpr unsigned cover_cache_side=320;
bool valid_cover_title(const std::string& title_id){
    return title_id.size()==9
        &&(title_id.starts_with("PPSA")||title_id.starts_with("CUSA")||title_id.starts_with("CUST"))
        &&title_id.find_first_not_of("0123456789",4)==std::string::npos;
}
bool valid_cover_rev_hex(const std::string& rev){
    if(rev.size()!=16)return false;
    for(char c:rev)if(!((c>='0'&&c<='9')||(c>='a'&&c<='f')))return false;
    return true;
}
int cover_cache_dir(bool create){
    FD root(global_root(create));if(root.value<0)return -1;
    if(create&&mkdirat(root.value,"cover_cache",0700)&&errno!=EEXIST)return -1;
    FD base(openat(root.value,"cover_cache",O_RDONLY|O_DIRECTORY|O_NOFOLLOW|O_CLOEXEC));
    if(base.value<0)return -1;
    if(create&&mkdirat(base.value,"v1",0700)&&errno!=EEXIST)return -1;
    return openat(base.value,"v1",O_RDONLY|O_DIRECTORY|O_NOFOLLOW|O_CLOEXEC);
}
}
#endif
bool cached_cover_fast(const std::string& title_id,const std::string& source_rev_hex,OriginalImage& image,std::size_t budget){
    image={};
#ifdef TROFY_DISK_HELPER
    if(!valid_cover_title(title_id)||!valid_cover_rev_hex(source_rev_hex))return false;
    const std::string name=title_id+"-"+source_rev_hex+".jpg";
    std::vector<unsigned char> jpg;
    {
        std::lock_guard<std::mutex> lock(store_mutex);
        FD dir(cover_cache_dir(false));
        if(dir.value<0)return false;
        jpg=read_fd_slot(dir.value,name,1024*1024);
    }
    if(jpg.empty())return false;
    OriginalImage decoded;
    if(!original_raster(jpg,decoded,budget/4)||!decoded.width||!decoded.height
       ||decoded.width>cover_cache_side||decoded.height>cover_cache_side)return false;
    image=std::move(decoded);
    return true;
#else
    (void)title_id;(void)source_rev_hex;(void)budget;
    return false;
#endif
}
bool save_cover_fast(const std::string& title_id,const std::string& source_rev_hex,const OriginalImage& image){
#ifdef TROFY_DISK_HELPER
    if(!valid_cover_title(title_id)||!valid_cover_rev_hex(source_rev_hex)
       ||!image.width||!image.height||image.argb.size()!=static_cast<std::size_t>(image.width)*image.height)return false;
    OriginalImage scaled;
    const OriginalImage* target=&image;
    if(image.width>cover_cache_side||image.height>cover_cache_side){
        if(!downscale_image(image,scaled,cover_cache_side,cover_cache_side))return false;
        target=&scaled;
    }
    std::vector<unsigned char> rgb;
    rgb.reserve(target->argb.size()*3);
    for(auto pixel:target->argb){
        rgb.push_back(pixel>>16);rgb.push_back(pixel>>8);rgb.push_back(pixel);
    }
    std::vector<unsigned char> jpg;
    auto append=[](void* ctx,void* data,int count){
        auto& out=*static_cast<std::vector<unsigned char>*>(ctx);
        auto bytes=static_cast<unsigned char*>(data);
        out.insert(out.end(),bytes,bytes+count);
    };
    if(!stbi_write_jpg_to_func(append,&jpg,static_cast<int>(target->width),static_cast<int>(target->height),3,rgb.data(),92)
       ||jpg.empty()||jpg.size()>1024*1024)return false;
    const std::string name=title_id+"-"+source_rev_hex+".jpg";
    std::lock_guard<std::mutex> lock(store_mutex);
    FD dir(cover_cache_dir(true));
    if(dir.value<0)return false;
    // Remove superseded revisions for this same titleId so disk stays tidy.
    FD scan_fd(dup(dir.value));
    DIR* scan=scan_fd.value>=0?fdopendir(scan_fd.value):nullptr;
    if(scan){
        scan_fd.value=-1;
        const std::string prefix=title_id+"-";
        std::vector<std::string> stale;
        while(auto e=readdir(scan)){
            std::string n=e->d_name;
            if(n.starts_with(prefix)&&n!=name&&n.ends_with(".jpg"))stale.push_back(std::move(n));
        }
        closedir(scan);
        for(const auto& s:stale)(void)unlinkat(dir.value,s.c_str(),0);
    }
    return write_fd_slot(dir.value,name,jpg.data(),jpg.size(),nullptr,0,cover_cache_quota);
#else
    (void)title_id;(void)source_rev_hex;(void)image;
    return false;
#endif
}
}
#endif

