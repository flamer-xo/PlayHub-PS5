// App-scoped audio and optional controller feedback. No external file access.
#include "feedback.hpp"
#include "feedback_pulse.hpp"
#include "holiday_music.hpp"
#include "photo_blup.hpp"
#include "persistent_store.hpp"
#include "platform/ps5/pad.hpp"
#include "platform/ps5/audio_out.hpp"
#include "platform/ps5/system.hpp"
#include "audio/mixer.hpp"
#include <algorithm>
#include <cmath>
#include <mutex>
#include <string>
extern "C" {
int sceUserServiceGetForegroundUser(int*);
int sceUserServiceGetInitialUser(int*);
int scePadGetHandle(int,int,int);
int scePadSetMotionSensorState(int,bool);
int scePadReadState(int,void*);
}
namespace {
hui::ps5::Pad* pad=nullptr;hui::audio::Mixer mixer;hui::ps5::AudioOut audio;
hui::audio::StreamRing music_ring(1u<<16);
bool audio_tried=false,audio_ready=false,connected=false,lighting=false;unsigned profile=0;
unsigned square_focus_generation=0;
bool square_hold_enabled=false,square_hold_haptics=false,hold_rumbling=false;
bool vibration_enabled=true;
float sound_volume=2.0f;
bool music_enabled=false;
bool holiday_enabled=false;
std::size_t music_pos=0;
int music_pred[2]={0,0},music_step[2]={0,0};
float music_prev[2]={0.0f,0.0f};
int motion_handle=-1;
bool motion_sensor_ready=false,has_prev_accel=false;
float prev_accel[3]={0.0f,0.0f,0.0f};
std::int64_t shake_cooldown_until=0,last_shake_peak=0;
int shake_peaks=0;
int pending_shakes=0;
bool text_repaint_pending=false;
struct alignas(8) MotionPadState {
    std::uint32_t buttons;
    std::uint8_t sticks[8];
    float orientation[4];
    float acceleration[3];
    float angular_velocity[3];
    std::uint8_t touch[24];
    std::int32_t connected;
    std::uint64_t timestamp_us;
    std::uint8_t extension[16];
    std::uint8_t connected_count;
    std::uint8_t reserved[15];
};
static_assert(sizeof(MotionPadState)==120);
static_assert(offsetof(MotionPadState,acceleration)==0x1c);
static_assert(offsetof(MotionPadState,connected)==0x4c);
void apply_music_gain(){
    const float gain=(music_enabled&&sound_volume>.001f)?std::clamp(.0585f*sound_volume,0.0f,0.18f):0.0f;
    mixer.set_bus_gain(hui::audio::Bus::music,1.0f);
    mixer.set_stream_gain(0,gain,0.35f);
}
std::mutex audio_mutex;
bool clip_active=false;
bool ensure_audio(){
    std::lock_guard lock(audio_mutex);
    if(clip_active)return false;
    if(!audio_tried){
        mixer.attach_stream(0,&music_ring);
        audio_tried=true;
        audio_ready=audio.start(mixer);
        if(audio_ready)apply_music_gain();
    }
    return audio_ready;
}
void poll_shake(std::int64_t now){
    if(!holiday_enabled){has_prev_accel=false;shake_peaks=0;pending_shakes=0;return;}
    if(motion_handle<0){
        int user=-1;
        if(sceUserServiceGetForegroundUser(&user)!=0||user<0){
            if(sceUserServiceGetInitialUser(&user)!=0||user<0)return;
        }
        int h=scePadGetHandle(user,0,0);
        if(h<0)return;
        motion_handle=h;
        motion_sensor_ready=(scePadSetMotionSensorState(motion_handle,true)==0);
    }
    if(motion_handle<0)return;
    MotionPadState st{};
    if(scePadReadState(motion_handle,&st)!=0||!st.connected)return;
    const float ax=st.acceleration[0],ay=st.acceleration[1],az=st.acceleration[2];
    if(!std::isfinite(ax)||!std::isfinite(ay)||!std::isfinite(az))return;
    if(has_prev_accel){
        const float dx=ax-prev_accel[0],dy=ay-prev_accel[1],dz=az-prev_accel[2];
        const float delta=std::sqrt(dx*dx+dy*dy+dz*dz);
        if(now-last_shake_peak>480000)shake_peaks=0;
        if(delta>1.45f&&now>=shake_cooldown_until&&now-last_shake_peak>=70000){
            last_shake_peak=now;
            if(++shake_peaks>=3){
                shake_peaks=0;
                ++pending_shakes;
                shake_cooldown_until=now+3000000;
                if(vibration_enabled&&pad)pad->rumble(0.08f,0.06f);
            }
        }
    }
    prev_accel[0]=ax;prev_accel[1]=ay;prev_accel[2]=az;
    has_prev_accel=true;
}
void pump_music(){
    if(!music_enabled||sound_volume<=.001f||!ensure_audio())return;
    static constexpr int kIdx[16]={-1,-1,-1,-1,2,4,6,8,-1,-1,-1,-1,2,4,6,8};
    static constexpr int kStep[89]={
        7,8,9,10,11,12,13,14,16,17,19,21,23,25,28,31,34,37,41,45,50,55,60,66,73,80,88,97,107,118,
        130,143,157,173,190,209,230,253,279,307,337,371,408,449,494,544,598,658,724,796,876,963,
        1060,1166,1282,1411,1552,1707,1878,2066,2272,2499,2749,3024,3327,3660,4026,4428,4871,5358,
        5894,6484,7132,7845,8630,9493,10442,11487,12635,13899,15289,16818,18500,20350,22385,24623,
        27086,29794,32767
    };
    if(trofy_holiday_music_frames==0)return;
    float out[2048*2];
    int bursts=0;
    while(music_ring.space()>=2048&&bursts++<4){
        std::size_t written=0;
        for(std::size_t n=0;n<1024;++n){
            if(music_pos>=trofy_holiday_music_frames){
                music_pos=0;music_pred[0]=music_pred[1]=0;music_step[0]=music_step[1]=0;
            }
            unsigned char byte=trofy_holiday_music_adpcm[music_pos++];
            float cur[2];
            for(int ch=0;ch<2;++ch){
                int code=(ch==0)?(byte&0x0F):((byte>>4)&0x0F);
                int step=kStep[music_step[ch]];
                int diff=step>>3;
                if(code&4)diff+=step;
                if(code&2)diff+=step>>1;
                if(code&1)diff+=step>>2;
                int p=music_pred[ch]+((code&8)?-diff:diff);
                if(p>32767)p=32767;else if(p<-32768)p=-32768;
                music_pred[ch]=p;
                int idx=music_step[ch]+kIdx[code];
                if(idx<0)idx=0;else if(idx>88)idx=88;
                music_step[ch]=idx;
                cur[ch]=static_cast<float>(p)*(1.0f/32768.0f);
            }
            out[written*2]=(music_prev[0]+cur[0])*0.5f;
            out[written*2+1]=(music_prev[1]+cur[1])*0.5f;
            written++;
            out[written*2]=cur[0];
            out[written*2+1]=cur[1];
            written++;
            music_prev[0]=cur[0];music_prev[1]=cur[1];
        }
        music_ring.write(out,written);
    }
}
JSValue refresh_text(JSContext*,JSValueConst,int,JSValueConst*){
    // Apply after the JS/layout commits, immediately before the presented frame.
    text_repaint_pending=true;
    return JS_UNDEFINED;
}
std::int64_t hold_rumble_due=0;
JSValue square_hold(JSContext* ctx,JSValueConst,int argc,JSValueConst* argv){++square_focus_generation;square_hold_enabled=argc>=1&&JS_ToBool(ctx,argv[0]);square_hold_haptics=argc>=2&&JS_ToBool(ctx,argv[1]);return JS_UNDEFINED;}
std::string light_title;std::int64_t last_tone=0,light_due=0;int light_attempts=0;
TrofyPulse navigation_pulse;
void start_pulse(float strength,float seconds){pad->rumble(strength,seconds);}
void stop_pulse(){pad->rumble(.001f,.001f);pad->tick(.01f);}
JSValue vibration(JSContext* ctx,JSValueConst,int argc,JSValueConst* argv){
    vibration_enabled=argc==1&&JS_ToBool(ctx,argv[0])>0;
    if(!vibration_enabled&&pad){
        navigation_pulse.cancel(stop_pulse);
        if(hold_rumbling){stop_pulse();hold_rumbling=false;}
    }
    return JS_UNDEFINED;
}
JSValue volume(JSContext* ctx,JSValueConst,int argc,JSValueConst* argv){
    double v=1.0;
    if(argc==1&&!JS_ToFloat64(ctx,&v,argv[0])&&std::isfinite(v))sound_volume=std::clamp(static_cast<float>(v),0.0f,3.0f);
    apply_music_gain();
    return JS_UNDEFINED;
}
JSValue music(JSContext* ctx,JSValueConst,int argc,JSValueConst* argv){
    bool next=argc==1&&JS_ToBool(ctx,argv[0])>0;
    if(next&&!music_enabled){music_pos=0;music_pred[0]=music_pred[1]=0;music_step[0]=music_step[1]=0;music_prev[0]=music_prev[1]=0.0f;}
    music_enabled=next;
    apply_music_gain();
    return JS_UNDEFINED;
}
JSValue holiday(JSContext* ctx,JSValueConst,int argc,JSValueConst* argv){
    holiday_enabled=argc==1&&JS_ToBool(ctx,argv[0])>0;
    if(!holiday_enabled){has_prev_accel=false;shake_peaks=0;pending_shakes=0;}
    return JS_UNDEFINED;
}
JSValue tone(JSContext* ctx,JSValueConst,int argc,JSValueConst* argv){
    struct Preset {float start,end,seconds,gain;bool triangle;};
    constexpr Preset presets[]={
        {1050,730,.060f,.035f,false},{510,250,.045f,.045f,false},{1700,800,.025f,.018f,true},
        {260,140,.032f,.045f,true},{1480,1980,.075f,.025f,false},
        {1380,950,.028f,.026f,true},{640,295,.051f,.033f,true},
        {400,710,.086f,.033f,false},{740,370,.077f,.028f,false},{385,650,.104f,.042f,false},{440,230,.125f,.044f,false},
    };
    int id=-1;if(argc!=1||JS_ToInt32(ctx,&id,argv[0])||id<0||static_cast<unsigned>(id)>=sizeof(presets)/sizeof(*presets)||sound_volume<=.001f)return JS_FALSE;
    auto now=hui::sys::monotonic_us();if(now-last_tone<30000)return JS_FALSE;last_tone=now;
    if(!ensure_audio())return JS_FALSE;
    const auto& preset=presets[id];
    hui::audio::Tone t;t.start_hz=preset.start;t.end_hz=preset.end;t.seconds=preset.seconds;t.attack=.004f;t.release=preset.seconds-.004f;t.wave=preset.triangle?hui::audio::Wave::triangle:hui::audio::Wave::sine;
    hui::audio::PlayParams p;p.gain=preset.gain*(id<5?1.4962f:1.2589f)*sound_volume;p.bus=hui::audio::Bus::ui;return JS_NewBool(ctx,mixer.play_tone(t,p));
}
JSValue photo_open(JSContext* ctx,JSValueConst,int,JSValueConst*){
    if(sound_volume<=.001f)return JS_FALSE;
    if(!ensure_audio())return JS_FALSE;
    static const auto samples=trofy_photo_blup();
    static const hui::audio::Clip clip{samples.data(),trofy_blup_frames};
    hui::audio::PlayParams p;p.gain=.107f*sound_volume;p.bus=hui::audio::Bus::ui;
    return JS_NewBool(ctx,mixer.play_clip(&clip,p));
}
JSValue pulse(JSContext* ctx,JSValueConst,int argc,JSValueConst* argv){
    int id=-1;if(argc!=1||JS_ToInt32(ctx,&id,argv[0])||id<0||id>4||!vibration_enabled||!pad||!connected)return JS_FALSE;
    return JS_NewBool(ctx,navigation_pulse.begin(id,hui::sys::monotonic_us(),start_pulse));
}
JSValue take_shake(JSContext* ctx,JSValueConst,int,JSValueConst*){
    int count=pending_shakes;
    pending_shakes=0;
    return JS_NewInt32(ctx,count);
}
JSValue light(JSContext* ctx,JSValueConst,int argc,JSValueConst* argv){
    if(argc!=2||!pad)return JS_FALSE;
    bool enabled=JS_ToBool(ctx,argv[1]);auto title=JS_ToCString(ctx,argv[0]);if(!title)return JS_FALSE;
    std::string value(title);JS_FreeCString(ctx,title);
    if(!enabled){lighting=false;light_title.clear();pad->set_light_bar(0,0,64);return JS_TRUE;}
    if(value.size()!=9||value.find_first_not_of("0123456789",4)!=std::string::npos||(value.substr(0,4)!="PPSA"&&value.substr(0,4)!="CUSA"&&value.substr(0,4)!="CUST"))return JS_FALSE;
    // Cover pixels may still be loading on entry. Establish blue immediately
    // instead of leaving the system's neutral/white light in that interval.
    if(!lighting)pad->set_light_bar(0,32,128);
    lighting=true;light_title=value;light_attempts=15;light_due=hui::sys::monotonic_us();return JS_TRUE;
}
JSValue read_preferences(JSContext* ctx,JSValueConst,int,JSValueConst*){int user=-1;if(sceUserServiceGetForegroundUser(&user)||user<0)return JS_NewString(ctx,"");profile=static_cast<unsigned>(user);auto value=trofy::cached_preferences(profile);return JS_NewStringLen(ctx,value.data(),value.size());}
JSValue preferences(JSContext* ctx,JSValueConst,int argc,JSValueConst* argv){int user=-1;if(argc!=1||sceUserServiceGetForegroundUser(&user)||static_cast<unsigned>(user)!=profile)return JS_FALSE;size_t length=0;auto p=JS_ToCStringLen(ctx,&length,argv[0]);if(!p)return JS_FALSE;bool ok=length<=4096&&trofy::save_preferences(profile,std::string(p,length));JS_FreeCString(ctx,p);return JS_NewBool(ctx,ok);}
JSValue storage_ready(JSContext* ctx,JSValueConst,int,JSValueConst*){return JS_NewBool(ctx,trofy::store_ready());}
JSValue preference_state(JSContext* ctx,JSValueConst,int,JSValueConst*){return JS_NewInt32(ctx,trofy::preferences_state());}
}
void trofy_clip_audio(bool active){
    std::lock_guard lock(audio_mutex);
    clip_active=active;
    if(active){audio.stop();audio_ready=false;audio_tried=false;}
}
void trofy_feedback_start(hui::ps5::Pad* value){pad=value;}
unsigned trofy_square_focus_generation(){return square_focus_generation;}
bool trofy_square_hold_enabled(){return square_hold_enabled;}
void trofy_square_hold_feedback(float progress){
    if(!pad||!connected)return;
    if(progress<=0||!vibration_enabled||!square_hold_haptics){if(hold_rumbling){stop_pulse();hold_rumbling=false;}return;}
    auto now=hui::sys::monotonic_us();
    if(!hold_rumbling){navigation_pulse.cancel(stop_pulse);hold_rumbling=true;hold_rumble_due=0;}
    if(now>=hold_rumble_due){pad->rumble(.015f+.075f*std::clamp(progress,0.0f,1.0f),.075f);hold_rumble_due=now+30000;}
}
void trofy_feedback_profile(unsigned value){profile=value;}
bool trofy_take_text_repaint(){const bool pending=text_repaint_pending;text_repaint_pending=false;return pending;}
void trofy_feedback_tick(bool value,double){connected=value;pump_music();if(!pad)return;
    if(!connected){navigation_pulse.cancel(stop_pulse);has_prev_accel=false;return;}
    auto now=hui::sys::monotonic_us();navigation_pulse.tick(now,start_pulse,stop_pulse);
    poll_shake(now);
    if(lighting&&!light_title.empty()&&now>=light_due){unsigned rgb=0;if(trofy_cover_color(light_title.c_str(),rgb)){pad->set_light_bar((rgb>>16)&255,(rgb>>8)&255,rgb&255);light_title.clear();}else if(--light_attempts<=0)light_title.clear();else light_due=now+200000;}
}
void trofy_feedback_stop(){if(pad)navigation_pulse.cancel(stop_pulse);lighting=false;if(pad){pad->rumble(.001f,.001f);pad->tick(.01f);pad->set_light_bar(0,0,64);}audio.stop();pad=nullptr;}
void trofy_install_feedback(JSContext* ctx,JSValueConst global){auto api=JS_NewObject(ctx);JS_SetPropertyStr(ctx,api,"refreshText",JS_NewCFunction(ctx,refresh_text,"refreshText",0));JS_SetPropertyStr(ctx,api,"photoOpen",JS_NewCFunction(ctx,photo_open,"photoOpen",0));JS_SetPropertyStr(ctx,api,"squareHold",JS_NewCFunction(ctx,square_hold,"squareHold",1));JS_SetPropertyStr(ctx,api,"tone",JS_NewCFunction(ctx,tone,"tone",1));JS_SetPropertyStr(ctx,api,"pulse",JS_NewCFunction(ctx,pulse,"pulse",1));JS_SetPropertyStr(ctx,api,"vibration",JS_NewCFunction(ctx,vibration,"vibration",1));JS_SetPropertyStr(ctx,api,"volume",JS_NewCFunction(ctx,volume,"volume",1));JS_SetPropertyStr(ctx,api,"music",JS_NewCFunction(ctx,music,"music",1));JS_SetPropertyStr(ctx,api,"holiday",JS_NewCFunction(ctx,holiday,"holiday",1));JS_SetPropertyStr(ctx,api,"takeShake",JS_NewCFunction(ctx,take_shake,"takeShake",0));JS_SetPropertyStr(ctx,api,"light",JS_NewCFunction(ctx,light,"light",2));JS_SetPropertyStr(ctx,api,"readPreferences",JS_NewCFunction(ctx,read_preferences,"readPreferences",0));JS_SetPropertyStr(ctx,api,"savePreferences",JS_NewCFunction(ctx,preferences,"savePreferences",1));JS_SetPropertyStr(ctx,api,"storageReady",JS_NewCFunction(ctx,storage_ready,"storageReady",0));JS_SetPropertyStr(ctx,api,"preferencesState",JS_NewCFunction(ctx,preference_state,"preferencesState",0));JS_SetPropertyStr(ctx,global,"__trofyFeedback",api);}
