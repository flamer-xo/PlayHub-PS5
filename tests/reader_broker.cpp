// Host-only transport faults; never linked into the PS5 package.
#include "../native/reader_broker.hpp"
#include "../native/reader_protocol.hpp"
#include "../native/reader_socket.hpp"
#include "../native/system_language.hpp"
#include <algorithm>
#include <cassert>
#include <cerrno>
#include <cstring>
#include <string>
#include <thread>
#include <chrono>
namespace {int shutdowns=0;int refused=0,reuse=0,nonblock=0;int mode=0,closed=0,destroyed=0,terminated=0,error=EAGAIN;std::string reply;size_t offset=0;std::atomic<bool>* cancel=nullptr;trofy::ReaderFrame art_request{};}
extern "C" {
extern const unsigned char trofy_reader_elf[64]={0x7f,'E','L','F'};
extern const unsigned long trofy_reader_elf_size=64;
int sceNetInit(){return 0;}int sceNetTerm(){terminated++;return 0;}
int sceNetPoolCreate(const char*,int size,int){assert(size==65536);return 1;}
int sceNetPoolDestroy(int){destroyed++;return 0;}
int sceNetSocket(const char*,int family,int type,int protocol){assert(family==2&&type==1&&protocol==6);return 2;}
int sceNetShutdown(int fd,int how){assert(fd==2&&how==2);++shutdowns;return 0;}
int sceNetSocketClose(int){closed++;return 0;}
int sceNetSetsockopt(int,int,int option,const void*,unsigned){
    if(option==4)++reuse;
    if(option==0x1200)++nonblock;
    return 0;
}
int* sceNetErrnoLoc(){return &error;}
int sceNetConnect(int,const void* address,unsigned size){
    const auto p=static_cast<const unsigned char*>(address);
    assert(size==16&&p[0]==16&&p[1]==2&&p[2]==0x23&&p[3]==0x3d&&p[4]==127&&p[5]==0&&p[6]==0&&p[7]==1);
    if(refused>0){--refused;error=61;return -1;}
    if(mode==1){error=ECONNREFUSED;return -1;}
    error=EAGAIN;return 0;
}
int sceNetSend(int,const void* data,size_t size,int){
    if(mode==16&&size==64){error=54;return -1;}
    if(size==64){reply=mode==7?"NOPE":"TFY3";offset=0;}
    if(size==24){auto request=*static_cast<const trofy::ReaderFrame*>(data);
        assert(request.reserved==trofy::language_tag(trofy::reader_language_id.load()));
        if((mode>=8&&mode<14)||mode==18){assert(!memcmp(request.magic,"TFA3",4));art_request=request;reply.clear();offset=0;return size;}
        assert(!memcmp(request.magic,mode==14?"TFS4":(mode==15||mode==17)?"TFQ3":"TFQ2",4));
        if(mode==6)assert(request.amount<=550&&request.amount>0);
        std::string json="{\"mode\":\"unavailable\",\"games\":[],\"trophies\":[],\"memories\":[]}";
        if(mode==14)json="{\"stored\":true}";
        trofy::ReaderFrame frame{{'T','F','R','2'},request.profile,request.nonce,static_cast<unsigned>(json.size()),0};
        if(mode==15){
            json=R"({"mode":"live","games":[{"id":"PPSA00001"}],"fromCache":true})";
            std::memcpy(frame.magic,"TFC3",4);frame.amount=json.size();
        }
        if(mode==2)frame.nonce++;if(mode==3)frame.amount=trofy::reader_max_bytes+1;
        reply.assign(reinterpret_cast<const char*>(&frame),sizeof frame);reply+=json;offset=0;
        if(mode==17){
            auto avatar=frame;std::memcpy(avatar.magic,"TFI3",4);avatar.amount=20;
            const unsigned pixels[]={0,1,1,0,0xFF123456};
            reply=std::string(reinterpret_cast<const char*>(&avatar),sizeof avatar)
                +std::string(reinterpret_cast<const char*>(pixels),sizeof pixels)+reply;
        }
        if(mode==4)reply.resize(30);
    }
    if(mode==18&&size==16+sizeof(trofy::ArtWireRequest)){
        const auto* batch=static_cast<const trofy::ArtWireBatch*>(data);
        assert(batch->count==1&&batch->requests[0].kind==5&&strlen(batch->requests[0].key)==240);
        assert(batch->budget_ms==8000&&batch->pixel_budget==64*1024*1024);
        trofy::ArtWireImage image{0,4096,4096,0};
        trofy::ReaderFrame frame{{'T','F','I','3'},art_request.profile,art_request.nonce,16+batch->pixel_budget,0};
        reply.assign(reinterpret_cast<const char*>(&frame),sizeof frame);
        reply.append(reinterpret_cast<const char*>(&image),sizeof image);
        offset=0;
    }
    if(mode>=8&&mode<14&&size==16+sizeof(trofy::ArtWireRequest)){
        auto batch=static_cast<const trofy::ArtWireBatch*>(data);assert(batch->count==1&&batch->requests[0].kind==1);
        trofy::ArtWireImage image{0,2,3,0};
        trofy::ReaderFrame frame{{'T','F','I','3'},art_request.profile,art_request.nonce,40,0};
        if(mode==9)frame.nonce++;if(mode==10)image.width=8193;if(mode==11)image.index=1;
        reply.assign(reinterpret_cast<const char*>(&frame),sizeof frame);
        reply.append(reinterpret_cast<const char*>(&image),sizeof image);
        const unsigned pixels[6]={0xff123456,0xff123456,0xff123456,0xff123456,0xff123456,0xff123456};
        reply.append(reinterpret_cast<const char*>(pixels),sizeof pixels);offset=0;
        if(mode==13)reply.resize(41);
    }return static_cast<int>(size);
}
int sceNetRecv(int,void* bytes,size_t size,int){
    if(mode==5){*cancel=true;return -1;}
    if(mode==6&&reply=="TFY3"&&offset==0)std::this_thread::sleep_for(std::chrono::milliseconds(300));
    if(mode==18&&offset==40){
        assert(size<=32768);
        memset(bytes,255,size);
        return static_cast<int>(size);
    }
    auto count=std::min<size_t>({size,7,reply.size()-offset});
    memcpy(bytes,reply.data()+offset,count);offset+=count;return static_cast<int>(count);
}
}
int main(){
    std::atomic<bool> invalid_budget_cancel{false};
    auto invalid_budget=trofy::read_original_batch(1,invalid_budget_cancel,1000,{{"cover","PPSA00001"}},192*1024*1024);
    assert(invalid_budget.size()==1&&!invalid_budget[0].error.empty()&&closed==0);
    {
        std::atomic<bool> stop=false;
        refused=2;
        const auto start=std::chrono::steady_clock::now();
        auto result=trofy::read_through_loader(1,stop,3500);
        const auto elapsed=std::chrono::steady_clock::now()-start;
        assert(elapsed>=std::chrono::seconds(1)&&elapsed<std::chrono::seconds(4));
        assert(closed==3&&result.find("LOADER:")==result.npos);
    }
    for(mode=0;mode<8;mode++){
        const int prior=closed;
        std::atomic<bool> stop{false};cancel=&stop;offset=0;reply.clear();
        auto result=trofy::read_through_loader(1,stop,1000);
        if(mode==0||mode==6)assert(result.find("LOADER:")==std::string::npos);
        if(mode==1||mode==4)assert(closed-prior==4);
        if(mode==1)assert(result.find("LOADER:CONNECT")!=std::string::npos);
        if(mode==2||mode==3)assert(result.find("LOADER:INVALID_FRAME")!=std::string::npos);
        if(mode==4)assert(result.find("LOADER:SHORT_RESULT")!=std::string::npos);
        if(mode==5)assert(result.find("LOADER:NOT_READY")!=std::string::npos);
        if(mode==7)assert(result.find("LOADER:UNSUPPORTED_PROTOCOL:RX_4E4F5045")!=std::string::npos);
        assert(closed==destroyed&&closed==terminated&&closed==reuse&&closed==nonblock);
    }
    for(mode=8;mode<14;mode++){
        std::atomic<bool> stop{false};cancel=&stop;offset=0;reply.clear();
        auto result=trofy::read_original_batch(1,stop,1000,{{"cover","PPSA00001"}},mode==12?4:1024);
        assert(result.size()==1);
        if(mode==8){assert(result[0].error.empty()&&result[0].image.width==2&&result[0].image.height==3);
            assert(result[0].image.argb==std::vector<unsigned>(6,0xff123456));}
        else assert(result[0].image.argb.empty()&&!result[0].error.empty());
        assert(closed==destroyed&&closed==terminated&&closed==reuse&&closed==nonblock);
    }
    mode=14;std::atomic<bool> stop{false};
    {
        trofy::ReaderSocket socket;
        std::unique_lock<std::mutex> gate;
        std::string stage;
        assert(socket.start(stop,trofy::ReaderClock::now()+std::chrono::seconds(1),gate,stage));
        trofy::interrupt_reader_sessions();
        assert(shutdowns==1);
    }
    trofy::interrupt_reader_sessions();
    assert(shutdowns==1&&closed==destroyed&&closed==terminated);
    auto saved=trofy::read_through_loader(1,stop,1000,{"","preferences","{\"theme\":\"night\"}"});
    assert(saved=="{\"stored\":true}");
    auto invalid=trofy::read_through_loader(1,stop,1000,{"","preferences",std::string(4097,'x')});
    assert(invalid.find("STORE:INVALID_REQUEST")!=std::string::npos);
    mode=15;
    auto cached=trofy::read_through_loader(1,stop,1000,{"","startup",""});
    assert(cached.find("PPSA00001")!=cached.npos); // Peer closed after sending only the disk snapshot.
    assert(trofy::take_disk_snapshot(2).empty());
    assert(trofy::take_disk_snapshot(1)==cached && trofy::take_disk_snapshot(1).empty());
    mode=16;
    const int before=closed;
    auto failed=trofy::read_through_loader(1,stop,1000);
    assert(failed.find("LOADER:SEND_ELF")!=failed.npos&&closed-before==4&&closed==destroyed&&closed==terminated);
    mode=17;
    auto live=trofy::read_through_loader(1,stop,1000,{"","startup",""});
    assert(live.find("games")!=live.npos&&trofy::avatar_change==2&&trofy::startup_avatar.argb.at(0)==0xFF123456);
    mode=18;
    const auto key="photo/"+std::string(114,'a')+"/"+std::string(115,'b')+".png";
    auto photo=trofy::read_original_batch(1,stop,11000,{{"photo",key}},64*1024*1024);
    assert(photo.size()==1&&photo[0].error.empty()&&photo[0].image.argb.size()==4096*4096);
    assert(photo[0].image.argb.back()==0xffffffffu);
    puts("PASS: loopback, fragmented replies, startup time budget, protocol/nonce/size rejection, cancellation and cleanup");
}
