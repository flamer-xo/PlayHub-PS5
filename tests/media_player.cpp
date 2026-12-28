// Synthetic system modules. No console, files, speakers or codecs.
#include "../native/clip_player.hpp"
#include "../native/boot_timing.hpp"
#include <cassert>
#include <cstdio>
#include <unistd.h>

static int loads,unloads,closed,stopped,ports;
static bool missing,badSource,clipAudio;
static std::uint64_t target;
void trofy_clip_audio(bool active){clipAudio=active;}
extern "C" int sceKernelUsleep(unsigned n){return usleep(n);}
extern "C" int sceKernelLoadStartModule(const char*,std::size_t,const void*,unsigned,const void*,int*){return ++loads;}
extern "C" int sceKernelStopUnloadModule(int,std::size_t,const void*,unsigned,const void*,int*){++unloads;return 0;}
extern "C" int sceKernelDlsym(int,const char* name,void** address){
    std::string symbol=name;
    if(missing&&symbol=="sceAvPlayerGetVideoDataEx")return -1;
    if(symbol=="sceAvPlayerInit")*address=reinterpret_cast<void*>(+[](const trofy::ClipPlayer::Init*)->void*{return &loads;});
    else if(symbol=="sceAvPlayerAddSource")*address=reinterpret_cast<void*>(+[](void*,const char* path){
        assert(std::string(path)=="/user/av_contents/video/test/movie.mp4");return badSource?-1:0;
    });
    else if(symbol=="sceAvPlayerStop")*address=reinterpret_cast<void*>(+[](void*){++stopped;return 0;});
    else if(symbol=="sceAvPlayerClose")*address=reinterpret_cast<void*>(+[](void*){++closed;return 0;});
    else if(symbol=="sceAvPlayerCurrentTime")*address=reinterpret_cast<void*>(+[](void*)->std::uint64_t{return 3000;});
    else if(symbol=="sceAvPlayerJumpToTime")*address=reinterpret_cast<void*>(+[](void*,std::uint64_t t){target=t;return 0;});
    else if(symbol=="sceAvPlayerGetAudioData")
        *address=reinterpret_cast<void*>(+[](void*,trofy::ClipPlayer::AudioFrame*){return false;});
    else if(symbol=="sceAvPlayerGetVideoDataEx")
        *address=reinterpret_cast<void*>(+[](void*,trofy::ClipPlayer::VideoFrame*){return false;});
    else if(symbol=="sceAvPlayerIsActive")
        *address=reinterpret_cast<void*>(+[](void*){return true;});
    else if(symbol=="sceAudioOutInit")*address=reinterpret_cast<void*>(+[](){return 0;});
    else if(symbol=="sceAudioOutOpen")*address=reinterpret_cast<void*>(+[](int,int,int,unsigned,unsigned,unsigned){return ++ports;});
    else if(symbol=="sceAudioOutClose")*address=reinterpret_cast<void*>(+[](int){--ports;return 0;});
    else *address=reinterpret_cast<void*>(+[](void*){return 0;});
    return 0;
}
int main(){
    trofy::BootTiming boot{300},timeout{300};
    assert(boot.opacity(300,false)==1&&boot.opacity(500,false)==1);
    assert(boot.opacity(1000,true)==1&&boot.opacity(111000,true)==.5f&&boot.opacity(221000,true)==0);
    assert(timeout.opacity(5000299,false)==1&&timeout.fade<0);
    assert(timeout.opacity(5000300,false)==1&&timeout.opacity(5220300,false)==0);
    trofy::ClipPlayer player;
    assert(!player.open("video/test/clip.webm",0)&&!player.open("video/../x.mp4",0)&&!loads);
    missing=true;
    assert(!player.open("video/test/movie.mp4",0)&&loads==unloads&&!clipAudio);
    missing=false;badSource=true;
    assert(!player.open("video/test/movie.mp4",0)&&loads==unloads&&!clipAudio&&!ports&&closed==1);
    badSource=false;
    assert(player.open("video/test/movie.mp4",0)&&clipAudio&&ports==1);
    player.command("pause",0);player.command("rewind",0);assert(target==0);
    player.command("resume",0);player.command("forward",0);assert(target==13000);
    trofy::ClipPlayer::VideoFrame frame{};
    assert(!player.next(frame,3000001)&&!player.running());
    player.command("stop",0);player.shutdown();
    assert(!clipAudio&&loads==unloads&&!ports&&closed==2&&stopped==2);
    puts("PASS: boot fade deadlines, WebM bypass, MP4 seek, timeout and resource cleanup");
}
