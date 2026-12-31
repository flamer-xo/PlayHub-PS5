// GPL-3.0-or-later. Fixed-loopback client; bounded foreground requests only.
#include "reader_broker.hpp"
#include "reader_socket.hpp"
#include "reader_protocol.hpp"
#include "system_language.hpp"
#include <chrono>
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cerrno>
#include <charconv>
#include <mutex>
#include <thread>
#include <set>
extern "C" {
int sceNetInit(void);int sceNetTerm(void);
int sceNetPoolCreate(const char*,int,int);int sceNetPoolDestroy(int);
int sceNetSocket(const char*,int,int,int);int sceNetSocketClose(int);
int sceNetShutdown(int,int);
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
// sceNetInit/Term are process-wide. A short artwork request must never tear
// down networking underneath a playing clip or the web notification stream.
std::mutex network_mutex,web_mutex;
unsigned clients=0,web_profile=0;
bool owns_network=false;
std::set<int> active_sockets;
ReaderSocket web;
constexpr int no_signal=0x20000; // FreeBSD MSG_NOSIGNAL
int net_error(){
    auto e=static_cast<unsigned>(*sceNetErrnoLoc());
    return static_cast<int>((e&0xffffff00u)==0x80410100u?e&255:e);
}
bool would_block(int e){return e==35||e==EAGAIN||e==EWOULDBLOCK;}
bool transient(int e){
    return would_block(e)||e==54||e==ECONNRESET||e==EPIPE||e==61||e==ECONNREFUSED||
           e==60||e==ETIMEDOUT||e==ECONNABORTED;
}
struct Address {std::uint8_t length,family;std::uint16_t port;std::uint32_t ip;std::uint16_t vport;std::uint8_t zero[6];};
std::string failure(const char* code){return std::string("{\"mode\":\"unavailable\",\"games\":[],\"trophies\":[],\"memories\":[],\"diagnostics\":[\"")+code+"\"]}";}
}
// Signal EOF to helpers on system focus loss. Owners retain their descriptors
// until their transfers unwind, preventing a close/reuse race on the render thread.
void interrupt_reader_sessions(){
    std::lock_guard lock(network_mutex);
    for(int socket:active_sockets)(void)sceNetShutdown(socket,2);
}
void ReaderSocket::close(){
    std::lock_guard lock(network_mutex);
    if(fd>=0){
        active_sockets.erase(fd);
        sceNetSocketClose(fd);fd=-1;
    }
    if(pool>=0){
        sceNetPoolDestroy(pool);pool=-1;
        if(!--clients&&owns_network)sceNetTerm();
    }
}
bool ReaderSocket::transfer(void* data,std::size_t size,bool sending,const std::atomic<bool>& cancel,Clock::time_point until){
    auto p=static_cast<unsigned char*>(data);
    while(size){
        if(cancel||Clock::now()>=until){error=cancel?ECANCELED:ETIMEDOUT;return false;}
        auto chunk=std::min<std::size_t>(size,32768);
        int n=sending?sceNetSend(fd,p,chunk,no_signal):sceNetRecv(fd,p,chunk,0);
        if(n<0){
            error=net_error();
            if(error==EINTR)continue;
            if(would_block(error)||error==ETIMEDOUT||error==60){
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
                continue;
            }
            return false;
        }
        if(!n||static_cast<std::size_t>(n)>chunk){error=n?EIO:ECONNRESET;return false;}
        p+=n;size-=n;
    }
    error=0;return true;
}
bool ReaderSocket::start(const std::atomic<bool>& cancel,Clock::time_point until,
                         std::unique_lock<std::mutex>& gate,std::string& stage,unsigned* total_attempts){
    unsigned local_attempts=0;
    auto& attempts=total_attempts?*total_attempts:local_attempts;
    error=0;
    if(trofy_reader_elf_size<64||trofy_reader_elf_size>6*1024*1024){stage="LOADER:PAYLOAD_SIZE";return false;}
    auto alive=[&]{return !cancel&&Clock::now()<until;};
    gate=std::unique_lock<std::mutex>(broker_mutex,std::defer_lock);
    stage="LOADER:BUSY";
    while(!gate.try_lock()){
        if(!alive())return false;
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    const auto available=std::chrono::duration_cast<std::chrono::milliseconds>(until-Clock::now()).count();
    const auto unit=std::clamp<long long>((available-500)/7,5,400);
    while(attempts<4 && alive()){
        const unsigned attempt=attempts++;
        if(attempt){
            close();
            const auto resume=Clock::now()+std::chrono::milliseconds(unit*(1<<(attempt-1)));
            while(alive() && Clock::now()<resume)std::this_thread::sleep_for(std::chrono::milliseconds(5));
            if(!alive())break;
        }
        {
            std::lock_guard<std::mutex> lock(network_mutex);
            if(!clients)owns_network=sceNetInit()==0;
            pool=sceNetPoolCreate("trofy-local-reader",65536,0);
            if(pool<0){if(!clients&&owns_network)sceNetTerm();stage="LOADER:NETWORK_INIT";return false;}
            ++clients;
        }
        fd=sceNetSocket("trofy-loopback",2,1,6);
        if(fd<0){stage="LOADER:SOCKET";error=net_error();return false;}
        {
            std::lock_guard lock(network_mutex);
            active_sockets.insert(fd);
        }
        int yes=1;
        (void)sceNetSetsockopt(fd,0xffff,0x0800,&yes,sizeof yes); // SO_NOSIGPIPE
        (void)sceNetSetsockopt(fd,0xffff,0x0004,&yes,sizeof yes); // SO_REUSEADDR
        (void)sceNetSetsockopt(fd,0xffff,0x1200,&yes,sizeof yes); // SO_NBIO
        for(int option:{0x1105,0x1106,0x1109}){
            int value=option==0x1109?300000:100000;
            if(sceNetSetsockopt(fd,0xffff,option,&value,sizeof value)<0){stage="LOADER:TIMEOUT_OPTION";error=net_error();return false;}
        }
        Address address{16,2,0x3d23,0x0100007f,0,{}};
        const auto connect_end=std::min(until,Clock::now()+std::chrono::milliseconds(300));
        do {
            if(sceNetConnect(fd,&address,sizeof address)==0){error=0;break;}
            error=net_error();
            if(error==EISCONN||error==56){error=0;break;}
            if(error!=EINPROGRESS&&error!=EALREADY&&error!=36&&error!=37)break;
            error=ETIMEDOUT;
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }while(alive()&&Clock::now()<connect_end);
        const auto ready_end=std::min(until,Clock::now()+std::chrono::milliseconds(900));
        if(error)stage="LOADER:CONNECT";
        else if(!transfer(const_cast<unsigned char*>(trofy_reader_elf),trofy_reader_elf_size,true,cancel,ready_end))stage="LOADER:SEND_ELF";
        else{
            char ready[4];
            if(transfer(ready,sizeof ready,false,cancel,ready_end)){
                if(!std::memcmp(ready,reader_ready,4))return true;
                char code[64];std::snprintf(code,sizeof code,"LOADER:UNSUPPORTED_PROTOCOL:RX_%02X%02X%02X%02X",
                    static_cast<unsigned char>(ready[0]),static_cast<unsigned char>(ready[1]),
                    static_cast<unsigned char>(ready[2]),static_cast<unsigned char>(ready[3]));
                stage=code;return false;
            }
            stage="LOADER:NOT_READY";
        }
        // Never replay a request after the peer could have acted on it.
        if(!transient(error))break;
    }
    close();return false;
}
// TFW1 is a separate process. Keep its inherited, profile-bound socket for
// change notifications and private Range reads. No additional listener.
void close_web_session(){
    std::lock_guard<std::mutex> lock(web_mutex);
    web.close();web_profile=0;
}
void receive_web_events(){
    std::unique_lock<std::mutex> lock(web_mutex,std::try_to_lock);
    if(!lock||web.fd<0)return;
    char event;
    int n=sceNetRecv(web.fd,&event,1,0x80); // MSG_DONTWAIT
    if(n==1&&(event=='A'||event=='D'))avatar_change=event=='A'?1:-1;
    else if(n==0)web.close();
    else if(n<0){
        const int error=net_error();
        if(error!=EINTR&&!would_block(error))web.close();
    }
}
bool web_range(unsigned profile,const std::string& key,const std::atomic<bool>& cancel,
               std::uint64_t first,std::uint64_t last,std::uint64_t& total,int& status,std::string& body){
    if(!valid_video_stream_key(key.data(),key.size())||last<first||last-first>=256*1024)return false;
    std::unique_lock<std::mutex> lock(web_mutex,std::defer_lock);
    const auto until=Clock::now()+std::chrono::seconds(3);
    while(!lock.try_lock()){
        if(cancel||Clock::now()>=until)return false;
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    if(web.fd<0||profile!=web_profile||cancel)return false;
    auto query="GET /clip HTTP/1.1\r\nHost: localhost\r\nX-Clip: "+key+"\r\nRange: bytes="+
        std::to_string(first)+"-"+std::to_string(last)+"\r\n\r\n";
    auto fail=[](){web.close();return false;};
    // Drain a single bounded reply even on cancellation. Leaving a partial
    // response would desynchronize the Web helper's notification channel.
    static const std::atomic<bool> drain{false};
    if(!web.transfer(query.data(),query.size(),true,drain,until))return fail();
    std::string header;
    while(header.size()<256&&!header.ends_with("\r\n\r\n")){
        char ch;
        if(!web.transfer(&ch,1,false,drain,until))return fail();
        if(header.empty()&&(ch=='A'||ch=='D')){avatar_change=ch=='A'?1:-1;continue;}
        header+=ch;
    }
    if(!header.starts_with("HTTP/1.1 206 ")){
        if(header=="HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\n\r\n"){status=404;return false;}
        return fail();
    }
    std::string_view tail(header);
    auto field=[&](std::string_view prefix,std::uint64_t& value){
        if(!tail.starts_with(prefix))return false;
        tail.remove_prefix(prefix.size());
        auto parsed=std::from_chars(tail.data(),tail.data()+tail.size(),value);
        if(parsed.ec!=std::errc{})return false;
        tail.remove_prefix(parsed.ptr-tail.data());return true;
    };
    std::uint64_t start=0,end=0,size=0,length=0;
    if(!field("HTTP/1.1 206 Partial Content\r\nContent-Range: bytes ",start)||!field("-",end)||
       !field("/",size)||!field("\r\nContent-Length: ",length)||tail!="\r\n\r\n"||
       start!=first||end>last||end<first||end>=size||length!=end-first+1||size>INT64_MAX)return fail();
    body.resize(length);
    if(!web.transfer(body.data(),length,false,drain,until))return fail();
    status=206;total=size;return !cancel;
}
static std::string request_catalog(ReaderSocket& net,unsigned& attempts,unsigned profile,std::atomic<bool>& cancel,
                                   Clock::time_point deadline,const PageRequest& page){
    std::unique_lock<std::mutex> gate;
    std::string stage;
    if(!net.start(cancel,deadline,gate,stage,&attempts))return failure(stage.c_str());
    auto transfer=[&](void* data,std::size_t size,bool send){return net.transfer(data,size,send,cancel,deadline);};
    auto receive=[&](void* data,std::size_t size){return transfer(data,size,false);};
    auto nonce=static_cast<std::uint64_t>(Clock::now().time_since_epoch().count());if(!nonce)nonce=1;
    int remaining=static_cast<int>(std::chrono::duration_cast<std::chrono::milliseconds>(deadline-Clock::now()).count());
    if(remaining<400)return failure("LOADER:DEADLINE");
    ReaderFrame request{{'T','F','Q','2'},profile,nonce,static_cast<unsigned>(std::min(2400,remaining-200)),0};
    request.reserved=language_tag(reader_language_id.load());
    PageWireRequest query{};
    const bool preferences=page.kind=="preferences";
    const bool playtime=page.kind=="playtime";
    const bool web_request=page.kind=="web"||page.kind=="web-entropy";
    if(page.kind=="startup")std::memcpy(request.magic,"TFQ3",4);
    else if(web_request){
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
    }else if(!page.game.empty()){
        if(page.game.size()!=9||page.cursor.size()>100||(page.kind!="game"&&page.kind!="media"&&!(page.kind.size()==11&&page.kind.substr(0,7)=="trophy:"&&page.kind.find_first_not_of("0123456789",7)==std::string::npos)))return failure("PAGE:INVALID");
        query.budget_ms=request.amount;query.kind=page.kind=="media"?2:page.kind=="game"?1:3;
        auto cursor=page.kind.substr(0,7)=="trophy:"?page.kind.substr(7)+"/"+page.cursor:page.cursor;
        if(cursor.size()>=sizeof query.cursor)return failure("PAGE:INVALID");
        std::memcpy(query.game,page.game.c_str(),10);std::memcpy(query.cursor,cursor.c_str(),cursor.size()+1);
        std::memcpy(request.magic,"TFD3",4);request.amount=sizeof query;
    }
    if(!transfer(&request,sizeof request,true)||((preferences||playtime)&&!transfer(const_cast<char*>(page.cursor.data()),page.cursor.size(),true))||((!page.game.empty()||page.kind=="media-index")&&!transfer(&query,sizeof query,true)))return failure("LOADER:SEND_REQUEST");
    ReaderFrame response{};
    if(!receive(&response,sizeof response))return failure("LOADER:REPLY");
    std::string cached;
    if(page.kind=="startup"&&reader_frame(response,"TFC3",profile,nonce,reader_max_bytes)){
        cached.resize(response.amount);
        if(!receive(cached.data(),cached.size()))return failure("LOADER:SHORT_CACHE");
        {
            std::lock_guard lock(snapshot_mutex);
            snapshot_profile=profile;
            disk_snapshot=cached;
        }
        if(!receive(&response,sizeof response))return cached;
    }
    if(page.kind=="startup"&&reader_frame(response,"TFI3",profile,nonce,512*512*4+sizeof(ArtWireImage))){
        ArtWireImage info{};
        if(!receive(&info,sizeof info)||info.status||info.index||!info.width||!info.height||
           std::uint64_t(info.width)*info.height>512*512||response.amount!=sizeof info+info.width*info.height*4)
            return cached.empty()?failure("LOADER:INVALID_AVATAR"):cached;
        OriginalImage image;
        image.width=info.width;image.height=info.height;image.argb.resize(info.width*info.height);
        if(!receive(image.argb.data(),image.argb.size()*4))return cached.empty()?failure("LOADER:SHORT_AVATAR"):cached;
        {
            std::lock_guard<std::mutex> lock(avatar_mutex);
            startup_avatar=std::move(image);avatar_profile=profile;avatar_change=2;
        }
        if(!receive(&response,sizeof response))return cached.empty()?failure("LOADER:REPLY"):cached;
    }
    if(!reader_frame(response,"TFR2",profile,nonce,web_request?128:reader_max_bytes))
        return cached.empty()?failure("LOADER:INVALID_FRAME"):cached;
    std::string result(response.amount,'\0');
    if(!receive(result.data(),result.size()))return cached.empty()?failure("LOADER:SHORT_RESULT"):cached;
    if(!cached.empty() && result.find("\"mode\":\"unavailable\"")!=std::string::npos)return cached;
    if(page.kind=="web"){
        std::lock_guard<std::mutex> lock(web_mutex);
        if(web.fd>=0&&web_profile==profile)return result;
        web.close();web_profile=profile;
        std::swap(net.fd,web.fd);std::swap(net.pool,web.pool);
    }
    return result;
}
std::string read_through_loader(unsigned profile,std::atomic<bool>& cancel,int budget_ms,const PageRequest& page){
    if(cancel||budget_ms<500)return failure("LOADER:DEADLINE");
    const auto deadline=Clock::now()+std::chrono::milliseconds(std::min(budget_ms,3500));
    const bool read_only=page.kind.empty()||page.kind=="startup"||page.kind=="media-index"||!page.game.empty();
    unsigned attempts=0;
    for(;;){
        ReaderSocket net;
        const auto before=attempts;
        auto result=request_catalog(net,attempts,profile,cancel,deadline,page);
        // Only retry interrupted idempotent reads. Keep one total deadline and
        // attempt count across both the handshake and the framed response.
        if(!read_only||cancel||attempts<=before||attempts>=4||!transient(net.error)||
           Clock::now()+std::chrono::milliseconds(500)>=deadline||
           result.find("\"LOADER:")==std::string::npos)return result;
    }
}
std::vector<ArtReply> read_original_batch(unsigned profile,std::atomic<bool>& cancel,int budget_ms,
                                         const std::vector<ArtRequest>& requests,std::size_t pixel_budget){
    std::vector<ArtReply> results;for(const auto& request:requests)results.push_back({request,{},"ART:INCOMPLETE"});
    if(requests.empty()||requests.size()>art_batch_max||pixel_budget>original_transport_budget)return results;
    const bool captures=std::any_of(requests.begin(),requests.end(),[](const auto& r){
        return r.kind=="photo"||r.kind=="mediaThumb";
    });
    auto deadline=Clock::now()+std::chrono::milliseconds(std::min(captures?11000:6000,budget_ms));
    auto alive=[&]{return !cancel.load()&&Clock::now()<deadline;};
    if(!alive()||budget_ms<500||trofy_reader_elf_size<64||trofy_reader_elf_size>6*1024*1024)return results;
    ArtWireBatch batch{};batch.count=requests.size();batch.pixel_budget=pixel_budget;
    for(std::size_t i=0;i<requests.size();i++){
        auto& out=batch.requests[i];const auto& request=requests[i];
        out.kind=request.kind=="cover"?1:request.kind=="background"?2:request.kind=="trophy"?3
            :request.kind=="mediaThumb"?4:request.kind=="photo"?5:request.kind=="avatar"?6:0;
        if(!out.kind||request.key.empty()||request.key.size()>=sizeof out.key
           ||!valid_art_key(request.kind,request.key))return results;
        std::memcpy(out.key,request.key.data(),request.key.size());
    }
    std::unique_lock<std::mutex> gate;
    ReaderSocket net;std::string stage;
    auto failed=[&](const std::string& where){
        for(auto& reply:results)if(reply.request.kind=="photo"&&reply.error=="ART:INCOMPLETE")
            reply.error=where+" errno="+std::to_string(net.error);
        return std::move(results);
    };
    if(!net.start(cancel,deadline,gate,stage))return failed(stage);
    auto transfer=[&](void* data,std::size_t size,bool send){return net.transfer(data,size,send,cancel,deadline);};
    int remaining=static_cast<int>(std::chrono::duration_cast<std::chrono::milliseconds>(deadline-Clock::now()).count());
    if(remaining<400)return results;
    batch.budget_ms=captures?std::min(8000,remaining-300):std::min(4000,remaining-200);
    auto nonce=static_cast<std::uint64_t>(Clock::now().time_since_epoch().count());if(!nonce)nonce=1;
    unsigned batch_bytes=16+batch.count*sizeof(ArtWireRequest);
    ReaderFrame request{{'T','F','A','3'},profile,nonce,batch_bytes,0};
    request.reserved=language_tag(reader_language_id.load());
    if(!transfer(&request,sizeof request,true)||!transfer(&batch,batch_bytes,true))return failed("TFA3 send");
    for(std::size_t i=0;i<results.size();i++){
        const bool photo=requests[i].kind=="photo";
        const auto pixel_limit=photo?photo_pixel_limit:original_image_pixels;
        ReaderFrame frame{};ArtWireImage image{};
        if(!transfer(&frame,sizeof frame,false)
           ||!reader_frame(frame,"TFI3",profile,nonce,pixel_limit*4+sizeof image)
           ||frame.amount<sizeof image||!transfer(&image,sizeof image,false)||image.index!=i)return failed("TFI3 header");
        if(image.status){
            const unsigned status=image.status&255,detail=image.status>>8;
            if(!status||status>8||image.width||image.height||frame.amount!=sizeof image||
               (detail&&(!photo||status!=1||detail>65535)))return failed("TFI3 status");
            if(photo&&status!=3){
                const char* where=status==1?"photo open/read":status==2?"photo decode":"photo deadline";
                results[i].error=std::string(where)+" errno="+std::to_string(status==4?ETIMEDOUT:detail);
            }else results[i].error="ART:ERROR:"+std::to_string(status);
            continue;
        }
        auto pixels=std::uint64_t(image.width)*image.height;
        if(!image.width||!image.height||image.width>8192||image.height>8192||pixels>pixel_limit
           ||frame.amount!=sizeof image+pixels*4||pixels*4>pixel_budget)return failed("TFI3 size");
        auto& out=results[i];out.image.argb.resize(pixels);
        if(!transfer(out.image.argb.data(),pixels*4,false)){out.image={};return failed("TFI3 pixels");}
        out.image.width=image.width;out.image.height=image.height;
        out.image.opaque=std::all_of(out.image.argb.begin(),out.image.argb.end(),[](auto pixel){return (pixel>>24)==255;});
        out.error.clear();pixel_budget-=pixels*4;
    }
    return results;
}
}
