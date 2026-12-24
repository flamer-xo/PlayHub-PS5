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
#include <netinet/in.h>
#include <poll.h>
#include <signal.h>
#include <sys/socket.h>
#include <unistd.h>
extern "C" int sceUserServiceInitialize(void*);
extern "C" int sceUserServiceGetForegroundUser(int*);
#if defined(TROFY_READER_TEST) && defined(TROFY_DISK_HELPER)
const char* trofy_store_test_root=nullptr;
#endif
namespace {using Clock=std::chrono::steady_clock;auto last_probe=Clock::time_point{};bool connected=true;
#ifdef TROFY_WEB_HELPER
bool serving_web=false;
#endif
}
extern "C" bool trofy_payload_connected(){
#ifdef TROFY_WEB_HELPER
    if(serving_web)return true;
#endif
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
        &&!trofy::reader_request_frame(request,"TFA3",sizeof(trofy::ArtWireBatch))
        &&!trofy::reader_request_frame(request,"TFD3",sizeof(trofy::PageWireRequest))
#ifdef TROFY_DISK_HELPER
        &&!trofy::reader_request_frame(request,"TFS4",4096)
        &&!trofy::reader_request_frame(request,"TFS5",1024)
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
        while(size){pollfd fd{STDOUT_FILENO,POLLOUT,0};if(poll(&fd,1,100)<=0)return false;
            auto n=write(STDOUT_FILENO,q,std::min<size_t>(size,32768));if(n<=0)return false;q+=n;size-=n;}return true;};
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
            shutdown(STDOUT_FILENO,SHUT_RDWR);
            return sent;
        });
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
    // Read the remaining request body before potentially slower folder fsyncs.
#endif
    std::atomic<bool> canceled{false};
    if(!memcmp(request.magic,"TFA3",4)){
        trofy::ArtWireBatch batch{};
        if(request.amount<16)return 1;
        auto q=reinterpret_cast<unsigned char*>(&batch);size_t amount=request.amount;
        while(amount&&Clock::now()<deadline){pollfd fd{STDIN_FILENO,POLLIN,0};if(poll(&fd,1,100)<=0)continue;
            auto n=read(STDIN_FILENO,q,amount);if(n<=0)return 1;q+=n;amount-=n;}
        if(amount||!batch.count||batch.count>trofy::art_batch_max||request.amount!=16+batch.count*sizeof(trofy::ArtWireRequest)
           ||!batch.budget_ms||batch.budget_ms>4000||batch.reserved||batch.pixel_budget>trofy::original_transport_budget)return 1;
#ifdef TROFY_DISK_HELPER
        const bool disk=trofy::initialize_store(request.profile);
#endif
        auto until=Clock::now()+std::chrono::milliseconds(batch.budget_ms);
        for(unsigned i=0;i<batch.count;i++){
            auto& wire=batch.requests[i];if(!memchr(wire.key,0,sizeof wire.key))return 1;
            std::string kind=wire.kind==1?"cover":wire.kind==2?"background":wire.kind==3?"trophy":wire.kind==4?"mediaThumb":wire.kind==5?"photo":"";
            if(kind.empty())return 1;
            trofy::OriginalImage image;
            unsigned failure=batch.pixel_budget<4?3:4; // Free pixel budget, deadline or closed transport.
            auto remaining=std::chrono::duration_cast<std::chrono::milliseconds>(until-Clock::now()).count();
            if(remaining>0&&batch.pixel_budget&&trofy_payload_connected()){
#ifdef TROFY_DISK_HELPER
                bool cached=disk&&trofy::cached_artwork(request.profile,kind,wire.key,image,batch.pixel_budget);
                if(!cached){
#endif
                auto source=trofy::read_original_source(roots,request.profile,{kind,wire.key},canceled,remaining);
                // Distinguish absent/inaccessible sources from decoder rejection.
                // Status 2 covers rejected formats/content/dimension limits;
                // status 3 identifies a known image larger than the free budget.
                failure=source.bytes.empty()?1:2;
                if(source.bytes.empty()&&Clock::now()>=until)failure=4;
                std::size_t required=0;
                if(source.format=="jxr")(void)trofy::original_jxr(source.bytes,image,batch.pixel_budget/4,&required);
                else if(source.format=="dds")(void)trofy::original_dds(source.bytes,image,batch.pixel_budget/4,&required);
                else if(source.format=="custom-png"||source.format=="custom-jpg"){
                    const unsigned max_w=kind=="background"?1280u:kind=="mediaThumb"?960u:512u;
                    const unsigned max_h=kind=="background"?720u:kind=="mediaThumb"?540u:512u;
                    (void)trofy::custom_raster(source.bytes,image,max_w,max_h,batch.pixel_budget/4,&required);
                }
                else (void)trofy::original_raster(source.bytes,image,batch.pixel_budget/4,&required);
                if(required>batch.pixel_budget/4)failure=3;
#ifdef TROFY_DISK_HELPER
                if(disk&&!image.argb.empty()&&trofy_payload_connected()&&std::strncmp(wire.key,"custom_gallery/",15)!=0){
                    int user=-1;if(!sceUserServiceGetForegroundUser(&user)&&static_cast<unsigned>(user)==request.profile)(void)trofy::save_artwork(request.profile,kind,wire.key,image);
                }
                }
#endif
            }
            batch.pixel_budget-=image.argb.size()*4;
            if(sceUserServiceGetForegroundUser(&current)||static_cast<unsigned>(current)!=request.profile)return 1;
            trofy::ArtWireImage info{image.argb.empty()?failure:0u,image.width,image.height,i};
            trofy::ReaderFrame response{{'T','F','I','3'},request.profile,request.nonce,static_cast<unsigned>(sizeof info+image.argb.size()*4),0};
            if(!send(&response,sizeof response)||!send(&info,sizeof info)||(!image.argb.empty()&&!send(image.argb.data(),image.argb.size()*4)))return 1;
        }return 0;
    }
    trofy::PageRequest page;unsigned budget=request.amount;
    if(!memcmp(request.magic,"TFD3",4)){
        trofy::PageWireRequest wire{};if(request.amount!=sizeof wire)return 1;
        auto q=reinterpret_cast<unsigned char*>(&wire);size_t remaining=sizeof wire;
        while(remaining&&Clock::now()<deadline){pollfd fd{STDIN_FILENO,POLLIN,0};if(poll(&fd,1,100)<=0)continue;
            auto n=read(STDIN_FILENO,q,remaining);if(n<=0)return 1;q+=n;remaining-=n;}
        if(remaining||!memchr(wire.game,0,sizeof wire.game)||!memchr(wire.cursor,0,sizeof wire.cursor)
           ||!wire.budget_ms||wire.budget_ms>2400||(wire.kind!=1&&wire.kind!=2&&wire.kind!=3))return 1;
        page={wire.game,wire.kind==2?"media":"game",wire.cursor};
        if(wire.kind==3){if(page.cursor.size()<5||page.cursor[4]!='/'||page.cursor.substr(0,4).find_first_not_of("0123456789")!=std::string::npos)return 1;
            page.kind="trophy:"+page.cursor.substr(0,4);page.cursor.erase(0,5);}
        budget=wire.budget_ms;
    }
#ifdef TROFY_DISK_HELPER
    const bool disk=trofy::initialize_store(request.profile);
#endif
    auto data=trofy::collect(roots,request.profile,canceled,budget,page);
#ifdef TROFY_DISK_HELPER
    if(sceUserServiceGetForegroundUser(&current)||static_cast<unsigned>(current)!=request.profile||!trofy_payload_connected())return 1;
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
#endif
    if(data.empty()||data.size()>trofy::reader_max_bytes||!trofy_payload_connected())return 1;
    trofy::ReaderFrame response{{'T','F','R','2'},request.profile,request.nonce,static_cast<unsigned>(data.size()),0};
    return send(&response,sizeof response)&&send(data.data(),data.size())?0:1;
}
