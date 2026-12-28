// GPL-3.0-or-later. Optional system libraries, no bundled codec or file API.
#pragma once
#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <pthread.h>
#include <string>

extern "C" {
int sceKernelLoadStartModule(const char*,std::size_t,const void*,unsigned,const void*,int*);
int sceKernelStopUnloadModule(int,std::size_t,const void*,unsigned,const void*,int*);
int sceKernelDlsym(int,const char*,void**);
int sceKernelUsleep(unsigned);
}
void trofy_clip_audio(bool active);

namespace trofy {
class ClipPlayer {
    using u32=std::uint32_t;
    using u64=std::uint64_t;
    // The legacy AvPlayer entry points use the system's 64-bit C ABI.
    static void* allocate(void*,u32 alignment,u32 size){
        void* result=nullptr;
        if(size>64*1024*1024||posix_memalign(&result,std::max(alignof(void*),std::size_t(alignment)),size))return nullptr;
        return result;
    }
    static void release(void*,void* ptr){std::free(ptr);}
public:
    struct Init {
        void* context=nullptr;
        decltype(&allocate) alloc=allocate;
        decltype(&release) free=release;
        decltype(&allocate) texture=allocate;
        decltype(&release) freeTexture=release;
        void* file[5]{};
        void* event[2]{};
        u32 debug=0,priority=0xa0,buffers=3;
        bool automatic=true;
        unsigned char reserved[3]{};
        const char* language=nullptr;
    };
    struct AudioFrame {
        const std::int16_t* data;
        u64 reserved,pts;
        std::uint16_t channels,pad;
        u32 rate,bytes;
        unsigned char extra[68];
    };
    struct VideoFrame {
        const unsigned char* data;
        u64 reserved,pts;
        u32 width,height;
        float aspect;
        u32 language,fps,left,right,top,bottom,pitch;
        unsigned char luma,chroma,fullRange,extra[37];
    };
private:
    static_assert(sizeof(Init)==120&&sizeof(VideoFrame)==104&&sizeof(AudioFrame)==104);
    int av=-1,out=-1,port=-1;
    void* handle=nullptr;
    std::string path;
    pthread_t thread{};
    bool started=false,ownsAudio=false,painted=false;
    std::atomic<bool> closing{false},paused{false},failed{false};
    std::atomic<unsigned> generation{0};
    std::int64_t deadline=0;
    void* (*init)(const Init*)=nullptr;
    int (*add)(void*,const char*)=nullptr;
    int (*stop)(void*)=nullptr;
    int (*close)(void*)=nullptr;
    bool (*active)(void*)=nullptr;
    bool (*video)(void*,VideoFrame*)=nullptr;
    bool (*audio)(void*,AudioFrame*)=nullptr;
    int (*pause)(void*)=nullptr;
    int (*resume)(void*)=nullptr;
    int (*seek)(void*,u64)=nullptr;
    u64 (*time)(void*)=nullptr;
    int (*audioInit)()=nullptr;
    int (*openPort)(int,int,int,unsigned,unsigned,unsigned)=nullptr;
    int (*output)(int,const void*)=nullptr;
    int (*closePort)(int)=nullptr;
    template<class T> static bool load(int module,const char* name,T& fn){
        void* address=nullptr;
        if(sceKernelDlsym(module,name,&address)||!address)return false;
        fn=reinterpret_cast<T>(address);return true;
    }
    bool resolve(){
        av=sceKernelLoadStartModule("/system/common/lib/libSceAvPlayer.sprx",0,nullptr,0,nullptr,nullptr);
        if(av<0)return false;
        out=sceKernelLoadStartModule("/system/common/lib/libSceAudioOut.sprx",0,nullptr,0,nullptr,nullptr);
        return out>=0&&load(av,"sceAvPlayerInit",init)&&load(av,"sceAvPlayerAddSource",add)
            &&load(av,"sceAvPlayerStop",stop)&&load(av,"sceAvPlayerClose",close)
            &&load(av,"sceAvPlayerIsActive",active)&&load(av,"sceAvPlayerGetVideoDataEx",video)
            &&load(av,"sceAvPlayerGetAudioData",audio)&&load(av,"sceAvPlayerCurrentTime",time)
            &&load(av,"sceAvPlayerJumpToTime",seek)&&load(av,"sceAvPlayerPause",pause)
            &&load(av,"sceAvPlayerResume",resume)&&load(out,"sceAudioOutInit",audioInit)
            &&load(out,"sceAudioOutOpen",openPort)&&load(out,"sceAudioOutOutput",output)
            &&load(out,"sceAudioOutClose",closePort);
    }
    static void* pump(void* context){
        auto& player=*static_cast<ClipPlayer*>(context);
        alignas(64) std::int16_t grain[1024*2];
        unsigned filled=0,epoch=player.generation.load();
        while(!player.closing&&!player.failed){
            if(epoch!=player.generation){epoch=player.generation;filled=0;}
            AudioFrame frame{};
            if(player.paused||!player.audio(player.handle,&frame)){sceKernelUsleep(2000);continue;}
            if(!frame.data||frame.channels!=2||frame.rate!=48000||frame.bytes>65536||frame.bytes%4){
                player.failed=true;break;
            }
            // Both streams use the AvPlayer clock. Drop stale PCM after a seek,
            // hold early grains off the render thread and bound output latency.
            auto clock=player.time(player.handle);
            if(clock>frame.pts+100)continue;
            if(frame.pts>clock+40)sceKernelUsleep(std::min<u64>(frame.pts-clock-20,30)*1000);
            for(unsigned at=0;at<frame.bytes/2&&!player.closing&&epoch==player.generation;){
                unsigned count=std::min(2048-filled,frame.bytes/2-at);
                std::memcpy(grain+filled,frame.data+at,count*2);
                at+=count;filled+=count;
                if(filled==2048){
                    if(player.output(player.port,grain)<0){player.failed=true;break;}
                    filled=0;
                }
            }
        }
        return nullptr;
    }
public:
    bool open(const std::string& key,std::int64_t now){
        shutdown();
        if(!key.starts_with("video/")||key.size()>=160||(!key.ends_with(".mp4")&&!key.ends_with(".MP4"))
           ||key.find("..")!=std::string::npos||key.find("//")!=std::string::npos
           ||key.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789/_-.")!=std::string::npos)return false;
        auto fail=[this]{shutdown();return false;};
        if(!resolve())return fail();
        const int rc=audioInit();
        if(rc&&static_cast<unsigned>(rc)!=0x8026000e)return fail();
        trofy_clip_audio(true);ownsAudio=true;
        port=openPort(0xff,0,0,1024,48000,1);
        if(port<0)return fail();
        Init config;
        handle=init(&config);
        path="/user/av_contents/"+key;
        if(!handle||add(handle,path.c_str())<0)return fail();
        closing=false;failed=false;paused=false;painted=false;deadline=now+3000000;
        if(pthread_create(&thread,nullptr,pump,this))return fail();
        started=true;
        return true;
    }
    bool running()const{return handle&&!failed;}
    bool next(VideoFrame& frame,std::int64_t now){
        if(!running()||paused)return false;
        if(!video(handle,&frame)){
            if(now>deadline||(painted&&!active(handle)))failed=true;
            return false;
        }
        if(!frame.data||!frame.width||!frame.height||frame.width>4096||frame.height>2160
           ||(frame.width|frame.height|frame.pitch)&1||frame.pitch<frame.width||frame.pitch>8192
           ||frame.luma>8||frame.chroma>8){failed=true;return false;}
        painted=true;deadline=now+3000000;
        return true;
    }
    void command(const std::string& action,std::int64_t now){
        if(action=="stop"){shutdown();return;}
        if(!running())return;
        if(action=="pause"&&!paused&&pause(handle)>=0)paused=true;
        if(action=="resume"&&paused&&resume(handle)>=0){paused=false;deadline=now+3000000;}
        if(action=="rewind"||action=="forward"){
            const auto current=time(handle);
            const auto target=action=="forward"?current+10000:current-std::min<u64>(current,10000);
            ++generation;
            if(seek(handle,target)>=0)deadline=now+3000000;
        }
    }
    void shutdown(){
        closing=true;
        if(started){pthread_join(thread,nullptr);started=false;}
        if(handle){stop(handle);close(handle);handle=nullptr;}
        if(port>=0){closePort(port);port=-1;}
        for(auto module:{out,av})if(module>=0)sceKernelStopUnloadModule(module,0,nullptr,0,nullptr,nullptr);
        av=out=-1;path.clear();
        if(ownsAudio){trofy_clip_audio(false);ownsAudio=false;}
    }
    ~ClipPlayer(){shutdown();}
};
}
