// GPL-3.0-or-later. Fixed-loopback client; bounded foreground requests only.
#include "reader_broker.hpp"
#include "reader_protocol.hpp"
#include "system_language.hpp"
#include <chrono>
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cerrno>
#include <mutex>
#include <thread>
extern "C" {
int sceNetInit(void);int sceNetTerm(void);
int sceNetPoolCreate(const char*,int,int);int sceNetPoolDestroy(int);
int sceNetSocket(const char*,int,int,int);int sceNetSocketClose(int);
int sceNetConnect(int,const void*,std::uint32_t);
int sceNetSend(int,const void*,std::size_t,int);int sceNetRecv(int,void*,std::size_t,int);
int sceNetSetsockopt(int,int,int,const void*,std::uint32_t);
int* sceNetErrnoLoc(void);
extern const unsigned char trofy_reader_elf[];
extern const unsigned long trofy_reader_elf_size;
}
namespace trofy {
namespace {
using Clock=std::chrono::steady_clock;
std::mutex broker_mutex;
struct Network {
    int initialized=sceNetInit(),pool=sceNetPoolCreate("trofy-local-reader",65536,0),socket=-1;
    ~Network(){if(socket>=0)sceNetSocketClose(socket);if(pool>=0)sceNetPoolDestroy(pool);if(initialized==0)sceNetTerm();}
};
struct Address {std::uint8_t length,family;std::uint16_t port;std::uint32_t ip;std::uint16_t vport;std::uint8_t zero[6];};
std::string failure(const char* code){return std::string("{\"mode\":\"unavailable\",\"games\":[],\"trophies\":[],\"memories\":[],\"diagnostics\":[\"")+code+"\"]}";}
}
std::string read_through_loader(unsigned profile,std::atomic<bool>& cancel,int budget_ms,const PageRequest& page) {
    auto deadline=Clock::now()+std::chrono::milliseconds(std::min(budget_ms,3000));
    auto alive=[&]{return !cancel.load()&&Clock::now()<deadline;};
    if(!alive()||budget_ms<500)return failure("LOADER:DEADLINE");
    if(trofy_reader_elf_size<64||trofy_reader_elf_size>6*1024*1024)return failure("LOADER:PAYLOAD_SIZE");
    std::unique_lock<std::mutex> gate(broker_mutex,std::defer_lock);
    while(!gate.try_lock()){if(!alive())return failure("LOADER:BUSY");std::this_thread::sleep_for(std::chrono::milliseconds(5));}
    if(!alive())return failure("LOADER:DEADLINE");
    Network net;if(net.pool<0)return failure("LOADER:NETWORK_INIT");
    net.socket=sceNetSocket("trofy-loopback",2,1,6);if(net.socket<0)return failure("LOADER:SOCKET");
    int timeout=100000,connect=300000;
    for(int option:{0x1105,0x1106,0x1109}){
        int value=option==0x1109?connect:timeout;
        if(sceNetSetsockopt(net.socket,0xffff,option,&value,sizeof value)<0)return failure("LOADER:TIMEOUT_OPTION");
    }
    // Fixed 127.0.0.1:9021; no configurable destinations or external network.
    Address address{16,2,0x3d23,0x0100007f,0,{}};
    if(sceNetConnect(net.socket,&address,sizeof address)<0)return failure("LOADER:CONNECT");
    auto transfer=[&](void* data,std::size_t size,bool send){
        auto p=static_cast<unsigned char*>(data);
        while(size&&alive()){
            int n=send?sceNetSend(net.socket,p,std::min<std::size_t>(size,32768),0):sceNetRecv(net.socket,p,std::min<std::size_t>(size,32768),0);
            if(n<=0||static_cast<std::size_t>(n)>size)return false;
            p+=n;size-=n;
        }return !size;
    };
    if(!transfer(const_cast<unsigned char*>(trofy_reader_elf),trofy_reader_elf_size,true))return failure("LOADER:SEND_ELF");
    // The trusted loader may need time to create the child. All waits still
    // stop at the launch deadline; EAGAIN is handled only on receives.
    auto receive=[&](void* bytes,std::size_t count){
        auto p=static_cast<unsigned char*>(bytes);
        while(count&&alive()){
            int n=sceNetRecv(net.socket,p,std::min<std::size_t>(count,32768),0);
            if(n==0)return false;
            if(n<0){auto error=static_cast<std::uint32_t>(*sceNetErrnoLoc());
                if(error==EAGAIN||error==ETIMEDOUT||error==0x80410123u||error==0x8041013cu)continue;
                return false;}
            if(static_cast<std::size_t>(n)>count)return false;
            p+=n;count-=n;
        }return !count;
    };
    // Wait until the SDK and user service have initialized, then budget the
    // query from the actual remaining time, not from before process startup.
    char ready[4];
    if(!receive(ready,sizeof ready))return failure("LOADER:NOT_READY");
    if(std::memcmp(ready,reader_ready,4)){
        // Four bounded hexadecimal bytes distinguish loader output/startup
        // errors without exposing arbitrary text or accepting a wrong peer.
        char code[64];std::snprintf(code,sizeof code,"LOADER:UNSUPPORTED_PROTOCOL:RX_%02X%02X%02X%02X",
            static_cast<unsigned char>(ready[0]),static_cast<unsigned char>(ready[1]),
            static_cast<unsigned char>(ready[2]),static_cast<unsigned char>(ready[3]));
        return failure(code);
    }
    auto nonce=static_cast<std::uint64_t>(Clock::now().time_since_epoch().count());if(!nonce)nonce=1;
    int remaining=static_cast<int>(std::chrono::duration_cast<std::chrono::milliseconds>(deadline-Clock::now()).count());
    if(remaining<400)return failure("LOADER:DEADLINE");
    ReaderFrame request{{'T','F','Q','2'},profile,nonce,static_cast<unsigned>(std::min(2400,remaining-200)),0};
    request.reserved=language_tag(reader_language_id.load());
    PageWireRequest query{};
    const bool preferences=page.kind=="preferences";
    const bool playtime=page.kind=="playtime";
    const bool web=page.kind=="web"||page.kind=="web-entropy";
    if(web){
        if(!page.game.empty()||!page.cursor.empty())return failure("WEB:INVALID");
        std::memcpy(request.magic,page.kind=="web"?"TFW1":"TFW2",4);request.amount=1;
    }else if(preferences){
        if(!page.game.empty()||page.cursor.empty()||page.cursor.size()>4096)return failure("STORE:INVALID_REQUEST");
        std::memcpy(request.magic,"TFS4",4);request.amount=page.cursor.size();
    }else if(playtime){
        if(!page.game.empty()||page.cursor.empty()||page.cursor.size()>1024)return failure("PLAYTIME:INVALID_REQUEST");
        std::memcpy(request.magic,"TFS5",4);request.amount=page.cursor.size();
    }else if(page.kind=="media-index"){
        if(!page.game.empty()||!page.cursor.empty())return failure("PAGE:INVALID");
        query.budget_ms=request.amount;query.kind=4;
        std::memcpy(query.game,"ALLGAMES0",10);query.cursor[0]='\0';
        std::memcpy(request.magic,"TFD3",4);request.amount=sizeof query;
    }else if(page.kind=="avatar-rev"){
        if(!page.game.empty()||!page.cursor.empty())return failure("PAGE:INVALID");
        query.budget_ms=request.amount;query.kind=5;
        std::memcpy(query.game,"AVATARREV",10);query.cursor[0]='\0';
        std::memcpy(request.magic,"TFD3",4);request.amount=sizeof query;
    }else if(!page.game.empty()){
        if(page.game.size()!=9||page.cursor.size()>100||(page.kind!="game"&&page.kind!="media"&&!(page.kind.size()==11&&page.kind.substr(0,7)=="trophy:"&&page.kind.find_first_not_of("0123456789",7)==std::string::npos)))return failure("PAGE:INVALID");
        query.budget_ms=request.amount;query.kind=page.kind=="media"?2:page.kind=="game"?1:3;
        auto cursor=page.kind.substr(0,7)=="trophy:"?page.kind.substr(7)+"/"+page.cursor:page.cursor;
        if(cursor.size()>=sizeof query.cursor)return failure("PAGE:INVALID");
        std::memcpy(query.game,page.game.c_str(),10);std::memcpy(query.cursor,cursor.c_str(),cursor.size()+1);
        std::memcpy(request.magic,"TFD3",4);request.amount=sizeof query;
    }
    if(!transfer(&request,sizeof request,true)||((preferences||playtime)&&!transfer(const_cast<char*>(page.cursor.data()),page.cursor.size(),true))||((!page.game.empty()||page.kind=="media-index"||page.kind=="avatar-rev")&&!transfer(&query,sizeof query,true)))return failure("LOADER:SEND_REQUEST");
    ReaderFrame response{};
    if(!receive(&response,sizeof response))return failure("LOADER:REPLY");
    if(!reader_frame(response,"TFR2",profile,nonce,web?128:reader_max_bytes))return failure("LOADER:INVALID_FRAME");
    std::string result(response.amount,'\0');
    timeout=100000;
    if(sceNetSetsockopt(net.socket,0xffff,0x1106,&timeout,sizeof timeout)<0)return failure("LOADER:TIMEOUT_OPTION");
    return receive(result.data(),result.size())?result:failure("LOADER:SHORT_RESULT");
}
std::vector<ArtReply> read_original_batch(unsigned profile,std::atomic<bool>& cancel,int budget_ms,
                                         const std::vector<ArtRequest>& requests,std::size_t pixel_budget){
    std::vector<ArtReply> results;for(const auto& request:requests)results.push_back({request,{},"ART:INCOMPLETE"});
    if(requests.empty()||requests.size()>art_batch_max||pixel_budget>original_transport_budget)return results;
    auto deadline=Clock::now()+std::chrono::milliseconds(std::min(6000,budget_ms));
    auto alive=[&]{return !cancel.load()&&Clock::now()<deadline;};
    if(!alive()||budget_ms<500||trofy_reader_elf_size<64||trofy_reader_elf_size>6*1024*1024)return results;
    ArtWireBatch batch{};batch.count=requests.size();batch.pixel_budget=pixel_budget;
    for(std::size_t i=0;i<requests.size();i++){
        auto& out=batch.requests[i];const auto& request=requests[i];
        out.kind=request.kind=="cover"?1:request.kind=="background"?2:request.kind=="trophy"?3
            :request.kind=="mediaThumb"?4:request.kind=="photo"?5:request.kind=="avatar"?6:0;
        if(!out.kind||request.key.empty()||request.key.size()>=sizeof out.key
           ||request.key.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789/_-.")!=std::string::npos)return results;
        std::memcpy(out.key,request.key.data(),request.key.size());
    }
    std::unique_lock<std::mutex> gate(broker_mutex,std::defer_lock);
    while(!gate.try_lock()){if(!alive())return results;std::this_thread::sleep_for(std::chrono::milliseconds(5));}
    if(!alive())return results;
    Network net;if(net.pool<0)return results;
    net.socket=sceNetSocket("trofy-art-reader",2,1,6);if(net.socket<0)return results;
    for(int option:{0x1105,0x1106,0x1109}){
        int timeout=option==0x1109?300000:100000;
        if(sceNetSetsockopt(net.socket,0xffff,option,&timeout,sizeof timeout)<0)return results;
    }
    Address address{16,2,0x3d23,0x0100007f,0,{}};
    if(sceNetConnect(net.socket,&address,sizeof address)<0)return results;
    auto transfer=[&](void* bytes,std::size_t count,bool send){
        auto p=static_cast<unsigned char*>(bytes);
        while(count&&alive()){
            int n=send?sceNetSend(net.socket,p,std::min<std::size_t>(count,32768),0)
                      :sceNetRecv(net.socket,p,std::min<std::size_t>(count,32768),0);
            if(n==0)return false;
            if(n<0){auto error=static_cast<std::uint32_t>(*sceNetErrnoLoc());
                if(!send&&(error==EAGAIN||error==ETIMEDOUT||error==0x80410123u||error==0x8041013cu))continue;
                return false;}
            if(static_cast<std::size_t>(n)>count)return false;p+=n;count-=n;
        }return !count;
    };
    if(!transfer(const_cast<unsigned char*>(trofy_reader_elf),trofy_reader_elf_size,true))return results;
    char ready[4];if(!transfer(ready,4,false)||std::memcmp(ready,reader_ready,4))return results;
    int remaining=static_cast<int>(std::chrono::duration_cast<std::chrono::milliseconds>(deadline-Clock::now()).count());
    if(remaining<400)return results;
    batch.budget_ms=std::min(4000,remaining-200);
    auto nonce=static_cast<std::uint64_t>(Clock::now().time_since_epoch().count());if(!nonce)nonce=1;
    unsigned batch_bytes=16+batch.count*sizeof(ArtWireRequest);
    ReaderFrame request{{'T','F','A','3'},profile,nonce,batch_bytes,0};
    request.reserved=language_tag(reader_language_id.load());
    if(!transfer(&request,sizeof request,true)||!transfer(&batch,batch_bytes,true))return results;
    for(std::size_t i=0;i<results.size();i++){
        ReaderFrame frame{};ArtWireImage image{};
        if(!transfer(&frame,sizeof frame,false)
           ||!reader_frame(frame,"TFI3",profile,nonce,original_image_pixels*4+sizeof image)
           ||frame.amount<sizeof image||!transfer(&image,sizeof image,false)||image.index!=i)return results;
        if(image.status){
            if(image.status>8||image.width||image.height||frame.amount!=sizeof image)return results;
            results[i].error="ART:ERROR:"+std::to_string(image.status);continue;
        }
        auto pixels=std::uint64_t(image.width)*image.height;
        if(!image.width||!image.height||image.width>8192||image.height>8192||pixels>original_image_pixels
           ||frame.amount!=sizeof image+pixels*4||pixels*4>pixel_budget)return results;
        auto& out=results[i];out.image.argb.resize(pixels);
        if(!transfer(out.image.argb.data(),pixels*4,false)){out.image={};return results;}
        out.image.width=image.width;out.image.height=image.height;
        out.image.opaque=std::all_of(out.image.argb.begin(),out.image.argb.end(),[](auto pixel){return (pixel>>24)==255;});
        out.error.clear();pixel_budget-=pixels*4;
    }
    return results;
}
}
