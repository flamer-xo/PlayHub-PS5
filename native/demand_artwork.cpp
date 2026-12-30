// GPL-3.0-or-later. Originals remain at native resolution. Only Trofy-owned covers persist.
#include "demand_artwork.hpp"
#include "reader_broker.hpp"
#include "reader_socket.hpp"
#include "reader_protocol.hpp"
#include "persistent_store.hpp"
#include "card_backdrop.hpp"
#include "image_budget.hpp"
#ifdef TROFY_HAVE_FFMPEG
#include "video_player.hpp"
#endif
#include <algorithm>
#include <atomic>
#include <chrono>
#include <map>
#include <deque>
#include <pthread.h>
#include <string>
#include <vector>
#include <array>
extern "C" {
#include "er_scene.h"
std::uint32_t* er_software_framebuffer(void);
int sceUserServiceGetForegroundUser(int*);
void hui_heap_capacity(std::size_t*,std::size_t*,std::size_t*) __attribute__((weak));
void hui_heap_stats(std::size_t*,std::size_t*,std::size_t*,std::size_t*) __attribute__((weak));
}
#ifndef TROFY_LOCAL_READER
void trofy_install_artwork_api(JSContext*,JSValueConst){}
void trofy_set_artwork_profile(unsigned){}
void trofy_artwork_tick(){}
void trofy_stop_artwork(){}
void trofy_release_artwork(){}
bool trofy_cover_color(const char*,unsigned&){return false;}
const trofy::OriginalImage* trofy_active_photo(const std::string&){return nullptr;}
const trofy::OriginalImage* trofy_cached_photo(const std::string&){return nullptr;}
std::vector<std::string> trofy_take_ready_photos(){return {};}
#else
namespace {
using Clock=std::chrono::steady_clock;
struct Asset {
    trofy::ArtRequest request;
    trofy::OriginalImage image;
    std::string source,error;
    unsigned refs=0,accent=0;
    bool sampled=false,visited=false;
    std::uint64_t touched=0,retire=0,background_viewed=0;
    bool pending=true,loading=false;
    bool warming=false;
    bool large_reservation=false;
    unsigned budget_waits=0;
    bool needs_keyframe=false;
    unsigned recovery_attempts=0;
};
std::map<std::string,Asset> assets;
std::map<unsigned,std::string> leases;
// Queue only IDs. A 500-title catalog must never pin 500 decoded images.
std::deque<std::string> library;
std::uint64_t warm_after=0;
bool sample_color(const Asset&,unsigned&);
unsigned profile=0,next_token=0;
// Separate pools keep total registered images strictly below ERUI_IMAGE_REGISTRY_MAX (256):
//   cover_pool_limit (160) + other_slot_limit (64) + 1 avatar = 225 max (< 256).
// Gallery thumbnails and 4K photos can NEVER evict cached game covers.
constexpr std::size_t cover_pool_limit=160;
constexpr std::size_t other_slot_limit=64;
constexpr unsigned warming_queue_limit=64;
std::size_t cache_budget=trofy::original_cache_budget;
std::size_t photo_lru_limit(){return cache_budget>=192*1024*1024?4u:cache_budget>=128*1024*1024?3u:2u;}
std::vector<std::string> ready_photos;
std::size_t peak_pixels=0;
std::uint64_t frame=0,touch=0;
// Dedicated non-evicting native slot for the synced profile avatar.
std::string avatar_source,avatar_rev,avatar_pending_rev;
trofy::OriginalImage avatar_image;
unsigned avatar_w=0,avatar_h=0;
bool gallery=false,video=false;
bool avatar_fetch_pending=false,avatar_fetch_running=false;

std::vector<std::uint32_t> card_pixels;
std::string card_source,card_asset_key;
std::uint64_t card_retire=0,card_gen=0;
bool card_loaded=false;
void unload_card_backdrop(){
    if(card_loaded&&!card_source.empty())er_image_unload(card_source.c_str());
    card_pixels.clear();card_pixels.shrink_to_fit();card_source.clear();card_asset_key.clear();card_loaded=false;card_retire=0;
}
JSValue blur_backdrop(JSContext* ctx,JSValueConst,int,JSValueConst*){
    if(card_loaded&&card_asset_key.empty()){card_retire=0;return JS_NewString(ctx,card_source.c_str());}
    unload_card_backdrop();
    card_pixels=trofy_card_blur(er_software_framebuffer(),1600,900);
    std::string next="trofy-card-backdrop-"+std::to_string(++card_gen);
    if(card_pixels.empty()||!er_image_load_argb(next.c_str(),card_pixels.data(),200,112,true)){card_pixels.clear();return JS_NULL;}
    card_source=std::move(next);card_asset_key.clear();card_loaded=true;card_retire=0;return JS_NewString(ctx,card_source.c_str());
}
JSValue clear_backdrop(JSContext*,JSValueConst,int,JSValueConst*){if(card_loaded)card_retire=frame+3;return JS_UNDEFINED;}
bool configured=false,started=false;
std::vector<std::string> failure_history;
void record_failure(const std::string& id,const std::string& error){
    auto line=id+" | "+error;
    // Bounded in-memory history, so eviction does not erase the explanation.
    failure_history.erase(std::remove(failure_history.begin(),failure_history.end(),line),failure_history.end());
    failure_history.insert(failure_history.begin(),line);
    if(failure_history.size()>12)failure_history.resize(12);
}
pthread_t worker{};
std::atomic<bool> canceled{false},ready{false};
std::vector<trofy::ArtRequest> requests;
std::vector<trofy::ArtReply> replies;
std::size_t receive_budget=0;
bool batch_is_warming=false,decode_keyframe=false;
trofy::PageRequest page_request;
std::string page_reply;
bool page_pending=false,page_running=false,page_ready=false,page_cancel_requested=false,last_job_was_page=false;
std::string media_index_reply;
bool media_index_pending=false,media_index_running=false,media_index_ready=false;

trofy::OriginalImage avatar_fetch_image;
std::string avatar_fetch_error;
Clock::time_point next_batch{},profile_due{};
bool same_profile(){int current=-1;return configured&&!sceUserServiceGetForegroundUser(&current)&&static_cast<unsigned>(current)==profile;}
std::size_t cover_count(){
    std::size_t n=0;
    for(const auto& [id,a]:assets){(void)id;if(a.request.kind=="cover")++n;}
    return n;
}
std::size_t other_count(){
    std::size_t n=0;
    for(const auto& [id,a]:assets){(void)id;if(a.request.kind!="cover")++n;}
    return n;
}
std::size_t bytes(){std::size_t total=0;for(const auto& entry:assets)total+=entry.second.image.argb.size()*4;return total;}
std::size_t reservation(const std::vector<trofy::ArtRequest>& batch){
    std::size_t total=0;
    for(const auto& request:batch){
        // Full photos/wallpapers can be 4K; console gallery previews are HD.
        // Leave space for the other originals in the SAME batch as the wall.
        auto found=assets.find(request.kind+":"+request.key);
        bool large=found!=assets.end()&&(found->second.large_reservation||(found->second.warming&&!found->second.refs&&request.kind=="background"));
        total+=large&&request.kind=="photo"?trofy::capture_source_limit
            :large||request.kind=="photo"?trofy::original_image_pixels*4
            :request.kind=="background"?8*1024*1024
            :request.kind=="mediaThumb"?8*1024*1024:4*1024*1024;
    }
    return std::min(total,cache_budget);
}
// Dedicated pool eviction: Gallery/mediaThumb/photo churn ONLY evicts from the
// non-cover pool. Covers are ONLY evicted if the cover pool itself exceeds
// cover_pool_limit (160) or memory budget cannot be met without touching covers.
bool evict_non_cover(std::size_t required){
    std::vector<decltype(assets.begin())> eligible;
    for(auto it=assets.begin();it!=assets.end();++it)
        if(it->second.request.kind!="cover"&&!it->second.refs&&!it->second.loading&&frame>=it->second.retire)eligible.push_back(it);
    std::uint64_t latest=0,previous=0;
    for(const auto& [id,asset]:assets){
        (void)id;
        if(asset.source.empty())continue;
        const auto viewed=asset.background_viewed;
        if(viewed>latest){previous=latest;latest=viewed;}
        else if(viewed>previous)previous=viewed;
    }
    auto prio=[&](const Asset& a){
        if(a.background_viewed&&a.background_viewed>=previous)return 4;
        return a.request.kind=="photo"?0:a.request.kind=="mediaThumb"?1:a.request.kind=="background"?2:3;
    };
    std::sort(eligible.begin(),eligible.end(),[&](auto a,auto b){
        auto ar=prio(a->second),br=prio(b->second);
        return ar==br?a->second.touched<b->second.touched:ar<br;
    });
    auto remaining=bytes();auto others=other_count();std::size_t take=0;
    while(remaining+required>cache_budget||others>=other_slot_limit){
        if(take==eligible.size())return false;
        remaining-=eligible[take++]->second.image.argb.size()*4;
        if(others)--others;
    }
    for(std::size_t i=0;i<take;i++){
        auto it=eligible[i];if(!it->second.source.empty())er_image_unload(it->second.source.c_str());assets.erase(it);
    }
    return true;
}
bool evict_cover_slot(){
    auto covers=cover_count();
    if(covers<cover_pool_limit)return true;
    auto oldest=assets.end();
    for(auto it=assets.begin();it!=assets.end();++it){
        const auto& a=it->second;
        if(a.request.kind!="cover"||a.refs||a.loading||frame<a.retire)continue;
        if(oldest==assets.end()||a.touched<oldest->second.touched)oldest=it;
    }
    if(oldest==assets.end())return false;
    if(!oldest->second.source.empty())er_image_unload(oldest->second.source.c_str());
    assets.erase(oldest);
    return true;
}
bool evict(std::size_t required){
    if(bytes()+required<=cache_budget&&other_count()<other_slot_limit)return true;
    return evict_non_cover(required);
}
bool reserve_requests(std::vector<trofy::ArtRequest>& batch){
    const bool all_covers=std::all_of(batch.begin(),batch.end(),[](const auto& r){return r.kind=="cover";});
    auto try_reserve=[&](){
        if(bytes()+reservation(batch)<=cache_budget)return true;
        if(evict_non_cover(reservation(batch)))return true;
        if(all_covers)return bytes()+reservation(batch)<=cache_budget;
        return false;
    };
    bool reserved=try_reserve();
    while(!reserved&&batch.size()>1){
        auto& deferred=batch.back();assets[deferred.kind+":"+deferred.key].loading=false;batch.pop_back();
        reserved=try_reserve();
    }
    return reserved;
}
std::string js_string(JSContext* ctx,JSValueConst value){
    std::size_t size=0;auto p=JS_ToCStringLen(ctx,&size,value);std::string s;
    if(p&&size<=trofy::capture_key_limit)s.assign(p,size);JS_FreeCString(ctx,p);return s;
}
bool valid(const std::string& kind,const std::string& key){
    if(kind!="cover"&&kind!="background"&&kind!="trophy"&&kind!="mediaThumb"&&kind!="photo")return false;
    return trofy::valid_art_key(kind,key);
}
JSValue state(JSContext* ctx,unsigned token,const Asset* asset){
    auto value=JS_NewObject(ctx);JS_SetPropertyStr(ctx,value,"token",JS_NewUint32(ctx,token));
    if(asset){
        if(!asset->source.empty())JS_SetPropertyStr(ctx,value,"source",JS_NewString(ctx,asset->source.c_str()));
        if(!asset->error.empty())JS_SetPropertyStr(ctx,value,"error",JS_NewString(ctx,asset->error.c_str()));
        JS_SetPropertyStr(ctx,value,"bytes",JS_NewUint32(ctx,asset->image.argb.size()*4));
        JS_SetPropertyStr(ctx,value,"width",JS_NewUint32(ctx,asset->image.width));
        JS_SetPropertyStr(ctx,value,"height",JS_NewUint32(ctx,asset->image.height));
        JS_SetPropertyStr(ctx,value,"pending",JS_NewBool(ctx,asset->pending||asset->loading));
    }return value;
}
bool recover_on_revisit(Asset& asset){
    const auto& error=asset.error;
    if(asset.loading||asset.pending||asset.recovery_attempts>=2
       ||(!error.starts_with("LOADER:")&&!error.starts_with("TFI3 ")&&!error.starts_with("TFA3 ")&&!error.starts_with("photo deadline")
          &&error!="ART:MEMORY_BUDGET"&&error!="ART:ERROR:3"&&error!="ART:ERROR:4"&&error!="ART:INCOMPLETE"))return false;
    ++asset.recovery_attempts;asset.error.clear();asset.pending=true;asset.budget_waits=0;
    next_batch=Clock::time_point{};return true;
}
void prioritize_visible(const Asset& asset){
    if(!asset.pending||asset.loading||!started||requests.empty())return;
    // A clicked photo supersedes even a batch of still-visible grid tiles.
    if(asset.request.kind=="photo"||(asset.request.kind=="mediaThumb"&&batch_is_warming)){
        canceled.store(true);
        next_batch=Clock::time_point{};
    }
}
JSValue retain(JSContext* ctx,JSValueConst,int argc,JSValueConst* argv){
    if(argc!=2||!same_profile())return JS_NULL;
    auto kind=js_string(ctx,argv[0]),key=js_string(ctx,argv[1]);if(!valid(kind,key)||leases.size()>=96)return JS_NULL;
    auto id=kind+":"+key;auto found=assets.find(id);
    if(found==assets.end()){
        if(kind=="cover"){
            if(!evict_cover_slot())return JS_NULL;
        }else{
            if(!evict(0))return JS_NULL;
        }
        Asset asset;asset.request={kind,key};found=assets.emplace(id,std::move(asset)).first;
        next_batch=Clock::time_point{};
    }
    auto& asset=found->second;recover_on_revisit(asset);asset.visited=true;asset.refs++;asset.touched=++touch;
    if(asset.warming){asset.warming=false;next_batch=Clock::time_point{};}
    prioritize_visible(asset);
    if(kind=="background")asset.background_viewed=asset.touched;
    do{++next_token;}while(!next_token||leases.contains(next_token));leases[next_token]=id;
    return state(ctx,next_token,&asset);
}
Asset* peek_asset(const std::string& kind,const std::string& key){
    auto found=assets.find(kind+":"+key);if(found==assets.end())return nullptr;
    if(!found->second.source.empty()){
        // Protect the synchronous render-to-effect handoff, including warmed
        // assets which have never held a lease. Pixels stay within the LRU cap.
        found->second.retire=std::max(found->second.retire,frame+3);
        found->second.touched=++touch;
    }
    return &found->second;
}
JSValue peek(JSContext* ctx,JSValueConst,int argc,JSValueConst* argv){
    if(argc!=2||!same_profile())return JS_NULL;
    auto kind=js_string(ctx,argv[0]),key=js_string(ctx,argv[1]);if(!valid(kind,key))return JS_NULL;
    auto asset=peek_asset(kind,key);return asset?state(ctx,0,asset):JS_NULL;
}
JSValue has_cover(JSContext* ctx,JSValueConst,int argc,JSValueConst* argv){
    if(argc!=1||!same_profile())return JS_FALSE;
    auto key=js_string(ctx,argv[0]);if(!valid("cover",key))return JS_FALSE;
    auto found=assets.find("cover:"+key);
    return JS_NewBool(ctx,found!=assets.end()&&!found->second.source.empty());
}
JSValue get_avatar(JSContext* ctx,JSValueConst,int,JSValueConst*){
    if(!same_profile()||avatar_source.empty())return JS_NULL;
    auto obj=JS_NewObject(ctx);
    JS_SetPropertyStr(ctx,obj,"source",JS_NewString(ctx,avatar_source.c_str()));
    JS_SetPropertyStr(ctx,obj,"rev",JS_NewString(ctx,avatar_rev.c_str()));
    JS_SetPropertyStr(ctx,obj,"width",JS_NewUint32(ctx,avatar_w));
    JS_SetPropertyStr(ctx,obj,"height",JS_NewUint32(ctx,avatar_h));
    return obj;
}
JSValue media_priority(JSContext* ctx,JSValueConst,int argc,JSValueConst* argv){
    gallery=argc>0&&JS_ToBool(ctx,argv[0])>0;
    video=argc>1&&JS_ToBool(ctx,argv[1])>0;
    if(started&&!requests.empty()&&(video||(gallery&&batch_is_warming)))canceled=true;
    next_batch={};
    return JS_UNDEFINED;
}
JSValue blur_asset(JSContext* ctx,JSValueConst,int argc,JSValueConst* argv){
    if(argc!=2||!same_profile())return JS_NULL;
    auto kind=js_string(ctx,argv[0]),key=js_string(ctx,argv[1]);if(!valid(kind,key))return JS_NULL;
    auto id=kind+":"+key;
    if(card_loaded&&card_asset_key==id){card_retire=0;return JS_NewString(ctx,card_source.c_str());}
    auto found=assets.find(id);
    if(found==assets.end()||found->second.image.argb.empty())return JS_NULL;
    auto blurred=trofy_card_blur(found->second.image.argb.data(),found->second.image.width,found->second.image.height);
    if(blurred.empty())return JS_NULL;
    unload_card_backdrop();
    std::string next="trofy-card-backdrop-"+std::to_string(++card_gen);
    if(!er_image_load_argb(next.c_str(),blurred.data(),200,112,true))return JS_NULL;
    card_pixels=std::move(blurred);card_source=std::move(next);card_asset_key=std::move(id);card_loaded=true;card_retire=0;
    return JS_NewString(ctx,card_source.c_str());
}
JSValue warm_covers(JSContext* ctx,JSValueConst,int argc,JSValueConst* argv){
    if(argc!=1||!same_profile()||!JS_IsArray(argv[0]))return JS_UNDEFINED;
    auto length=JS_GetPropertyStr(ctx,argv[0],"length");
    unsigned count=0;JS_ToUint32(ctx,&count,length);JS_FreeValue(ctx,length);
    library.clear();warm_after=0;
    for(unsigned i=0;i<std::min(4096u,count);++i){
        auto value=JS_GetPropertyUint32(ctx,argv[0],i);
        auto key=js_string(ctx,value);JS_FreeValue(ctx,value);
        if(key.size()==9&&valid("cover",key)&&!assets.contains("cover:"+key))library.push_back(key);
    }
    return JS_UNDEFINED;
}
// Warm up to 8 covers per batch into the dedicated non-evicting cover pool.
void fill_library(){
    if(gallery||video)return;
    unsigned count=0;
    while(!library.empty()&&count<8){
        auto key=library.front();
        if(assets.contains("cover:"+key)){library.pop_front();continue;}
        if(cover_count()>=cover_pool_limit||bytes()+(count+1)*4*1024*1024>cache_budget){
            if(!evict_cover_slot()||bytes()+(count+1)*4*1024*1024>cache_budget){warm_after=frame+30;return;}
        }
        Asset a;a.request={"cover",key};a.warming=true;a.touched=++touch;
        assets.emplace("cover:"+key,std::move(a));library.pop_front();++count;
    }
}
void trim_photo_lru(){
    const auto limit=photo_lru_limit();
    std::vector<decltype(assets.begin())> cached_photos;
    for(auto it=assets.begin();it!=assets.end();++it){
        if(it->second.request.kind=="photo"&&!it->second.image.argb.empty()&&!it->second.refs&&!it->second.loading)
            cached_photos.push_back(it);
    }
    if(cached_photos.size()<=limit)return;
    std::sort(cached_photos.begin(),cached_photos.end(),[](auto a,auto b){return a->second.touched<b->second.touched;});
    std::size_t remove_count=cached_photos.size()-limit;
    for(std::size_t i=0;i<remove_count;i++){
        auto it=cached_photos[i];
        if(!it->second.source.empty())er_image_unload(it->second.source.c_str());
        assets.erase(it);
    }
}
JSValue prefetch(JSContext* ctx,JSValueConst,int argc,JSValueConst* argv){
    if(argc!=2||!same_profile())return JS_UNDEFINED;
    auto kind=js_string(ctx,argv[0]),key=js_string(ctx,argv[1]);
    if((kind!="cover"&&kind!="trophy"&&kind!="mediaThumb"&&kind!="background"&&kind!="photo")||!valid(kind,key))return JS_UNDEFINED;
    if(kind=="cover"){
        if(cover_count()>=cover_pool_limit)return JS_UNDEFINED;
    }else{
        if(other_count()>=other_slot_limit)return JS_UNDEFINED;
    }
    if(kind=="background"&&std::any_of(assets.begin(),assets.end(),[](const auto& item){return item.second.warming&&item.second.request.kind=="background";}))return JS_UNDEFINED;
    if(kind=="photo"){
        // Keep at most 2 pending speculative photo pre-decodes so rapid scrolling never queues excess 4K frames.
        unsigned pending_photos=0;
        for(const auto& [id,asset]:assets){(void)id;if(asset.request.kind=="photo"&&asset.warming&&asset.pending)pending_photos++;}
        if(pending_photos>=2)return JS_UNDEFINED;
    }
    unsigned waiting=0;for(const auto& [id,asset]:assets){(void)id;waiting+=asset.warming;}
    if(waiting>=warming_queue_limit)return JS_UNDEFINED;
    auto id=kind+":"+key;
    if(auto existing=assets.find(id);existing!=assets.end()){existing->second.touched=++touch;return JS_UNDEFINED;}
    Asset asset;asset.request={kind,key};asset.warming=true;asset.touched=++touch;assets.emplace(id,std::move(asset));
    next_batch=Clock::time_point{};return JS_UNDEFINED;
}
JSValue cancel_prefetch(JSContext* ctx,JSValueConst,int argc,JSValueConst* argv){
    std::string filter_kind;
    if(argc>=1&&JS_IsString(argv[0]))filter_kind=js_string(ctx,argv[0]);
    for(auto it=assets.begin();it!=assets.end();){
        const auto& a=it->second;
        if(a.warming&&!a.refs&&!a.loading&&a.pending&&a.source.empty()
           &&(filter_kind.empty()||a.request.kind==filter_kind)){
            it=assets.erase(it);
        }else{
            ++it;
        }
    }
    if(started&&!page_running&&!media_index_running){
        if(!batch_is_warming&&filter_kind!="mediaThumb")return JS_UNDEFINED;
        const bool match=filter_kind.empty()||std::any_of(requests.begin(),requests.end(),[&](const auto& r){return r.kind==filter_kind;});
        if(match&&std::any_of(requests.begin(),requests.end(),[&](const auto& r){
            auto it=assets.find(r.kind+":"+r.key);
            return (filter_kind.empty()||r.kind==filter_kind)&&it!=assets.end()&&!it->second.refs;
        }))canceled.store(true);
    }
    return JS_UNDEFINED;
}
JSValue release(JSContext* ctx,JSValueConst,int argc,JSValueConst* argv){
    unsigned token=0;if(argc!=1||JS_ToUint32(ctx,&token,argv[0]))return JS_UNDEFINED;
    auto lease=leases.find(token);if(lease==leases.end())return JS_UNDEFINED;
    auto found=assets.find(lease->second);
    if(found!=assets.end()&&found->second.refs){auto& asset=found->second;asset.refs--;asset.retire=frame+3;asset.touched=++touch;}
    if(found!=assets.end()&&!found->second.refs&&found->second.request.kind=="photo"){
        if(found->second.loading)canceled.store(true);
        else trim_photo_lru();
    }
    if(found!=assets.end()&&found->second.loading&&found->second.request.kind=="mediaThumb"&&
       std::none_of(requests.begin(),requests.end(),[](const auto& r){
           auto it=assets.find(r.kind+":"+r.key);return it!=assets.end()&&it->second.refs;
       }))canceled=true;
    leases.erase(lease);return JS_UNDEFINED;
}
JSValue poll(JSContext* ctx,JSValueConst,int,JSValueConst*){
    auto out=JS_NewArray(ctx);unsigned index=0;
    if(!same_profile()){for(const auto& lease:leases){auto item=state(ctx,lease.first,nullptr);JS_SetPropertyStr(ctx,item,"error",JS_NewString(ctx,"PROFILE:CHANGED"));JS_SetPropertyUint32(ctx,out,index++,item);}return out;}
    for(const auto& lease:leases){auto found=assets.find(lease.second);if(found!=assets.end())
        JS_SetPropertyUint32(ctx,out,index++,state(ctx,lease.first,&found->second));}
    return out;
}
JSValue status(JSContext* ctx,JSValueConst,int,JSValueConst*){
    unsigned ok=0,failed=0,pending=0;
    for(const auto& entry:assets){const auto& asset=entry.second;
        ok+=!asset.source.empty();failed+=!asset.error.empty();pending+=asset.pending||asset.loading;}
    auto value="ORIGINAL:OK:"+std::to_string(ok)+":FAIL:"+std::to_string(failed)+":PENDING:"+std::to_string(pending)
        +":KiB:"+std::to_string(bytes()/1024);
    return JS_NewString(ctx,value.c_str());
}
JSValue memory_stats(JSContext* ctx,JSValueConst,int,JSValueConst*){
    std::size_t capacity=0,before=0,after=0,live=0,peak=0,blocks=0,failures=0;
    if(hui_heap_capacity)hui_heap_capacity(&capacity,&before,&after);
    if(hui_heap_stats)hui_heap_stats(&live,&peak,&blocks,&failures);
    auto out=JS_NewObject(ctx);
    for(const auto& item:std::vector<std::pair<const char*,std::size_t>>{{"heapCapacity",capacity},{"heapUsed",live},{"heapPeak",peak},{"allocationFailures",failures},{"pixelUsed",bytes()},{"pixelPeak",peak_pixels},{"pixelLimit",cache_budget}})
        JS_SetPropertyStr(ctx,out,item.first,JS_NewUint32(ctx,static_cast<unsigned>(item.second)));
    return out;
}
JSValue history(JSContext* ctx,JSValueConst,int,JSValueConst*){
    auto out=JS_NewArray(ctx);unsigned index=0;
    for(const auto& line:failure_history)JS_SetPropertyUint32(ctx,out,index++,JS_NewString(ctx,line.c_str()));
    return out;
}
JSValue details(JSContext* ctx,JSValueConst,int,JSValueConst*){
    auto out=JS_NewArray(ctx);unsigned index=0;
    for(const auto& [id,asset]:assets){
        if(asset.error.empty())continue;
        auto line=id+" | "+asset.error;
        JS_SetPropertyUint32(ctx,out,index++,JS_NewString(ctx,line.c_str()));
    }
    return out;
}
unsigned retry_failed(){
    unsigned count=0;
    for(auto& [id,asset]:assets){(void)id;
        if(asset.error.empty()||asset.loading)continue;
        asset.error.clear();asset.pending=true;asset.budget_waits=0;asset.recovery_attempts=0;count++;
    }
    return count;
}
JSValue retry(JSContext*,JSValueConst,int,JSValueConst*){
    if(same_profile())retry_failed();
    return JS_UNDEFINED;
}
JSValue request_page(JSContext* ctx,JSValueConst,int argc,JSValueConst* argv){
    if(argc!=3||!same_profile()||page_pending||page_running||page_ready)return JS_FALSE;
    auto kind=js_string(ctx,argv[0]),game=js_string(ctx,argv[1]),cursor=js_string(ctx,argv[2]);
    const bool is_real=game.size()==9&&(game.substr(0,4)=="PPSA"||game.substr(0,4)=="CUSA")&&game.find_first_not_of("0123456789",4)==std::string::npos;
    const bool is_cust=game.size()==9&&game.substr(0,4)=="CUST"&&game.find_first_not_of("0123456789",4)==std::string::npos;
    if((kind!="game"&&kind!="media"&&!(kind.size()==11&&kind.substr(0,7)=="trophy:"&&kind.find_first_not_of("0123456789",7)==std::string::npos))||(!is_real&&!is_cust)
       ||cursor.size()>100||cursor.find("..")!=std::string::npos)return JS_FALSE;
    page_request={game,kind,cursor};page_pending=true;page_cancel_requested=false;return JS_TRUE;
}
JSValue poll_page(JSContext* ctx,JSValueConst,int,JSValueConst*){
    if(!same_profile()||!page_ready)return JS_NULL;
    page_ready=false;auto result=JS_ParseJSON(ctx,page_reply.data(),page_reply.size(),"trofy.page");page_reply.clear();return result;
}
JSValue cancel_page(JSContext* ctx,JSValueConst,int argc,JSValueConst* argv){
    auto matches=[&](const trofy::PageRequest& req){
        if(argc<3)return true;
        return req.kind==js_string(ctx,argv[0])&&req.game==js_string(ctx,argv[1])&&req.cursor==js_string(ctx,argv[2]);
    };
    if(page_pending&&matches(page_request)){page_pending=false;page_cancel_requested=false;}
    if(page_running&&matches(page_request)){page_cancel_requested=true;canceled.store(true);}
    if(page_ready&&matches(page_request)){page_ready=false;page_reply.clear();}
    return JS_UNDEFINED;
}
JSValue index_all_media(JSContext*,JSValueConst,int,JSValueConst*){
    if(!same_profile()||media_index_pending||media_index_running||media_index_ready)return JS_FALSE;
    media_index_pending=true;
    return JS_TRUE;
}
JSValue poll_media_index(JSContext* ctx,JSValueConst,int,JSValueConst*){
    if(!same_profile()||!media_index_ready)return JS_NULL;
    media_index_ready=false;
    auto result=JS_ParseJSON(ctx,media_index_reply.data(),media_index_reply.size(),"trofy.media-index");
    media_index_reply.clear();
    return result;
}
void install_avatar(trofy::OriginalImage&& image){
    if(image.argb.empty())return;
    auto next="trofy-profile-avatar-"+std::to_string(++touch);
    if(!er_image_load_argb(next.c_str(),image.argb.data(),image.width,image.height,image.opaque))return;
    if(!avatar_source.empty())er_image_unload(avatar_source.c_str());
    avatar_source=std::move(next);avatar_rev=avatar_pending_rev;
    avatar_w=image.width;avatar_h=image.height;
    avatar_image=std::move(image);
    trofy::avatar_updated=true;
}
void* work(void*){
    if(avatar_fetch_running){
        avatar_fetch_image={};avatar_fetch_error.clear();
        auto loaded=trofy::read_original_batch(profile,canceled,3000,{{"avatar","profile"}},4*1024*1024);
        if(!loaded.empty()){
            if(!loaded[0].image.argb.empty())avatar_fetch_image=std::move(loaded[0].image);
            else avatar_fetch_error=loaded[0].error;
        }
    }else if(media_index_running){
        media_index_reply=trofy::read_through_loader(profile,canceled,3000,{"","media-index",""});
    }else if(page_running){page_reply=trofy::read_through_loader(profile,canceled,3000,page_request);
        if(!canceled.load()&&same_profile())(void)trofy::update_catalog(profile,page_reply);
    }else{
        std::vector<trofy::ArtRequest> missing;
        std::size_t remaining=receive_budget;
        for(const auto& request:requests){
            trofy::OriginalImage image;
            if(trofy::cached_artwork(profile,request.kind,request.key,image,remaining)){
                remaining-=image.argb.size()*4;replies.push_back({request,std::move(image),{}});
            }else missing.push_back(request);
        }
        if(!missing.empty()){
            // Publish cached thumbnails and photos before decoding missing
            // video frames. Each decode is separately cancelable on navigation.
            const bool captures=missing.front().kind=="photo"||missing.front().kind=="mediaThumb";
            auto loaded=decode_keyframe?std::vector<trofy::ArtReply>{{missing.front(),{},"ART:KEYFRAME"}}
                                       :trofy::read_original_batch(profile,canceled,captures?11000:5500,missing,remaining);
            for(const auto& item:loaded)remaining-=item.image.argb.size()*4;
            for(auto& reply:loaded){
#ifdef TROFY_HAVE_FFMPEG
                if(!canceled.load()&&same_profile()&&reply.image.argb.empty()&&reply.request.kind=="mediaThumb"
                   &&trofy::valid_video_stream_key(reply.request.key.data(),reply.request.key.size())){
                    if(!decode_keyframe){
                        reply.error="ART:NEEDS_FRAME";replies.push_back(std::move(reply));continue;
                    }
                    trofy::VideoStreamClient client;
                    if(client.open(profile,reply.request.key,canceled,nullptr,true)){
                        struct StreamCtx{trofy::VideoStreamClient* client;std::atomic<bool>* canceled;} sctx{&client,&canceled};
                        trofy::CustomVideoIO io{
                            &sctx,
                            [](void* opaque,unsigned char* dst,int size){
                                auto* c=static_cast<StreamCtx*>(opaque);
                                return c->client->read(dst,size,*c->canceled);
                            },
                            [](void* opaque,std::int64_t off,int whence){
                                auto* c=static_cast<StreamCtx*>(opaque);
                                return c->client->seek(off,whence);
                            }
                        };
                        trofy::OriginalImage keyframe;
                        if(trofy::extract_video_keyframe_io(io,keyframe,trofy::thumb_cache_max_w,trofy::thumb_cache_max_h)
                           &&!keyframe.argb.empty()&&keyframe.argb.size()*4<=remaining){
                            remaining-=keyframe.argb.size()*4;
                            client.close();
                            (void)trofy::VideoStreamClient::save_video_thumb(profile,reply.request.key,keyframe.width,keyframe.height,keyframe.argb.data(),canceled);
                            reply.image=std::move(keyframe);
                            reply.error.clear();
                        }
                        client.close();
                    }
                }
#endif
                if(!canceled.load()&&same_profile()&&!reply.image.argb.empty())(void)trofy::save_artwork(profile,reply.request.kind,reply.request.key,reply.image);
                replies.push_back(std::move(reply));
            }
        }
    }
    ready.store(true,std::memory_order_release);return nullptr;
}
}
void trofy_set_artwork_profile(unsigned user){
    if(profile!=user){
        if(!avatar_source.empty())er_image_unload(avatar_source.c_str());
        avatar_source.clear();avatar_rev.clear();avatar_pending_rev.clear();avatar_image={};avatar_w=avatar_h=0;
    }
    profile=user;configured=true;
}
void trofy_artwork_tick(){
    frame++;
    if(card_loaded&&card_retire&&frame>=card_retire)unload_card_backdrop();
    if(!configured)return;
    const int change=trofy::avatar_change.exchange(0);
    if(change){
        if(avatar_fetch_running)canceled=true;
        avatar_fetch_pending=change==1;
        avatar_pending_rev=std::to_string(++touch);
        if(change==2){
            std::lock_guard<std::mutex> lock(trofy::avatar_mutex);
            if(trofy::avatar_profile==profile&&same_profile())install_avatar(std::move(trofy::startup_avatar));
            trofy::startup_avatar={};
        }else if(change<0){
            trofy::avatar_updated=true;
            if(!avatar_source.empty())er_image_unload(avatar_source.c_str());
            avatar_source.clear();avatar_rev.clear();avatar_image={};avatar_w=avatar_h=0;
        }
    }
    // Poll the user service only while servicing foreground work.
    bool needed=(!library.empty()&&frame>=warm_after)||started||page_pending||media_index_pending||avatar_fetch_pending;
    for(const auto& entry:assets)needed=needed||((entry.second.refs||entry.second.warming)&&entry.second.pending);
    if(!needed)return;
    if(Clock::now()>=profile_due||(started&&ready.load(std::memory_order_acquire))){
        profile_due=Clock::now()+std::chrono::milliseconds(500);
        if(!same_profile()){trofy_stop_artwork();configured=false;return;}
    }
    if(started&&ready.load(std::memory_order_acquire)){
        pthread_join(worker,nullptr);started=false;batch_is_warming=false;
        if(avatar_fetch_running){
            avatar_fetch_running=false;
            if(!canceled.load())install_avatar(std::move(avatar_fetch_image));
            avatar_fetch_image={};avatar_fetch_error.clear();
        }else if(media_index_running){
            media_index_running=false;
            if(!canceled.load()&&!media_index_reply.empty())media_index_ready=true;
            else media_index_reply.clear();
        }else if(page_running){
            page_running=false;
            if(page_cancel_requested){page_cancel_requested=false;page_reply.clear();}
            else page_ready=true;
        }
        for(auto& reply:replies){auto found=assets.find(reply.request.kind+":"+reply.request.key);if(found==assets.end())continue;
            auto& asset=found->second;asset.loading=false;asset.pending=false;asset.warming=false;asset.error=reply.error;
            if(canceled.load()&&asset.refs&&reply.image.argb.empty()){
                asset.pending=true;asset.error.clear();continue;
            }
            if(canceled.load()&&!asset.refs){
                // Stale speculative batch canceled during fast scrolling: remove quietly without recording an error.
                assets.erase(found);continue;
            }
            if(asset.error=="ART:NEEDS_FRAME"){
                asset.needs_keyframe=true;asset.pending=true;asset.error.clear();continue;
            }
            if(asset.error=="ART:ERROR:3"&&!asset.large_reservation){
                asset.large_reservation=true;asset.error.clear();asset.pending=true;
                asset.warming=!asset.refs;
                next_batch=Clock::time_point{};continue;
            }
            if(!asset.error.empty())record_failure(reply.request.kind+":"+reply.request.key,asset.error);
            if(!reply.image.argb.empty()){
                asset.recovery_attempts=0;
                asset.source="trofy-original-"+std::to_string(++touch);
                asset.image=std::move(reply.image);
                if(asset.request.kind=="photo"){
                    ready_photos.push_back(reply.request.key);
                    trim_photo_lru();
                }
                peak_pixels=std::max(peak_pixels,bytes());
                if(!er_image_load_argb(asset.source.c_str(),asset.image.argb.data(),asset.image.width,asset.image.height,asset.image.opaque)){
                    asset.source.clear();asset.image={};asset.error="ART:REGISTRY";
                    record_failure(reply.request.kind+":"+reply.request.key,asset.error);
                }
            }
        }replies.clear();requests.clear();
    }
    if(started||Clock::now()<next_batch)return;
    const bool visible_art=std::any_of(assets.begin(),assets.end(),[](const auto& item){const auto& a=item.second;return a.refs&&a.pending&&!a.loading;});
    if(video)return;
    const bool visible_media=std::any_of(assets.begin(),assets.end(),[](const auto& item){
        const auto& a=item.second;
        return a.refs&&a.pending&&(a.request.kind=="mediaThumb"||a.request.kind=="photo");
    });
    if(avatar_fetch_pending&&!visible_art){avatar_fetch_pending=false;avatar_fetch_running=true;}
    else if(page_pending&&!visible_media&&(!visible_art||!last_job_was_page)){page_pending=false;page_running=true;}
    else if(media_index_pending&&!visible_art){media_index_pending=false;media_index_running=true;}
    last_job_was_page=page_running;
    if(!page_running&&!media_index_running&&!avatar_fetch_running){
        if(!visible_art&&!library.empty()&&frame>=warm_after&&std::none_of(assets.begin(),assets.end(),[](const auto& e){return e.second.warming&&e.second.request.kind=="cover";}))fill_library();
        std::vector<Asset*> waiting;
        for(auto& [id,asset]:assets){(void)id;if((asset.refs||(asset.warming&&!(gallery&&asset.request.kind=="cover")))&&asset.pending&&!asset.loading)waiting.push_back(&asset);}
        if(waiting.empty())return;
        auto priority=[](const Asset* a){
            if(a->refs)return a->request.kind=="photo"?-3:a->request.kind=="mediaThumb"?(a->needs_keyframe?-1:-2):a->request.kind=="cover"?0:a->request.kind=="background"?2:3;
            return a->request.kind=="cover"?4:a->request.kind=="photo"?5:6;
        };
        std::stable_sort(waiting.begin(),waiting.end(),[&](auto a,auto b){
            auto pa=priority(a),pb=priority(b);
            if(pa==pb&&(pa==-1||pa==-2))return a->touched<b->touched;
            return pa==pb?a->touched>b->touched:pa<pb;
        });
        const bool want_visible=waiting[0]->refs>0;
        batch_is_warming=!want_visible;
        decode_keyframe=waiting.front()->needs_keyframe;
        for(auto asset:waiting){
            if(want_visible&&!asset->refs)continue;
            if(asset->needs_keyframe!=decode_keyframe)continue;
            if(decode_keyframe&&!requests.empty())break;
            if(visible_media&&asset->request.kind!=waiting.front()->request.kind)continue;
            if(!requests.empty()&&requests.front().kind=="photo")break;
            auto proposed=requests;proposed.push_back(asset->request);
            const bool compact=std::all_of(proposed.begin(),proposed.end(),[](const auto& r){return r.kind=="cover"||r.kind=="trophy"||r.kind=="mediaThumb";});
            const std::size_t max_batch=want_visible&&asset->request.kind=="mediaThumb"?4u:want_visible?(compact?trofy::art_batch_max:4u):(compact?8u:1u);
            if(proposed.size()>max_batch)continue;
            if(!asset->refs){
                const bool full=asset->request.kind=="cover"?(cover_count()>=cover_pool_limit):(other_count()>=other_slot_limit);
                if(full||bytes()+reservation(proposed)>cache_budget){
                    if(requests.empty())asset->warming=false;
                    continue;
                }
            }
            asset->loading=true;requests.push_back(asset->request);
            if(requests.size()==max_batch)break;
        }
        if(!requests.empty()&&bytes()+reservation(requests)>cache_budget){
            for(const auto& entry:assets){
                const auto& asset=entry.second;
                if(!asset.refs&&asset.request.kind!="cover"&&!asset.image.argb.empty()&&frame<asset.retire){
                    for(const auto& r:requests)assets[r.kind+":"+r.key].loading=false;
                    requests.clear();batch_is_warming=false;return;
                }
            }
        }
    }
    if(requests.empty()&&!page_running&&!media_index_running&&!avatar_fetch_running)return;
    bool reserved=page_running||media_index_running||avatar_fetch_running||reserve_requests(requests);
    if(!reserved){
        for(const auto& request:requests){
            auto& asset=assets[request.kind+":"+request.key];asset.loading=false;
            if(++asset.budget_waits>=20){asset.pending=false;asset.warming=false;asset.error="ART:MEMORY_BUDGET";record_failure(request.kind+":"+request.key,asset.error);}
        }
        requests.clear();batch_is_warming=false;next_batch=Clock::now()+std::chrono::milliseconds(100);return;
    }
    receive_budget=std::min(trofy::original_transport_budget,cache_budget-bytes());
    if(!page_running&&!media_index_running&&!avatar_fetch_running&&receive_budget<4){
        for(const auto& request:requests){auto& asset=assets[request.kind+":"+request.key];asset.loading=false;asset.pending=false;asset.warming=false;asset.error="ART:MEMORY_BUDGET";}
        for(const auto& request:requests)record_failure(request.kind+":"+request.key,"ART:MEMORY_BUDGET");
        requests.clear();batch_is_warming=false;return;
    }
    canceled=false;ready=false;pthread_attr_t attr;
    int rc=pthread_attr_init(&attr);
    if(!rc){rc=pthread_attr_setstacksize(&attr,2*1024*1024);if(!rc)rc=pthread_create(&worker,&attr,work,nullptr);pthread_attr_destroy(&attr);}
    started=!rc;
    if(rc){
        if(avatar_fetch_running){avatar_fetch_running=false;}
        if(media_index_running){media_index_reply="{}";media_index_ready=true;media_index_running=false;}
        if(page_running){page_reply="{}";page_ready=true;page_running=false;}
        for(const auto& request:requests){auto& asset=assets[request.kind+":"+request.key];asset.loading=false;asset.pending=false;asset.warming=false;asset.error="ART:THREAD";}
        requests.clear();batch_is_warming=false;
    }
}
void trofy_stop_artwork(){library.clear();ready_photos.clear();canceled=true;if(started){pthread_join(worker,nullptr);started=false;}replies.clear();requests.clear();batch_is_warming=false;page_pending=page_running=page_ready=page_cancel_requested=false;page_reply.clear();media_index_pending=media_index_running=media_index_ready=false;media_index_reply.clear();avatar_fetch_pending=avatar_fetch_running=false;avatar_fetch_image={};}
void trofy_release_artwork(){library.clear();ready_photos.clear();unload_card_backdrop();if(!avatar_source.empty()){er_image_unload(avatar_source.c_str());avatar_source.clear();}avatar_rev.clear();avatar_pending_rev.clear();avatar_image={};avatar_w=avatar_h=0;for(auto& entry:assets)if(!entry.second.source.empty())er_image_unload(entry.second.source.c_str());assets.clear();leases.clear();failure_history.clear();peak_pixels=0;}
const trofy::OriginalImage* trofy_active_photo(const std::string& key){
    auto it=assets.find("photo:"+key);
    if(it==assets.end()||!it->second.refs||it->second.image.argb.empty()||!same_profile())return nullptr;
    return &it->second.image;
}
const trofy::OriginalImage* trofy_cached_photo(const std::string& key){
    auto it=assets.find("photo:"+key);
    if(it==assets.end()||it->second.image.argb.empty()||!same_profile())return nullptr;
    it->second.touched=++touch;
    return &it->second.image;
}
std::vector<std::string> trofy_take_ready_photos(){
    std::vector<std::string> out;
    out.swap(ready_photos);
    return out;
}
bool trofy_cover_color(const char* title,unsigned& rgb){
    auto found=assets.find(std::string("cover:")+title);
    if(found==assets.end())return false;
    if(!found->second.sampled)return sample_color(found->second,rgb);
    rgb=found->second.accent;return rgb!=0;
}
namespace {
bool sample_color(const Asset& asset,unsigned& rgb){
    // Bounded sampling of an already decoded image, no second decoder or file read.
    std::array<unsigned,12> weights{};std::array<unsigned long long,12> red{},green{},blue{};
    const auto& pixels=asset.image.argb;auto step=std::max<std::size_t>(1,pixels.size()/2048);
    for(std::size_t i=0;i<pixels.size();i+=step){auto v=pixels[i];unsigned r=(v>>16)&255,g=(v>>8)&255,b=v&255,high=std::max({r,g,b}),low=std::min({r,g,b});if((v>>24)<128||high<64||high-low<high/4)continue;
        float hue=high==r?float(int(g)-int(b))/(high-low):high==g?2+float(int(b)-int(r))/(high-low):4+float(int(r)-int(g))/(high-low);if(hue<0)hue+=6;unsigned bin=std::min(11u,static_cast<unsigned>(hue*2)),weight=high-low;weights[bin]+=weight;red[bin]+=r*weight;green[bin]+=g*weight;blue[bin]+=b*weight;}
    auto bin=std::max_element(weights.begin(),weights.end())-weights.begin();if(!weights[bin])return false;
    // Remove the neutral component: a pale cover must not become a white
    // navigation light. Preserve its hue at a restrained, fixed brightness.
    auto floor=std::min({red[bin],green[bin],blue[bin]});
    auto peak=std::max({red[bin],green[bin],blue[bin]})-floor;
    if(!peak)return false;
    rgb=(unsigned((red[bin]-floor)*160/peak)<<16)|(unsigned((green[bin]-floor)*160/peak)<<8)|unsigned((blue[bin]-floor)*160/peak);return true;
}
}
void trofy_install_artwork_api(JSContext* ctx,JSValueConst global){
    std::size_t capacity=0,before=0,after=0;
    if(hui_heap_capacity)hui_heap_capacity(&capacity,&before,&after);
    cache_budget=trofy_image_budget_for_heap(capacity);
    auto api=JS_NewObject(ctx);
    JS_SetPropertyStr(ctx,api,"blurBackdrop",JS_NewCFunction(ctx,blur_backdrop,"blurBackdrop",0));
    JS_SetPropertyStr(ctx,api,"blurAsset",JS_NewCFunction(ctx,blur_asset,"blurAsset",2));
    JS_SetPropertyStr(ctx,api,"clearBackdrop",JS_NewCFunction(ctx,clear_backdrop,"clearBackdrop",0));
    JS_SetPropertyStr(ctx,api,"retain",JS_NewCFunction(ctx,retain,"retain",2));
    JS_SetPropertyStr(ctx,api,"peek",JS_NewCFunction(ctx,peek,"peek",2));
    JS_SetPropertyStr(ctx,api,"hasCover",JS_NewCFunction(ctx,has_cover,"hasCover",1));
    JS_SetPropertyStr(ctx,api,"avatar",JS_NewCFunction(ctx,get_avatar,"avatar",0));
    JS_SetPropertyStr(ctx,api,"mediaPriority",JS_NewCFunction(ctx,media_priority,"mediaPriority",2));
    JS_SetPropertyStr(ctx,api,"warmCovers",JS_NewCFunction(ctx,warm_covers,"warmCovers",1));
    JS_SetPropertyStr(ctx,api,"prefetch",JS_NewCFunction(ctx,prefetch,"prefetch",2));
    JS_SetPropertyStr(ctx,api,"cancelPrefetch",JS_NewCFunction(ctx,cancel_prefetch,"cancelPrefetch",1));
    JS_SetPropertyStr(ctx,api,"release",JS_NewCFunction(ctx,release,"release",1));
    JS_SetPropertyStr(ctx,api,"poll",JS_NewCFunction(ctx,poll,"poll",0));
    JS_SetPropertyStr(ctx,api,"status",JS_NewCFunction(ctx,status,"status",0));
    JS_SetPropertyStr(ctx,api,"memory",JS_NewCFunction(ctx,memory_stats,"memory",0));
    JS_SetPropertyStr(ctx,api,"details",JS_NewCFunction(ctx,details,"details",0));
    JS_SetPropertyStr(ctx,api,"history",JS_NewCFunction(ctx,history,"history",0));
    JS_SetPropertyStr(ctx,api,"limitMiB",JS_NewUint32(ctx,cache_budget/(1024*1024)));
    JS_SetPropertyStr(ctx,api,"retry",JS_NewCFunction(ctx,retry,"retry",0));
    JS_SetPropertyStr(ctx,global,"__trofyArtwork",api);
    auto collection=JS_NewObject(ctx);
    JS_SetPropertyStr(ctx,collection,"request",JS_NewCFunction(ctx,request_page,"request",3));
    JS_SetPropertyStr(ctx,collection,"poll",JS_NewCFunction(ctx,poll_page,"poll",0));
    JS_SetPropertyStr(ctx,collection,"cancel",JS_NewCFunction(ctx,cancel_page,"cancel",3));
    JS_SetPropertyStr(ctx,collection,"indexAllMedia",JS_NewCFunction(ctx,index_all_media,"indexAllMedia",0));
    JS_SetPropertyStr(ctx,collection,"pollMediaIndex",JS_NewCFunction(ctx,poll_media_index,"pollMediaIndex",0));
    JS_SetPropertyStr(ctx,global,"__trofyCollection",collection);
}

#endif
