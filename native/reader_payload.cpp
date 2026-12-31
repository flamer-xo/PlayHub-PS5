// GPL-3.0-or-later. One-shot query. The pinned SDK initializes its own process
// permissions before main; see docs/LOCAL_READER.md. Source data is read-only;
// the owned-store module alone may write fixed files under /data/playhub/.
#include "collector.hpp"
#include "reader_protocol.hpp"
#include "system_language.hpp"
#include "artwork.hpp"
#include "dds_image.hpp"
#include "jxr_image.hpp"
#ifdef TROFY_DISK_HELPER
#include "persistent_store.hpp"
#include "catalog_merge.hpp"
#endif
#ifdef TROFY_WEB_HELPER
#include "web_service.hpp"
#include <cstdlib>
#ifndef TROFY_READER_TEST
#include <sys/syscall.h>
#endif
#endif
#include <cstring>
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <fcntl.h>
#include <mutex>
#include <netinet/in.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>
extern "C" int sceUserServiceInitialize(void*);
extern "C" int sceUserServiceGetForegroundUser(int*);
#if defined(TROFY_READER_TEST) && defined(TROFY_DISK_HELPER)
const char* trofy_store_test_root=nullptr;
#endif
namespace {
using Clock=std::chrono::steady_clock;
#ifdef TROFY_DISK_HELPER
unsigned load_avatar(unsigned profile,trofy::OriginalImage& image){
    std::vector<unsigned char> bytes;
    std::string format,revision;
    if(!trofy::read_profile_avatar(trofy::profile_avatar_key(profile),bytes,format,revision))return 1;
    return trofy::original_raster(bytes,image,512*512)&&!image.argb.empty()?0:2;
}
#endif
std::mutex connected_mutex;
auto last_probe=Clock::time_point{};
bool connected=true;
#ifdef TROFY_WEB_HELPER
bool serving_web=false;
#endif
}
extern "C" bool trofy_payload_connected(){
#ifdef TROFY_WEB_HELPER
    if(serving_web)return true;
#endif
    std::lock_guard<std::mutex> lock(connected_mutex);
    if(Clock::now()-last_probe<std::chrono::milliseconds(100))return connected;
    last_probe=Clock::now();pollfd fd{STDIN_FILENO,POLLIN,0};
    if(poll(&fd,1,0)<0||(fd.revents&(POLLHUP|POLLERR|POLLNVAL)))connected=false;
    if(fd.revents&POLLIN)connected=false; // Closure or unexpected trailing request.
    return connected;
}
int main(int argc,char** argv){
    (void)argc;(void)argv;
    // Hard process expiry also covers blocked filesystem/service calls.
    signal(SIGPIPE,SIG_IGN);
    if(signal(SIGALRM,SIG_DFL)==SIG_ERR)return 1;
    alarm(5);
    sockaddr_in peer{};socklen_t peer_size=sizeof peer;
    if(getpeername(STDOUT_FILENO,reinterpret_cast<sockaddr*>(&peer),&peer_size)
       ||peer.sin_family!=AF_INET||peer.sin_addr.s_addr!=0x0100007f)return 1;
    sceUserServiceInitialize(nullptr);
    if(write(STDOUT_FILENO,trofy::reader_ready,4)!=4)return 1;
    trofy::ReaderFrame request{};auto p=reinterpret_cast<unsigned char*>(&request);size_t left=sizeof request;
    auto deadline=Clock::now()+std::chrono::milliseconds(600);
    while(left&&Clock::now()<deadline){pollfd fd{STDIN_FILENO,POLLIN,0};if(poll(&fd,1,100)<=0)continue;
        auto n=read(STDIN_FILENO,p,left);if(n<=0)return 1;p+=n;left-=n;}
    if(left||(!trofy::reader_request_frame(request,"TFQ2",2400)
        &&!trofy::reader_request_frame(request,"TFQ3",2400)
        &&!trofy::reader_request_frame(request,"TFA3",sizeof(trofy::ArtWireBatch))
        &&!trofy::reader_request_frame(request,"TFD3",sizeof(trofy::PageWireRequest))
        &&!trofy::reader_request_frame(request,"TFV1",sizeof(trofy::VideoStreamOpen))
#ifdef TROFY_DISK_HELPER
        &&!trofy::reader_request_frame(request,"TFS4",4096)
        &&!trofy::reader_request_frame(request,"TFS5",1024)
        &&!trofy::reader_request_frame(request,"TFS6",4*1024*1024)
#endif
#ifdef TROFY_WEB_HELPER
        &&!trofy::reader_request_frame(request,"TFW1",1)
        &&!trofy::reader_request_frame(request,"TFW2",1)
#endif
        ))return 1;
    trofy::reader_language_id.store(trofy::request_language_id(request));
    int current=-1;
    if(sceUserServiceGetForegroundUser(&current)||current==-1||static_cast<unsigned>(current)!=request.profile)return 1;
    char profile[9];snprintf(profile,sizeof profile,"%08x",request.profile);
    trofy::Roots roots{"/system_data/priv/appmeta",std::string("/user/home/")+profile+"/trophy2/nobackup/data",
        "/user/trophy2/nobackup/conf","/system_data/priv/system_logger2/nobackup/database/sl2_log.db","/user/appmeta","/user/av_contents",std::string("/data/playhub/")+profile};
#ifdef TROFY_READER_TEST
    if(argc!=2)return 1;
    std::string test_root=argv[1];roots={test_root+"/appmeta",test_root,test_root+"/conf",test_root+"/sl2_log.db",test_root+"/user-appmeta",test_root+"/av_contents"};
#ifdef TROFY_DISK_HELPER
    std::string own_parent=test_root+"/own-data";trofy_store_test_root=own_parent.c_str();roots.cache=own_parent+"/playhub/"+profile;
#endif
#endif
    auto send=[&](const void* bytes,size_t size){auto q=static_cast<const unsigned char*>(bytes);
        while(size){pollfd fd{STDOUT_FILENO,POLLOUT,0};
            int rc=poll(&fd,1,1000);
            if(rc<0&&errno==EINTR)continue;
            if(rc<=0||!(fd.revents&POLLOUT))return false;
            auto n=write(STDOUT_FILENO,q,std::min<size_t>(size,32768));if(n<0&&errno==EINTR)continue;if(n<=0)return false;q+=n;size-=n;}return true;};
#ifdef TROFY_WEB_HELPER
    if(!memcmp(request.magic,"TFW2",4)){
        unsigned value=0;
        do {arc4random_buf(&value,sizeof value);} while(value>=4294000000u);
        char credentials[40]{};
        snprintf(credentials,sizeof credentials,"%06u:",value%1000000u);
        unsigned char ticket[16];arc4random_buf(ticket,sizeof ticket);
        constexpr char hex[]="0123456789abcdef";
        for(unsigned i=0;i<sizeof ticket;i++){
            credentials[7+2*i]=hex[ticket[i]>>4];credentials[8+2*i]=hex[ticket[i]&15];
        }
        trofy::ReaderFrame frame{{'T','F','R','2'},request.profile,request.nonce,39,0};
        return send(&frame,sizeof frame)&&send(credentials,39)?0:1;
    }
    if(!memcmp(request.magic,"TFW1",4)){
#ifndef TROFY_READER_TEST
        // Payload Manager classifies resident user payloads by the .elf suffix.
        (void)syscall(SYS_thr_set_name,-1,"PlayHub.elf");
#endif
        serving_web=true;
        trofy::serve_web(request.profile,roots,[&](const std::string& status){
            trofy::ReaderFrame frame{{'T','F','R','2'},request.profile,request.nonce,static_cast<unsigned>(status.size()),0};
            const bool sent=send(&frame,sizeof frame)&&send(status.data(),status.size());
            return sent;
        },STDIN_FILENO);
        return 0;
    }
#endif
#ifdef TROFY_DISK_HELPER
    if(!memcmp(request.magic,"TFS4",4)){
        std::string preferences(request.amount,'\0');auto q=preferences.data();size_t remaining=preferences.size();
        while(remaining&&Clock::now()<deadline){pollfd fd{STDIN_FILENO,POLLIN,0};if(poll(&fd,1,100)<=0)continue;auto n=read(STDIN_FILENO,q,remaining);if(n<=0)return 1;q+=n;remaining-=n;}
        if(remaining||sceUserServiceGetForegroundUser(&current)||static_cast<unsigned>(current)!=request.profile)return 1;
        bool stored=trofy::initialize_store(request.profile)&&trofy::save_preferences(request.profile,preferences);
        std::string answer=stored?"{\"stored\":true}":"{\"stored\":false}";
        trofy::ReaderFrame frame{{'T','F','R','2'},request.profile,request.nonce,static_cast<unsigned>(answer.size()),0};
        return send(&frame,sizeof frame)&&send(answer.data(),answer.size())?0:1;
    }
    if(!memcmp(request.magic,"TFS5",4)){
        std::string body(request.amount,'\0');auto q=body.data();size_t remaining=body.size();
        while(remaining&&Clock::now()<deadline){pollfd fd{STDIN_FILENO,POLLIN,0};if(poll(&fd,1,100)<=0)continue;auto n=read(STDIN_FILENO,q,remaining);if(n<=0)return 1;q+=n;remaining-=n;}
        if(remaining||sceUserServiceGetForegroundUser(&current)||static_cast<unsigned>(current)!=request.profile)return 1;
        auto parsed=trofy::CatalogJson::parse(body,nullptr,false);
        std::string answer="{\"stored\":false}";
        if(parsed.is_object()&&parsed.contains("id")&&parsed["id"].is_string()){
            const auto id=parsed["id"].get<std::string>();
            const bool reset=parsed.value("reset",false);
            const std::int64_t minutes=parsed.contains("minutes")&&parsed["minutes"].is_number_integer()?parsed["minutes"].get<std::int64_t>():-1;
            std::int64_t saved_min=0;
            const bool ok=trofy::initialize_store(request.profile)&&(reset||minutes>=0)&&trofy::set_playtime_override(id,minutes,reset,saved_min)==200;
            if(ok){
                trofy::CatalogJson resp={{"stored",true},{"id",id},{"reset",reset}};
                if(!reset)resp["minutes"]=saved_min;
                answer=resp.dump();
            }
        }
        trofy::ReaderFrame frame{{'T','F','R','2'},request.profile,request.nonce,static_cast<unsigned>(answer.size()),0};
        return send(&frame,sizeof frame)&&send(answer.data(),answer.size())?0:1;
    }
    if(!memcmp(request.magic,"TFS6",4)){
        trofy::VideoThumbSave hdr{};
        if(request.amount<=sizeof hdr)return 1;
        auto deadline_save=Clock::now()+std::chrono::milliseconds(3000);
        auto read_exact=[&](void* dst,size_t len){
            auto q=static_cast<unsigned char*>(dst);
            while(len&&Clock::now()<deadline_save){
                pollfd fd{STDIN_FILENO,POLLIN,0};if(poll(&fd,1,100)<=0)continue;
                auto n=read(STDIN_FILENO,q,std::min<size_t>(len,32768));if(n<=0)return false;q+=n;len-=static_cast<size_t>(n);
            }
            return len==0;
        };
        if(!read_exact(&hdr,sizeof hdr)||!memchr(hdr.key,0,sizeof hdr.key))return 1;
        const size_t expected_bytes=static_cast<size_t>(hdr.width)*hdr.height*4;
        if(!hdr.width||!hdr.height||hdr.width>trofy::thumb_cache_max_w||hdr.height>trofy::thumb_cache_max_h
           ||request.amount!=sizeof hdr+expected_bytes)return 1;
        std::string key=hdr.key;
        if(!trofy::valid_video_stream_key(key.data(),key.size()))return 1;
        trofy::OriginalImage image;
        image.width=hdr.width;image.height=hdr.height;image.opaque=true;
        image.argb.resize(static_cast<size_t>(hdr.width)*hdr.height);
        if(!read_exact(image.argb.data(),expected_bytes))return 1;
        if(sceUserServiceGetForegroundUser(&current)||static_cast<unsigned>(current)!=request.profile)return 1;
        bool stored=false;
        const std::string full=roots.media+"/"+key;
        struct stat st{};
        if(!lstat(full.c_str(),&st)&&S_ISREG(st.st_mode)&&st.st_size>0){
            const std::string cid=full+"|"+std::to_string(st.st_size)+"|"+std::to_string(st.st_mtim.tv_sec)+"|"+std::to_string(st.st_mtim.tv_nsec);
            stored=trofy::initialize_store(request.profile)&&trofy::save_gallery_jpeg(trofy::thumb_cache_key("mediaThumb",cid),image);
        }
        const char ack=stored?'1':'0';
        trofy::ReaderFrame frame{{'T','F','R','2'},request.profile,request.nonce,1,0};
        return send(&frame,sizeof frame)&&send(&ack,1)?0:1;
    }
    // Read the remaining request body before potentially slower folder fsyncs.
#endif
    std::atomic<bool> canceled{false};
    if(!memcmp(request.magic,"TFV1",4)){
        static_assert(sizeof(off_t)>=8,"64-bit off_t required for 2GB+ video clips");
        trofy::VideoStreamOpen open_req{};
        if(request.amount!=sizeof open_req)return 1;
        auto q=reinterpret_cast<unsigned char*>(&open_req);size_t amount=sizeof open_req;
        while(amount&&Clock::now()<deadline){pollfd fd{STDIN_FILENO,POLLIN,0};if(poll(&fd,1,100)<=0)continue;
            auto n=read(STDIN_FILENO,q,amount);if(n<=0)return 1;q+=n;amount-=n;}
        if(amount||!memchr(open_req.key,0,sizeof open_req.key))return 1;
        std::string key=open_req.key;
        auto reject=[&](unsigned status,unsigned detail){trofy::VideoStreamHeader h{0,status,detail};(void)send(&h,sizeof h);return 0;};
        if(!trofy::valid_video_stream_key(key.data(),key.size()))return reject(1,static_cast<unsigned>(key.size()));
        std::uint64_t fsize=0;
        int open_err=0,raw_err=0;
        std::string resolved_path;
        int fd=trofy::open_video_stream(roots,request.profile,key,fsize,open_err,raw_err,resolved_path);
        if(fd<0){
            if(open_err==ENODATA)return reject(4,0);
            const unsigned packed=(static_cast<unsigned>(open_err)&0xffu)|((static_cast<unsigned>(raw_err)&0xffu)<<8);
            return reject(2,packed);
        }
        trofy::VideoStreamHeader ready_hdr{fsize,0,0};
        if(!send(&ready_hdr,sizeof ready_hdr)){close(fd);return 1;}
        std::vector<unsigned char> buf(512*1024);
        for(;;){
            alarm(15);
            if(sceUserServiceGetForegroundUser(&current)||static_cast<unsigned>(current)!=request.profile)break;
            trofy::VideoStreamRead cmd{};
            auto cp=reinterpret_cast<unsigned char*>(&cmd);size_t left_cmd=sizeof cmd;
            while(left_cmd){
                pollfd pfd{STDIN_FILENO,POLLIN,0};
                int pr=poll(&pfd,1,200);
                if(pr<0){if(errno==EINTR)continue;break;}
                if(pr==0){
                    // A readable TFV1 socket can mean the next seek, not a disconnect.
                    if(sceUserServiceGetForegroundUser(&current)||static_cast<unsigned>(current)!=request.profile){left_cmd=1;break;}
                    alarm(15); // Keep session alive during long pauses while client socket remains connected.
                    continue;
                }
                auto n=read(STDIN_FILENO,cp,left_cmd);
                if(n<0&&errno==EINTR)continue;
                if(n<=0)break;
                cp+=n;left_cmd-=n;
            }
            if(left_cmd||cmd.op==0)break;
            if(cmd.op!=1||cmd.offset>=fsize){trofy::VideoStreamHeader eof{fsize,1,0};if(!send(&eof,sizeof eof))break;continue;}
            const std::size_t want=static_cast<std::size_t>(std::min<std::uint64_t>(std::min<std::uint32_t>(cmd.length,512*1024),fsize-cmd.offset));
            if(lseek(fd,static_cast<off_t>(cmd.offset),SEEK_SET)<0){trofy::VideoStreamHeader err{fsize,2,static_cast<unsigned>(errno)};if(!send(&err,sizeof err))break;continue;}
            std::size_t got=0;
            while(got<want){
                auto n=read(fd,buf.data()+got,want-got);
                if(n<0&&errno==EINTR)continue;
                if(n<=0)break;
                got+=static_cast<std::size_t>(n);
            }
            trofy::VideoStreamHeader hdr{fsize,got?0u:1u,static_cast<std::uint32_t>(got)};
            if(!send(&hdr,sizeof hdr)||(got&&!send(buf.data(),got)))break;
        }
        close(fd);
        return 0;
    }
    if(!memcmp(request.magic,"TFA3",4)){
        trofy::ArtWireBatch batch{};
        if(request.amount<16)return 1;
        auto q=reinterpret_cast<unsigned char*>(&batch);size_t amount=request.amount;
        while(amount&&Clock::now()<deadline){pollfd fd{STDIN_FILENO,POLLIN,0};if(poll(&fd,1,100)<=0)continue;
            auto n=read(STDIN_FILENO,q,amount);if(n<=0)return 1;q+=n;amount-=n;}
        if(amount||!batch.count||batch.count>trofy::art_batch_max||!batch.budget_ms||
           batch.budget_ms>8000||batch.reserved||batch.pixel_budget>trofy::original_transport_budget)return 1;
        // Accept legacy TFA3 requests. Expand records from the end to avoid
        // overwriting the following key, and never accept an unterminated key.
        constexpr unsigned legacy=164;
        if(request.amount==16+batch.count*legacy){
            auto* raw=reinterpret_cast<unsigned char*>(&batch)+16;
            for(unsigned i=batch.count;i-->0;){
                if(!memchr(raw+i*legacy+4,0,legacy-4))return 1;
                memmove(&batch.requests[i],raw+i*legacy,legacy);
                memset(batch.requests[i].key+160,0,sizeof batch.requests[i].key-160);
            }
        }else if(request.amount!=16+batch.count*sizeof(trofy::ArtWireRequest))return 1;
        bool captures=false;
        std::string kinds[trofy::art_batch_max];
        for(unsigned i=0;i<batch.count;i++){
            auto& wire=batch.requests[i];if(!memchr(wire.key,0,sizeof wire.key))return 1;
            kinds[i]=wire.kind==1?"cover":wire.kind==2?"background":wire.kind==3?"trophy":wire.kind==4?"mediaThumb":wire.kind==5?"photo":wire.kind==6?"avatar":"";
            if(kinds[i].empty())return 1;
            captures|=kinds[i]=="photo"||kinds[i]=="mediaThumb";
        }
        if(captures)alarm(13);
        else if(batch.budget_ms>4000)return 1;
#ifdef TROFY_DISK_HELPER
        const bool disk=trofy::initialize_store(request.profile);
#else
        const bool disk=false;
#endif
        (void)disk;
#ifdef TROFY_DISK_HELPER
        auto fnv16=[](const std::string& s)->std::string{
            std::uint64_t h=14695981039346656037ULL;
            for(unsigned char c:s){h^=c;h*=1099511628211ULL;}
            char out[17]{};
            snprintf(out,sizeof out,"%016llx",static_cast<unsigned long long>(h));
            return out;
        };
#endif
        struct JobResult {trofy::OriginalImage image;unsigned failure=4;};
        struct Pool {
            const trofy::Roots* roots=nullptr;
            unsigned profile=0;
            const trofy::ArtWireBatch* batch=nullptr;
            const std::string* kinds=nullptr;
            bool disk=false;
            std::atomic<bool>* canceled=nullptr;
            Clock::time_point until{};
            std::atomic<unsigned> next{0};
            std::mutex budget_mutex;
            std::size_t budget_left=0;
            std::mutex jxr_mutex;
            JobResult results[trofy::art_batch_max];
        } pool;
        pool.roots=&roots;pool.profile=request.profile;pool.batch=&batch;pool.kinds=kinds;
        pool.disk=disk;pool.canceled=&canceled;
        pool.until=Clock::now()+std::chrono::milliseconds(batch.budget_ms);
        pool.budget_left=batch.pixel_budget;
        auto decode_one=[&](unsigned i){
            const auto& wire=pool.batch->requests[i];
            const std::string& kind=pool.kinds[i];
            if(!trofy::valid_art_key(kind,wire.key)){pool.results[i].failure=1;return;}
            trofy::OriginalImage image;
            unsigned failure=4;
            std::size_t item_budget=0;
            {
                std::lock_guard<std::mutex> lock(pool.budget_mutex);
                item_budget=pool.budget_left;
            }
            if(item_budget<4){pool.results[i].failure=3;return;}
            auto remaining=std::chrono::duration_cast<std::chrono::milliseconds>(pool.until-Clock::now()).count();
            if(remaining>0&&trofy_payload_connected()){
#ifdef TROFY_DISK_HELPER
                if(kind=="avatar"){
                    failure=pool.disk?load_avatar(pool.profile,image):1;
                    if(!image.argb.empty()){
                        const std::size_t need=image.argb.size()*4;
                        std::lock_guard<std::mutex> lock(pool.budget_mutex);
                        if(need<=pool.budget_left){pool.budget_left-=need;pool.results[i].image=std::move(image);pool.results[i].failure=0;}
                        else pool.results[i].failure=3;
                    }else{
                        pool.results[i].failure=failure;
                    }
                    return;
                }
                bool cached=false;
                std::string cover_rev_hex;
                // 0. Fast stat-keyed 320x320 JPEG Q92 cover cache under /data/playhub/cover_cache/v1/.
                if(pool.disk&&kind=="cover"){
                    auto cid=trofy::read_original_cache_id(*pool.roots,pool.profile,{kind,wire.key},*pool.canceled,static_cast<int>(remaining));
                    if(!cid.empty()){
                        cover_rev_hex=fnv16(cid);
                        cached=trofy::cached_cover_fast(wire.key,cover_rev_hex,image,item_budget);
                    }
                }
                // 1. Existing per-profile cover/background cache preserves uninstalled history.
                if(!cached&&pool.disk&&(kind=="cover"||kind=="background")){
                    cached=trofy::cached_artwork(pool.profile,kind,wire.key,image,item_budget);
                }
                // 2. Fast stat-keyed HD thumbnail cache under /data/playhub/thumb_cache/ (zero source read/decode on hit).
                std::string stat_cache_hex;
                if(!cached&&pool.disk&&(kind=="mediaThumb"||kind=="cover"||kind=="background")){
                    auto cid=trofy::read_original_cache_id(*pool.roots,pool.profile,{kind,wire.key},*pool.canceled,static_cast<int>(remaining));
                    if(!cid.empty()){
                        stat_cache_hex=trofy::thumb_cache_key(kind,cid);
                        cached=trofy::cached_thumb(stat_cache_hex,image,item_budget);
                    }
                }
                if(!cached){
#endif
                remaining=std::chrono::duration_cast<std::chrono::milliseconds>(pool.until-Clock::now()).count();
                if(remaining>0){
                    errno=0;
                    auto source=trofy::read_original_source(*pool.roots,pool.profile,{kind,wire.key},*pool.canceled,static_cast<int>(remaining));
                    // Status 1: missing/inaccessible source; 2: format/content rejection; 3: exceeds free pixel budget; 4: deadline/closed.
                    const unsigned read_errno=errno;
                    failure=source.bytes.empty()?1:2;
                    if(kind=="photo"&&source.bytes.empty()&&read_errno)
                        failure|=(read_errno&0xffffu)<<8;
                    if(source.bytes.empty()&&Clock::now()>=pool.until)failure=4;
                    std::size_t required=0;
                    const std::size_t decode_max_pixels=kind=="mediaThumb"?trofy::photo_pixel_limit:
                        std::min(item_budget/4,kind=="photo"?trofy::photo_pixel_limit:trofy::original_image_pixels);
                    trofy::OriginalImage decoded;
                    bool ok_decode=false;
                    if(!source.bytes.empty()){
                        if(source.format=="jxr"){
                            if(source.bytes.size()>2*1024*1024){
                                std::lock_guard<std::mutex> jlock(pool.jxr_mutex);
                                ok_decode=trofy::original_jxr(source.bytes,decoded,decode_max_pixels,&required);
                            }else{
                                ok_decode=trofy::original_jxr(source.bytes,decoded,decode_max_pixels,&required);
                            }
                        }else if(source.format=="dds"){
                            ok_decode=trofy::original_dds(source.bytes,decoded,decode_max_pixels,&required);
                        }else{
                            // Covers, Hero banners, game icons, trophy icons, and full-res lightbox photos
                            // MUST decode at their crisp untouched original dimensions (zero quality loss).
                            // custom_gallery mediaThumb also decodes full source first and only resamples
                            // down to thumb_cache_max_w x thumb_cache_max_h below when oversized.
                            ok_decode=trofy::original_raster(source.bytes,decoded,decode_max_pixels,&required);
                        }
                    }
                    if(ok_decode&&!decoded.argb.empty()){
                        // High-quality separable Catmull-Rom resample for oversized Gallery card thumbnails (e.g. 4K screenshots).
                        if(kind=="mediaThumb"&&(decoded.width>trofy::thumb_cache_max_w||decoded.height>trofy::thumb_cache_max_h)){
                            trofy::OriginalImage scaled;
                            if(trofy::downscale_image(decoded,scaled,trofy::thumb_cache_max_w,trofy::thumb_cache_max_h))decoded=std::move(scaled);
                        }
                        if(decoded.argb.size()<=item_budget/4){
                            image=std::move(decoded);
                        }else{
                            failure=3;
                        }
                    }else if(required>item_budget/4){
                        failure=3;
                    }
#ifdef TROFY_DISK_HELPER
                    if(pool.disk&&!image.argb.empty()&&trofy_payload_connected()){
                        int user=-1;
                        if(!sceUserServiceGetForegroundUser(&user)&&static_cast<unsigned>(user)==pool.profile){
                            if(kind=="cover"&&!source.cache_id.empty()){
                                const auto rev=cover_rev_hex.empty()?fnv16(source.cache_id):cover_rev_hex;
                                (void)trofy::save_cover_fast(wire.key,rev,image);
                            }
                            if((kind=="cover"||kind=="background")&&std::strncmp(wire.key,"custom_gallery/",15)!=0){
                                (void)trofy::save_artwork(pool.profile,kind,wire.key,image);
                            }
                            if((kind=="mediaThumb"||kind=="cover"||kind=="background")&&!source.cache_id.empty()){
                                auto key_hex=stat_cache_hex.empty()?trofy::thumb_cache_key(kind,source.cache_id):stat_cache_hex;
                                if(kind=="mediaThumb")(void)trofy::save_gallery_jpeg(key_hex,image);
                                else (void)trofy::save_thumb(key_hex,image);
                            }
                        }
                    }
#endif
                }
#ifdef TROFY_DISK_HELPER
                }
#endif
            }
            if(!image.argb.empty()){
                const std::size_t need=image.argb.size()*4;
                std::lock_guard<std::mutex> lock(pool.budget_mutex);
                if(need<=pool.budget_left){
                    pool.budget_left-=need;
                    pool.results[i].image=std::move(image);
                    pool.results[i].failure=0;
                }else{
                    pool.results[i].failure=3;
                }
            }else{
                pool.results[i].failure=failure;
            }
        };
        // Run up to 6 concurrent decode workers (1 item runs directly inline to save thread creation overhead).
        const unsigned workers=batch.count<=1?1u:std::min<unsigned>(batch.count,captures?2u:6u);
        if(workers==1u){
            decode_one(0);
        }else{
            struct Runner { Pool* pool; decltype(&decode_one) fn; };
            Runner runner{&pool,&decode_one};
            auto entry=[](void* arg)->void*{
                auto* r=static_cast<Runner*>(arg);
                for(;;){
                    const unsigned idx=r->pool->next.fetch_add(1,std::memory_order_relaxed);
                    if(idx>=r->pool->batch->count||r->pool->canceled->load()||!trofy_payload_connected())break;
                    (*r->fn)(idx);
                }
                return nullptr;
            };
            pthread_t threads[5]{};
            unsigned spawned=0;
            pthread_attr_t attr;
            const bool have_attr=(pthread_attr_init(&attr)==0);
            if(have_attr)(void)pthread_attr_setstacksize(&attr,2*1024*1024);
            for(unsigned w=0;w+1<workers;w++){
                if(pthread_create(&threads[spawned],have_attr?&attr:nullptr,entry,&runner)==0)spawned++;
            }
            if(have_attr)pthread_attr_destroy(&attr);
            entry(&runner);
            for(unsigned w=0;w<spawned;w++)pthread_join(threads[w],nullptr);
        }
        for(unsigned i=0;i<batch.count;i++){
            if(sceUserServiceGetForegroundUser(&current)||static_cast<unsigned>(current)!=request.profile)return 1;
            auto& res=pool.results[i];
            trofy::ArtWireImage info{res.image.argb.empty()?res.failure:0u,res.image.width,res.image.height,i};
            trofy::ReaderFrame response{{'T','F','I','3'},request.profile,request.nonce,static_cast<unsigned>(sizeof info+res.image.argb.size()*4),0};
            if(!send(&response,sizeof response)||!send(&info,sizeof info)||(!res.image.argb.empty()&&!send(res.image.argb.data(),res.image.argb.size()*4)))return 1;
        }
        return 0;
    }
    trofy::PageRequest page;unsigned budget=request.amount;
    if(!memcmp(request.magic,"TFD3",4)){
        trofy::PageWireRequest wire{};if(request.amount!=sizeof wire)return 1;
        auto q=reinterpret_cast<unsigned char*>(&wire);size_t remaining=sizeof wire;
        while(remaining&&Clock::now()<deadline){pollfd fd{STDIN_FILENO,POLLIN,0};if(poll(&fd,1,100)<=0)continue;
            auto n=read(STDIN_FILENO,q,remaining);if(n<=0)return 1;q+=n;remaining-=n;}
        if(remaining||!memchr(wire.game,0,sizeof wire.game)||!memchr(wire.cursor,0,sizeof wire.cursor)
           ||!wire.budget_ms||wire.budget_ms>2400||(wire.kind!=1&&wire.kind!=2&&wire.kind!=3&&wire.kind!=4))return 1;
        if(wire.kind==4){
            page={"","media-index",""};
        }else{
            page={wire.game,wire.kind==2?"media":"game",wire.cursor};
            if(wire.kind==3){if(page.cursor.size()<5||page.cursor[4]!='/'||page.cursor.substr(0,4).find_first_not_of("0123456789")!=std::string::npos)return 1;
                page.kind="trophy:"+page.cursor.substr(0,4);page.cursor.erase(0,5);}
        }
        budget=wire.budget_ms;
    }
#ifdef TROFY_DISK_HELPER
    const bool disk=trofy::initialize_store(request.profile);
    // Send the last good profile index before touching live data. Both replies
    // share one upload and nonce. A timeout during collection leaves a usable index.
    if(disk&&!memcmp(request.magic,"TFQ3",4)){
        auto saved=trofy::parse_catalog(trofy::public_catalog(trofy::cached_catalog(request.profile)));
        if(trofy::valid_catalog(saved)&&!saved["games"].empty()){
            saved["_store"]={{"disk",true},{"preferences",trofy::cached_preferences(request.profile)}};
            saved["diagnostics"]=trofy::CatalogJson::array({"CACHE:DISK","CACHE:REFRESH_FAILED"});
            auto bytes=saved.dump();
            if(bytes.size()>trofy::reader_max_bytes){
                saved["trophies"]=trofy::CatalogJson::array();
                for(auto& game:saved["games"])game["detailLoaded"]=false;
                saved["detailsDeferred"]=true;bytes=saved.dump();
            }
            if(bytes.size()<=trofy::reader_max_bytes){
                trofy::ReaderFrame frame{{'T','F','C','3'},request.profile,request.nonce,static_cast<unsigned>(bytes.size()),0};
                if(!send(&frame,sizeof frame)||!send(bytes.data(),bytes.size()))return 1;
            }
        }
        // Optional startup avatar travels on the catalog socket, outside JSON.
        trofy::OriginalImage avatar;
        if(!load_avatar(request.profile,avatar)){
            trofy::ArtWireImage info{0,avatar.width,avatar.height,0};
            auto bytes=static_cast<unsigned>(avatar.argb.size()*4);
            trofy::ReaderFrame frame{{'T','F','I','3'},request.profile,request.nonce,bytes+static_cast<unsigned>(sizeof info),0};
            if(!send(&frame,sizeof frame)||!send(&info,sizeof info)||!send(avatar.argb.data(),bytes))return 1;
        }
    }
#endif
    auto data=trofy::collect(roots,request.profile,canceled,budget,page);
#ifdef TROFY_DISK_HELPER
    if(sceUserServiceGetForegroundUser(&current)||static_cast<unsigned>(current)!=request.profile||!trofy_payload_connected())return 1;
    if(page.kind=="media-index"){
        if(disk)trofy::update_recent_memories(request.profile,data);
    }else{
        if(disk)data=trofy::update_catalog(request.profile,data);
        auto snapshot=trofy::parse_catalog(trofy::public_catalog(data));
        if(trofy::valid_catalog(snapshot)){
            snapshot["diagnostics"].push_back(trofy::store_mode());
            if(page.game.empty())snapshot["_store"]={{"disk",disk},{"preferences",disk?trofy::cached_preferences(request.profile):std::string{}}};
            data=snapshot.dump();
            if(data.size()>trofy::reader_max_bytes){
                snapshot["trophies"]=trofy::CatalogJson::array();
                for(auto& game:snapshot["games"])game["detailLoaded"]=false;
                snapshot["partial"]=true;snapshot["detailsDeferred"]=true;
                snapshot["diagnostics"].push_back("CACHE:WIRE_DETAILS_DEFERRED");data=snapshot.dump();
            }
        }
    }
#endif
    if(data.empty()||data.size()>trofy::reader_max_bytes||!trofy_payload_connected())return 1;
    trofy::ReaderFrame response{{'T','F','R','2'},request.profile,request.nonce,static_cast<unsigned>(data.size()),0};
    return send(&response,sizeof response)&&send(data.data(),data.size())?0:1;
}
