// Trofy read-only native boundary. GPL-3.0-or-later.
// Rendering/input ABI adapted from PS5 React; see THIRD_PARTY_NOTICES.md.
#include "host_api.hpp"
#include "collector.hpp"
#include "startup_artwork.hpp"
#include "demand_artwork.hpp"
#include "persistent_store.hpp"
#include "feedback.hpp"
#include "system_language.hpp"
#include <ctime>
#include <cstring>
#ifdef TROFY_LOCAL_READER
#include "reader_broker.hpp"
#include "update_broker.hpp"
#include <algorithm>
#include <array>
#include <mutex>
#include <pthread.h>
#endif
extern "C" {
#include "er_runtime.h"
#include "er_scene.h"
int sceUserServiceGetForegroundUser(int* user);
int sceUserServiceGetUserName(int user, char* name, std::size_t size);
int sceSystemServiceParamGetInt(int parameter,int* value);
}
namespace {
bool exit_requested = false;
int startup_user = -1;
GamepadState state;
#ifdef TROFY_LOCAL_READER
std::mutex web_mutex;
pthread_t web_worker{};
bool web_joinable=false;
std::atomic<bool> web_cancel{false},web_running{false};
std::string web_result,web_pending_pin,web_pending_ticket;
std::mutex update_mutex;
pthread_t update_worker{};
bool update_joinable=false;
std::atomic<bool> update_cancel{false},update_running{false};
std::string update_status_raw,update_action_raw,update_queued_magic;
std::uint64_t update_action_seq=0,update_status_seq=0;
struct UpdateJob { unsigned profile=0; char magic[5]={'T','F','U','1',0}; };
UpdateJob update_job{};
bool update_is_status_reply(const std::string& reply) {
    return reply.find("\"currentVersion\"")!=std::string::npos;
}
void* run_update_job(void*) {
    char magic[5]{};
    unsigned profile=0;
    {
        std::lock_guard<std::mutex> lock(update_mutex);
        std::memcpy(magic,update_job.magic,5);
        profile=update_job.profile;
    }
    for(;;) {
        const int budget=(std::memcmp(magic,"TFU2",4)==0)?11500:5000;
        std::string reply=trofy::read_through_updater(profile,update_cancel,budget,magic);
        std::lock_guard<std::mutex> lock(update_mutex);
        if(!reply.empty()) {
            if(update_is_status_reply(reply)) {
                update_status_raw=reply;
                ++update_status_seq;
                update_action_raw.clear();
            } else {
                update_action_raw=reply;
                ++update_action_seq;
            }
        }
        if(update_cancel.load()||update_queued_magic.size()!=4) {
            update_queued_magic.clear();
            break;
        }
        std::memcpy(magic,update_queued_magic.data(),4);
        magic[4]='\0';
        update_queued_magic.clear();
    }
    update_running=false;
    return nullptr;
}
void queue_update_job(const char* magic) {
    if(startup_user==-1||!magic||std::strlen(magic)!=4)return;
    const bool is_poll=(std::memcmp(magic,"TFU1",4)==0);
    if(update_running.exchange(true)) {
        std::lock_guard<std::mutex> lock(update_mutex);
        if(!is_poll||update_queued_magic.empty())update_queued_magic=magic;
        return;
    }
    if(update_joinable){pthread_join(update_worker,nullptr);update_joinable=false;}
    update_cancel=false;
    {
        std::lock_guard<std::mutex> lock(update_mutex);
        update_queued_magic.clear();
        update_job.profile=static_cast<unsigned>(startup_user);
        std::memcpy(update_job.magic,magic,4);
        update_job.magic[4]='\0';
    }
    pthread_attr_t attr;
    int created=-1;
    if(pthread_attr_init(&attr)==0) {
        if(pthread_attr_setstacksize(&attr,1024*1024)==0)
            created=pthread_create(&update_worker,&attr,run_update_job,nullptr);
        pthread_attr_destroy(&attr);
    } else {
        created=pthread_create(&update_worker,nullptr,run_update_job,nullptr);
    }
    if(created!=0) {
        std::lock_guard<std::mutex> lock(update_mutex);
        update_action_raw="{\"error\":\"UPDATER:WORKER\"}";
        ++update_action_seq;
        update_running=false;
        return;
    }
    update_joinable=true;
}
JSValue update_status(JSContext* ctx,JSValueConst,int,JSValueConst*) {
    std::lock_guard<std::mutex> lock(update_mutex);
    JSValue out=JS_NewObject(ctx);
    JS_SetPropertyStr(ctx,out,"busy",JS_NewBool(ctx,update_running.load()?1:0));
    JS_SetPropertyStr(ctx,out,"statusRaw",JS_NewString(ctx,update_status_raw.c_str()));
    JS_SetPropertyStr(ctx,out,"statusSeq",JS_NewInt64(ctx,static_cast<std::int64_t>(update_status_seq)));
    JS_SetPropertyStr(ctx,out,"actionRaw",JS_NewString(ctx,update_action_raw.c_str()));
    JS_SetPropertyStr(ctx,out,"actionSeq",JS_NewInt64(ctx,static_cast<std::int64_t>(update_action_seq)));
    return out;
}
JSValue update_refresh(JSContext* ctx,JSValueConst,int,JSValueConst*) {
    queue_update_job("TFU1");
    return JS_NewBool(ctx,startup_user!=-1?1:0);
}
JSValue update_check(JSContext* ctx,JSValueConst,int,JSValueConst*) {
    queue_update_job("TFU2");
    return JS_NewBool(ctx,startup_user!=-1?1:0);
}
JSValue update_download(JSContext* ctx,JSValueConst,int,JSValueConst*) {
    queue_update_job("TFU3");
    return JS_NewBool(ctx,startup_user!=-1?1:0);
}
JSValue update_cancel_fn(JSContext* ctx,JSValueConst,int,JSValueConst*) {
    queue_update_job("TFU4");
    return JS_NewBool(ctx,startup_user!=-1?1:0);
}
JSValue update_apply(JSContext* ctx,JSValueConst,int,JSValueConst*) {
    queue_update_job("TFU5");
    return JS_NewBool(ctx,startup_user!=-1?1:0);
}
struct WebJob {unsigned profile;bool entropy;};
WebJob web_job{};
constexpr unsigned qr_side=300;
constexpr const char* qr_names[]={"trofy-web-qr-a","trofy-web-qr-b"};
std::array<std::array<std::uint32_t,qr_side*qr_side>,2> qr_pixels;
unsigned qr_next=0;
void* run_web_job(void*) {
    const auto job=web_job;
    auto result=trofy::read_through_loader(job.profile,web_cancel,3000,{"",job.entropy?"web-entropy":"web",""});
    {
        std::lock_guard<std::mutex> lock(web_mutex);
        if(!job.entropy)web_result=result.size()<=128?std::move(result):"WEB:LAUNCH";
        else if(result.size()==39&&result[6]==':'&&result.find_first_not_of("0123456789")==6
             &&result.find_first_not_of("0123456789abcdef",7)==std::string::npos){
            if(web_pending_pin.empty())web_pending_pin=result.substr(0,6);
            web_pending_ticket=result.substr(7);
        }
    }
    web_running=false;
    return nullptr;
}
void queue_web_job(bool entropy) {
    if(startup_user==-1||web_running.exchange(true))return;
    if(web_joinable){pthread_join(web_worker,nullptr);web_joinable=false;}
    web_cancel=false;
    web_job={static_cast<unsigned>(startup_user),entropy};
    if(pthread_create(&web_worker,nullptr,run_web_job,nullptr)!=0){
        if(!entropy){std::lock_guard<std::mutex> lock(web_mutex);web_result="WEB:WORKER";}
        web_running=false;
        return;
    }
    web_joinable=true;
}
JSValue start_web(JSContext*,JSValueConst,int,JSValueConst*) {
    queue_web_job(false);
    return JS_UNDEFINED;
}
JSValue web_status(JSContext* ctx,JSValueConst,int,JSValueConst*) {
    std::lock_guard<std::mutex> lock(web_mutex);return JS_NewString(ctx,web_result.c_str());
}
JSValue web_ticket(JSContext* ctx,JSValueConst,int,JSValueConst*) {
    std::string value;
    {std::lock_guard<std::mutex> lock(web_mutex);value.swap(web_pending_ticket);}
    if(value.empty())queue_web_job(true);
    return JS_NewString(ctx,value.c_str());
}
JSValue web_pin(JSContext* ctx,JSValueConst,int,JSValueConst*) {
    std::string value;
    {std::lock_guard<std::mutex> lock(web_mutex);value=web_pending_pin;}
    if(value.empty())queue_web_job(true);
    return JS_NewString(ctx,value.c_str());
}
JSValue web_qr_image(JSContext* ctx,JSValueConst,int argc,JSValueConst* argv) {
    unsigned side=0;
    if(argc!=2||!JS_IsString(argv[1])||JS_ToUint32(ctx,&side,argv[0])!=0
       ||side<21||side>57||side%4!=1)return JS_NULL;
    std::size_t length=0;
    const char* modules=JS_ToCStringLen(ctx,&length,argv[1]);
    if(!modules)return JS_EXCEPTION;
    const bool valid=length==side*side&&std::all_of(modules,modules+length,[](char c){return c=='0'||c=='1';});
    if(!valid){JS_FreeCString(ctx,modules);return JS_NULL;}
    auto& pixels=qr_pixels[qr_next];
    pixels.fill(0xffffffffu);
    const auto scale=qr_side/(side+8),offset=(qr_side-side*scale)/2;
    for(unsigned y=0;y<side;y++)for(unsigned x=0;x<side;x++)if(modules[y*side+x]=='1'){
        for(unsigned row=0;row<scale;row++)
            std::fill_n(pixels.data()+(offset+y*scale+row)*qr_side+offset+x*scale,scale,0xff000000u);
    }
    JS_FreeCString(ctx,modules);
    const auto name=qr_names[qr_next];
    if(!er_image_load_argb(name,pixels.data(),qr_side,qr_side,true))return JS_NULL;
    qr_next^=1;
    return JS_NewString(ctx,name);
}
std::mutex playtime_mutex;
pthread_t playtime_worker{};
bool playtime_joinable=false;
std::atomic<bool> playtime_cancel{false},playtime_running{false};
std::string playtime_payload,playtime_result;
bool playtime_ready=false;
void* run_playtime_job(void*){
    std::string body;unsigned profile=static_cast<unsigned>(startup_user);
    {std::lock_guard<std::mutex> lock(playtime_mutex);body=playtime_payload;}
    auto reply=trofy::read_through_loader(profile,playtime_cancel,3000,{"","playtime",body});
    {std::lock_guard<std::mutex> lock(playtime_mutex);playtime_result=reply.size()<=1024?std::move(reply):"{\"stored\":false}";playtime_ready=true;}
    playtime_running=false;
    return nullptr;
}
bool valid_playtime_id(const std::string& id){
    if(id.size()!=9||id.find_first_not_of("0123456789",4)!=std::string::npos)return false;
    auto prefix=id.substr(0,4);
    return prefix=="PPSA"||prefix=="CUSA"||prefix=="CUST";
}
JSValue queue_playtime(JSContext* ctx,const std::string& body){
    if(startup_user==-1||body.empty()||body.size()>1024||playtime_running.exchange(true))return JS_FALSE;
    if(playtime_joinable){pthread_join(playtime_worker,nullptr);playtime_joinable=false;}
    playtime_cancel=false;
    {std::lock_guard<std::mutex> lock(playtime_mutex);playtime_payload=body;playtime_result.clear();playtime_ready=false;}
    pthread_attr_t attr;int rc=-1;
    if(pthread_attr_init(&attr)==0){
        if(pthread_attr_setstacksize(&attr,1024*1024)==0)rc=pthread_create(&playtime_worker,&attr,run_playtime_job,nullptr);
        pthread_attr_destroy(&attr);
    }else rc=pthread_create(&playtime_worker,nullptr,run_playtime_job,nullptr);
    if(rc!=0){playtime_running=false;return JS_FALSE;}
    playtime_joinable=true;
    return JS_NewBool(ctx,1);
}
JSValue playtime_set(JSContext* ctx,JSValueConst,int argc,JSValueConst* argv){
    if(argc!=2||!JS_IsString(argv[0]))return JS_FALSE;
    const char* raw=JS_ToCString(ctx,argv[0]);if(!raw)return JS_FALSE;
    std::string id(raw);JS_FreeCString(ctx,raw);
    double mins=0;if(JS_ToFloat64(ctx,&mins,argv[1])!=0||!valid_playtime_id(id)||!(mins>=0&&mins<=6000000))return JS_FALSE;
    long long rounded=static_cast<long long>(mins+0.5);
    std::string body=std::string("{\"id\":\"")+id+"\",\"minutes\":"+std::to_string(rounded)+"}";
    return queue_playtime(ctx,body);
}
JSValue playtime_reset(JSContext* ctx,JSValueConst,int argc,JSValueConst* argv){
    if(argc!=1||!JS_IsString(argv[0]))return JS_FALSE;
    const char* raw=JS_ToCString(ctx,argv[0]);if(!raw)return JS_FALSE;
    std::string id(raw);JS_FreeCString(ctx,raw);
    if(!valid_playtime_id(id))return JS_FALSE;
    std::string body=std::string("{\"id\":\"")+id+"\",\"reset\":true}";
    return queue_playtime(ctx,body);
}
JSValue playtime_poll(JSContext* ctx,JSValueConst,int,JSValueConst*){
    std::string raw;
    {std::lock_guard<std::mutex> lock(playtime_mutex);if(!playtime_ready)return JS_NULL;playtime_ready=false;raw.swap(playtime_result);}
    if(raw.empty())return JS_NULL;
    auto parsed=JS_ParseJSON(ctx,raw.data(),raw.size(),"trofy.playtime");
    if(JS_IsException(parsed)){JS_FreeValue(ctx,JS_GetException(ctx));return JS_NULL;}
    return parsed;
}
#endif
JSValue exit_app(JSContext*, JSValueConst, int, JSValueConst*) {
    exit_requested = true;
    trofy::cancel_collection();
    return JS_UNDEFINED;
}
JSValue pad_state(JSContext* ctx, JSValueConst, int, JSValueConst*) {
    JSValue result = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, result, "connected", JS_NewBool(ctx, state.connected));
    JS_SetPropertyStr(ctx, result, "buttons", JS_NewInt64(ctx, state.buttons));
    return result;
}
JSValue startup(JSContext* ctx, JSValueConst, int, JSValueConst*) {
    JSValue result = JS_NewObject(ctx);
    int user = -1;
    char name[128] = {};
    int status = sceUserServiceGetForegroundUser(&user);
    if (status == 0 && user != -1) {
        if (sceUserServiceGetUserName(user, name, sizeof name) == 0) {
            name[sizeof name - 1] = '\0';
            JS_SetPropertyStr(ctx, result, "name", JS_NewString(ctx, name));
        }
        startup_user = user;
        trofy_feedback_profile(static_cast<unsigned>(user));
        JS_SetPropertyStr(ctx,result,"diagnostic",JS_NewString(ctx,trofy::store_mode()));
        auto cached=trofy::public_catalog(trofy::cached_catalog(static_cast<unsigned>(user)));
        if(!cached.empty()){
            auto value=JS_ParseJSON(ctx,cached.data(),cached.size(),"trofy.owned-cache");
            if(!JS_IsException(value))JS_SetPropertyStr(ctx,result,"cached",value);
            else JS_FreeValue(ctx,JS_GetException(ctx));
        }
        trofy_set_artwork_profile(static_cast<unsigned>(user));
        trofy::start_collection(static_cast<unsigned>(user));
        JS_SetPropertyStr(ctx, result, "pending", JS_NewBool(ctx, true));
    } else {trofy::store_startup_failed();JS_SetPropertyStr(ctx, result, "diagnostic", JS_NewString(ctx, ("PROFILE:"+std::to_string(status)).c_str()));}
    return result;
}
JSValue poll_startup(JSContext* ctx,JSValueConst,int,JSValueConst*) {
    if(!trofy::collection_ready())return JS_NULL;
    int current=-1;
    if(sceUserServiceGetForegroundUser(&current)!=0||current!=startup_user){
        trofy::cancel_collection();
        trofy::store_startup_failed();
        constexpr char message[]="{\"mode\":\"unavailable\",\"games\":[],\"trophies\":[],\"memories\":[],\"diagnostics\":[\"PROFILE:CHANGED\"]}";
        return JS_ParseJSON(ctx,message,sizeof(message)-1,"trofy.diagnostic");
    }
    auto result=trofy::public_catalog(trofy::take_collection());
    if(!trofy::store_ready())trofy::store_startup_failed();
    if(result.empty())return JS_NewObject(ctx);
    auto snapshot=JS_ParseJSON(ctx,result.data(),result.size(),"trofy.snapshot");
    if(!JS_IsException(snapshot))trofy_register_startup_artwork(ctx,snapshot);
    return snapshot;
}
JSValue cancel_startup(JSContext*,JSValueConst,int,JSValueConst*) {
    trofy::cancel_collection();trofy::store_startup_failed();return JS_UNDEFINED;
}
}
void ps5_react_install_host_api(JSContext* ctx) {
    timespec now{};
    if (clock_gettime(CLOCK_REALTIME, &now) == 0)
        er_runtime_set_wall_clock(static_cast<std::int64_t>(now.tv_sec) * 1000 + now.tv_nsec / 1000000);
    JSValue global = JS_GetGlobalObject(ctx);
    trofy_install_feedback(ctx,global);
    trofy_install_artwork_api(ctx,global);
    JSValue api = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, api, "platform", JS_NewString(ctx, "ps5"));
    int language=-1;
    const int language_result=sceSystemServiceParamGetInt(1,&language);
    trofy::reader_language_id.store(language_result==0?language:-1);
    JS_SetPropertyStr(ctx,api,"language",JS_NewString(ctx,trofy::system_language(language_result,language)));
    JS_SetPropertyStr(ctx,api,"systemLanguage",JS_NewInt32(ctx,language));
    JS_SetPropertyStr(ctx,api,"languageReadStatus",JS_NewInt32(ctx,language_result));
    JS_SetPropertyStr(ctx, api, "exit", JS_NewCFunction(ctx, exit_app, "exit", 0));
    JSValue pad = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, pad, "state", JS_NewCFunction(ctx, pad_state, "state", 0));
    JS_SetPropertyStr(ctx, api, "pad", pad);
    JS_SetPropertyStr(ctx, global, "__ps5ReactNative", api);
    JSValue read_only = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, read_only, "readStartup", JS_NewCFunction(ctx, startup, "readStartup", 0));
    JS_SetPropertyStr(ctx, read_only, "pollStartup", JS_NewCFunction(ctx, poll_startup, "pollStartup", 0));
    JS_SetPropertyStr(ctx, read_only, "cancelStartup", JS_NewCFunction(ctx, cancel_startup, "cancelStartup", 0));
    JS_SetPropertyStr(ctx, global, "__trofyReadOnly", read_only);
#ifdef TROFY_LOCAL_READER
    JSValue web=JS_NewObject(ctx);
    JS_SetPropertyStr(ctx,web,"start",JS_NewCFunction(ctx,start_web,"start",0));
    JS_SetPropertyStr(ctx,web,"status",JS_NewCFunction(ctx,web_status,"status",0));
    JS_SetPropertyStr(ctx,web,"ticket",JS_NewCFunction(ctx,web_ticket,"ticket",0));
    JS_SetPropertyStr(ctx,web,"pin",JS_NewCFunction(ctx,web_pin,"pin",0));
    JS_SetPropertyStr(ctx,web,"qrImage",JS_NewCFunction(ctx,web_qr_image,"qrImage",2));
    JS_SetPropertyStr(ctx,global,"__trofyWeb",web);
    JSValue updater=JS_NewObject(ctx);
    JS_SetPropertyStr(ctx,updater,"status",JS_NewCFunction(ctx,update_status,"status",0));
    JS_SetPropertyStr(ctx,updater,"refresh",JS_NewCFunction(ctx,update_refresh,"refresh",0));
    JS_SetPropertyStr(ctx,updater,"check",JS_NewCFunction(ctx,update_check,"check",0));
    JS_SetPropertyStr(ctx,updater,"download",JS_NewCFunction(ctx,update_download,"download",0));
    JS_SetPropertyStr(ctx,updater,"cancel",JS_NewCFunction(ctx,update_cancel_fn,"cancel",0));
    JS_SetPropertyStr(ctx,updater,"apply",JS_NewCFunction(ctx,update_apply,"apply",0));
    JS_SetPropertyStr(ctx,global,"__trofyUpdate",updater);
    JSValue playtime=JS_NewObject(ctx);
    JS_SetPropertyStr(ctx,playtime,"set",JS_NewCFunction(ctx,playtime_set,"set",2));
    JS_SetPropertyStr(ctx,playtime,"reset",JS_NewCFunction(ctx,playtime_reset,"reset",1));
    JS_SetPropertyStr(ctx,playtime,"poll",JS_NewCFunction(ctx,playtime_poll,"poll",0));
    JS_SetPropertyStr(ctx,global,"__trofyPlaytime",playtime);
#endif
    JS_FreeValue(ctx, global);
    // Deliberately no fs, network, archives, packages, browser, power, relaunch,
    // elevation, memory inspection, device probes or mutable native service.
}
void trofy_stop_web_launch() {
#ifdef TROFY_LOCAL_READER
    web_cancel=true;if(web_joinable){pthread_join(web_worker,nullptr);web_joinable=false;}
    update_cancel=true;if(update_joinable){pthread_join(update_worker,nullptr);update_joinable=false;}
    playtime_cancel=true;if(playtime_joinable){pthread_join(playtime_worker,nullptr);playtime_joinable=false;}
#endif
}
bool ps5_react_exit_requested() { return exit_requested; }
void ps5_react_set_gamepad(const GamepadState& value) { state = value; }
bool ps5_react_frame(JSContext* ctx, double elapsed_ms) {
    static double profile_elapsed=0;profile_elapsed+=elapsed_ms;
    if(startup_user!=-1&&profile_elapsed>=500){
        profile_elapsed=0;int current=-1;
        if(sceUserServiceGetForegroundUser(&current)||current!=startup_user){
            exit_requested=true;trofy::cancel_collection();return true;
        }
    }
    JSValue global = JS_GetGlobalObject(ctx);
    JSValue fn = JS_GetPropertyStr(ctx, global, "__ps5ReactFrame");
    bool ok = true;
    if (JS_IsFunction(ctx, fn)) {
        JSValue arg = JS_NewFloat64(ctx, elapsed_ms);
        JSValue result = JS_Call(ctx, fn, global, 1, &arg);
        ok = !JS_IsException(result);
        if (!ok) JS_FreeValue(ctx, JS_GetException(ctx));
        JS_FreeValue(ctx, result); JS_FreeValue(ctx, arg);
    }
    JS_FreeValue(ctx, fn); JS_FreeValue(ctx, global);
    return ok;
}
