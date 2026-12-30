// PC-only renderer and reader mocks. No console sockets or filesystem access.
#include "../native/demand_artwork.cpp"
#include <cassert>
namespace {unsigned unloaded=0,reads=0;}
extern "C" int sceUserServiceGetForegroundUser(int* user){*user=1;return 0;}
extern "C" void er_image_unload(const char*){unloaded++;}
extern "C" bool er_image_load_argb(const char*,const void*,int,int,bool){return true;}
namespace trofy {
bool cached_artwork(unsigned,const std::string&,const std::string&,OriginalImage&,std::size_t){return false;}
bool save_artwork(unsigned,const std::string&,const std::string&,const OriginalImage&){return true;}
std::string update_catalog(unsigned,const std::string& value){return value;}
std::vector<ArtReply> read_original_batch(unsigned,std::atomic<bool>&,int,const std::vector<ArtRequest>&,std::size_t){reads++;return {};}
std::string read_through_loader(unsigned,std::atomic<bool>&,int,const PageRequest&){reads++;return "{}";}
}
int main(){
    cache_budget=96*1024*1024; // Re-run all previous pressure regressions at their original cap.
    assert(trofy_card_blur(nullptr,1600,900).empty());
    std::vector<std::uint32_t> solid(1600*900,0xff123456u);
    auto blur=trofy_card_blur(solid.data(),1600,900);
    assert(blur.size()==200*112&&std::all_of(blur.begin(),blur.end(),[](auto pixel){return pixel==0xff123456u;}));
    assert(trofy_card_blur(solid.data(),8192,900).empty());

    assert(reservation({{"background","a"},{"cover","a"}})==12*1024*1024);
    assert(reservation({{"photo","a"}})==32*1024*1024);
    assets["photo:a"].large_reservation=true;
    assert(reservation({{"photo","a"}})==64*1024*1024);
    assets.clear();
    const std::string name="photo/_QkVidEdt/ASTRO BOT (PS5), L'été: 空 - 01.02_";
    const auto key=name+std::string(240-name.size()-4,'b')+".jpg";
    for(auto kind:{"mediaThumb","photo"}){
        assert(valid(kind,key)&&!valid(kind,"x"+key)&&!valid(kind,key+"a"));
        assert(!valid(kind,"photo/_QkVidEdt/../bad.jpg"));
    }
    Asset clicked;clicked.request={"photo",key};
    requests={{"mediaThumb",key}};started=true;batch_is_warming=false;
    prioritize_visible(clicked);
    assert(canceled);
    canceled=false;clicked.loading=true;requests={clicked.request};
    prioritize_visible(clicked);
    assert(!canceled);
    requests.clear();started=false;
    assert(reservation({{"mediaThumb","a"},{"mediaThumb","b"},{"mediaThumb","c"},{"mediaThumb","d"}})==32*1024*1024);
    auto add=[](const char* key,unsigned mib,unsigned refs){
        Asset asset;asset.source=key;asset.pending=false;asset.refs=refs;asset.touched=++touch;
        asset.image.argb.resize(mib*1024*1024/4);assets.emplace(key,std::move(asset));
    };
    trofy_set_artwork_profile(1);
    for(unsigned i=0;i<1000;++i)trofy_artwork_tick();
    assert(!started&&reads==0);
    trofy::avatar_profile=1;
    trofy::startup_avatar={1,1,{0xffffffff},true};
    trofy::avatar_change=2;trofy_artwork_tick();
    assert(!started&&reads==0&&!avatar_source.empty());
    trofy::avatar_change=-1;trofy_artwork_tick();
    assert(!started&&reads==0&&avatar_source.empty()&&unloaded==1);
    unloaded=0;
    configured=true;profile=1;frame=10;
    add("visible",32,1);add("cached",64,0);assets["cached"].retire=13;
    assert(bytes()==cache_budget);
    assert(!evict(8*1024*1024)); // GPU/display retirement grace is respected.
    assert(assets.contains("visible")&&assets.contains("cached")&&unloaded==0);
    trofy_artwork_tick(); // Idle service must not purge the cached original.
    assert(assets.contains("cached")&&reads==0&&unloaded==0);
    Asset waiting;waiting.request={"photo","synthetic"};waiting.refs=1;
    assets.emplace("waiting",std::move(waiting));
    trofy_artwork_tick(); // A pending photo waits for the last retirement frame.
    assert(!started&&reads==0&&assets.contains("cached"));assets.erase("waiting");
    frame=13;assert(evict(8*1024*1024));
    assert(assets.contains("visible")&&!assets.contains("cached")&&unloaded==1);
    add("old",28,0);add("recent",28,0);assets["old"].touched=1;
    assert(evict(12*1024*1024));assert(!assets.contains("old")&&assets.contains("recent"));
    assert(bytes()+12*1024*1024<=cache_budget);
    // Current visible memory cannot be evicted to satisfy an oversized request.
    assert(!evict(cache_budget));assert(assets.contains("visible"));
    Asset failed;failed.request={"mediaThumb","temporary"};failed.pending=false;failed.error="ART:ERROR:1";
    assets.emplace("failed",std::move(failed));
    Asset loading;loading.loading=true;loading.error="ART:INCOMPLETE";assets.emplace("loading",std::move(loading));
    assert(retry_failed()==1);
    assert(assets["failed"].pending&&assets["failed"].error.empty());
    assert(assets["loading"].loading&&!assets["loading"].error.empty());
    assert(!assets["visible"].pending); // Successful originals are not reread.
    trofy_release_artwork();assert(bytes()==0&&assets.empty());
    // Keep a 4K home hero alive while a 4K photo opens, with three HD
    // thumbnails and game covers still cached. No reread or downsampling.
    add("hero",32,1);add("thumb1",8,0);add("thumb2",8,0);add("thumb3",8,0);
    add("covers",4,0);
    assert(evict(32*1024*1024));assert(assets.contains("hero"));
    add("full-photo",32,1);assert(bytes()==92*1024*1024);
    assert(assets.contains("thumb1")&&assets.contains("hero"));
    for(unsigned i=0;i<20;i++)record_failure("photo:"+std::to_string(i),"ART:ERROR:3");
    assert(failure_history.size()==12);
    assets.erase("thumb1");assert(failure_history.size()==12);
    trofy_release_artwork();assert(failure_history.empty()&&bytes()==0);
    add("cover-kept",16,0);assets["cover-kept"].request.kind="cover";assets["cover-kept"].touched=1;
    add("badge-kept",8,0);assets["badge-kept"].request.kind="trophy";
    add("wall-retired",32,0);assets["wall-retired"].request.kind="background";
    add("current-wall",32,1);assets["current-wall"].request.kind="background";
    assert(evict(24*1024*1024));assert(assets.contains("cover-kept")&&assets.contains("badge-kept")&&!assets.contains("wall-retired"));
    assert(bytes()+24*1024*1024<=cache_budget);
    trofy_release_artwork();
    add("pinned",80,1);add("cover-previously-seen",8,0);assets["cover-previously-seen"].request.kind="cover";
    auto before_unloaded=unloaded;
    assert(!evict(32*1024*1024));
    assert(assets.contains("cover-previously-seen")&&unloaded==before_unloaded);
    trofy_release_artwork();
    add("cover:peek",64,0);assets["cover:peek"].request.kind="cover";
    assert(peek_asset("cover","peek")&&assets["cover:peek"].retire==frame+3);
    assert(!evict(40*1024*1024));assert(assets.contains("cover:peek"));
    frame+=3;assert(!evict(40*1024*1024));assert(assets.contains("cover:peek"));
    trofy_release_artwork();
    add("background:peek",64,0);assets["background:peek"].request.kind="background";
    assert(peek_asset("background","peek")&&assets["background:peek"].retire==frame+3);
    assert(!evict(40*1024*1024));assert(assets.contains("background:peek"));
    frame+=3;assert(evict(40*1024*1024));assert(!assets.contains("background:peek"));
    trofy_release_artwork();
    // Realistic revisits: the root hero and three previews remain visible;
    // two visited HD wallpapers survive along with covers. Speculation cannot
    // evict any of these to reserve space for another unseen cover.
    add("home",32,1);add("home-previews",24,1);add("covers",16,0);
    assets["covers"].request.kind="cover";
    add("wall-a",8,0);assets["wall-a"].request.kind="background";
    add("wall-b",8,0);assets["wall-b"].request.kind="background";
    add("badges",8,0);assets["badges"].request.kind="trophy";
    Asset speculative;speculative.request={"cover","PPSA99999"};speculative.warming=true;
    assets.emplace("cover:PPSA99999",std::move(speculative));
    before_unloaded=unloaded;auto before_reads=reads;
    next_batch=Clock::time_point{};trofy_artwork_tick();
    assert(!started&&reads==before_reads&&unloaded==before_unloaded);
    assert(assets.contains("wall-a")&&assets.contains("wall-b")&&assets.contains("home-previews"));
    assert(!assets["cover:PPSA99999"].warming);
    trofy_release_artwork();
    // Slot pressure in the non-cover pool MUST NOT evict cached game covers.
    add("cover:PPSA00010",1,0);assets["cover:PPSA00010"].request.kind="cover";
    add("cover:PPSA00011",1,0);assets["cover:PPSA00011"].request.kind="cover";
    for(unsigned i=0;i<other_slot_limit;i++){Asset small;small.request={"mediaThumb","g-"+std::to_string(i)};small.pending=false;assets.emplace("mediaThumb:g-"+std::to_string(i),std::move(small));}
    assert(other_count()==other_slot_limit&&cover_count()==2);
    assert(evict(0)); // Evicts non-cover thumbnails, preserves ALL game covers!
    assert(assets.contains("cover:PPSA00010")&&assets.contains("cover:PPSA00011")&&other_count()<other_slot_limit);
    trofy_release_artwork();
    // Cover pool cap (160) is enforced cleanly without unbounded growth.
    for(unsigned i=0;i<cover_pool_limit-1;i++){Asset small;small.request={"cover","PPSA"+std::to_string(10000+i)};small.pending=false;assets.emplace("cover:PPSA"+std::to_string(10000+i),std::move(small));}
    Asset at_slot_limit;at_slot_limit.request={"cover","PPSA99998"};at_slot_limit.warming=true;
    assets.emplace("cover:PPSA99998",std::move(at_slot_limit));
    before_unloaded=unloaded;before_reads=reads;next_batch=Clock::time_point{};
    trofy_artwork_tick();assert(!started&&reads==before_reads&&unloaded==before_unloaded&&cover_count()==cover_pool_limit);
    assert(!assets["cover:PPSA99998"].warming);trofy_release_artwork();
    // Pale tinted artwork cannot drive a near-white light; monochrome artwork
    // has no hue and leaves the native blue fallback in place.
    add("cover:PPSA00001",1,0);
    auto& colors=assets["cover:PPSA00001"].image.argb;
    std::fill(colors.begin(),colors.end(),0xffb4d2ffu);unsigned rgb=0;
    assert(trofy_cover_color("PPSA00001",rgb));
    assert((rgb&255)==160&&((rgb>>16)&255)==0);
    std::fill(colors.begin(),colors.end(),0xffffffffu);
    assert(!trofy_cover_color("PPSA00001",rgb));
    trofy_release_artwork();
    // Published covers reuse the sampled color even when queried repeatedly.
    auto& published=assets["cover:PPSA00002"];
    published.request={"cover","PPSA00002"};
    published.image.argb.assign(128,0xff0088ff);
    published.sampled=sample_color(published,published.accent);
    published.image.argb.assign(128,0xffffffff);
    assert(trofy_cover_color("PPSA00002",rgb)&&rgb==published.accent&&rgb!=0);
    published.visited=true;
    for(int i=0;i<500;i++)library.push_back("PPSA"+std::to_string(i+10000));
    gallery=true;fill_library();assert(library.size()==500);
    gallery=false;fill_library();
    assert(library.size()==492&&assets.size()==9&&assets.contains("cover:PPSA00002"));
    library.clear();trofy_release_artwork();
    // New normal budget: root hero/previews, all library covers, two 4K
    // wallpapers and a 4K viewer fit together, preserving return-path images.
    assert(trofy_image_budget_for_heap(512*1024*1024)==256*1024*1024);
    assert(trofy_image_budget_for_heap(320*1024*1024)==192*1024*1024);
    assert(trofy_image_budget_for_heap(256*1024*1024)==128*1024*1024);
    assert(trofy_image_budget_for_heap(192*1024*1024)==96*1024*1024);
    assert(trofy::original_transport_budget==96*1024*1024);
    cache_budget=192*1024*1024;
    add("root-hero",32,1);add("root-previews",24,1);add("library-covers",36,1);assets["library-covers"].request.kind="cover";
    add("current-wall",32,1);add("previous-wall",32,0);assets["previous-wall"].request.kind="background";
    assert(evict(32*1024*1024));
    assert(assets.contains("library-covers")&&assets.contains("previous-wall"));
    add("opened-photo",32,1);assets["opened-photo"].request.kind="photo";assert(bytes()==188*1024*1024);
    assert(evict(8*1024*1024));assert(!assets.contains("previous-wall")&&assets.contains("library-covers"));
    assert(bytes()+8*1024*1024<=cache_budget);
    assert(!evict(cache_budget));trofy_release_artwork();cache_budget=96*1024*1024;
    // Four visible thumbnails share one batch; warming covers wait behind
    // real content. Interleave pending metadata instead of starving images.
    auto pending_asset=[](const char* kind,const char* key,unsigned refs,bool warm){Asset a;a.request={kind,key};a.refs=refs;a.warming=warm;assets.emplace(std::string(kind)+":"+key,std::move(a));};
    // Match the console report: 95 MiB occupied, including hidden library
    // covers. Referenced pixels cannot be evicted; release + retirement makes
    // room for the original 4K wallpaper without increasing the 96 MiB cap.
    add("home-and-previews",56,1);add("hidden-library",39,1);assets["hidden-library"].request.kind="mediaThumb";
    assert(!evict(32*1024*1024));
    assets["hidden-library"].refs=0;assets["hidden-library"].retire=frame+3;
    assert(!evict(32*1024*1024));frame+=3;
    assert(evict(32*1024*1024)&&assets.contains("home-and-previews")&&!assets.contains("hidden-library"));
    assert(bytes()+32*1024*1024<=cache_budget);trofy_release_artwork();
    add("photo-a",32,0);assets["photo-a"].request.kind="background";
    add("photo-b",32,0);assets["photo-b"].request.kind="background";
    add("gallery-preview",20,0);assets["gallery-preview"].request.kind="mediaThumb";
    assert(evict(32*1024*1024));
    assert(assets.contains("photo-a")&&assets.contains("photo-b")&&!assets.contains("gallery-preview"));
    trofy_release_artwork();
    Asset unavailable;unavailable.pending=false;unavailable.error="ART:MEMORY_BUDGET";
    assert(recover_on_revisit(unavailable)&&unavailable.pending&&unavailable.error.empty());
    unavailable.pending=false;unavailable.error="ART:MEMORY_BUDGET";assert(recover_on_revisit(unavailable));
    unavailable.pending=false;unavailable.error="ART:MEMORY_BUDGET";assert(!recover_on_revisit(unavailable));
    unavailable.recovery_attempts=0;unavailable.error="ART:ERROR:2";assert(!recover_on_revisit(unavailable));
    unavailable.error="ART:ERROR:1";assert(!recover_on_revisit(unavailable));
    add("pinned",86,1);pending_asset("background","single",1,false);pending_asset("trophy","deferred",1,false);
    assets["background:single"].loading=assets["trophy:deferred"].loading=true;
    std::vector<trofy::ArtRequest> pressured{{"background","single"},{"trophy","deferred"}};
    assert(reserve_requests(pressured)&&pressured.size()==1&&pressured[0].kind=="background");
    assert(!assets["trophy:deferred"].loading&&assets["trophy:deferred"].pending);
    trofy_release_artwork();
    for(unsigned i=0;i<4;i++)pending_asset("mediaThumb",std::to_string(i).c_str(),1,false);
    pending_asset("cover","PPSA00001",0,true);
    next_batch=Clock::time_point{};last_job_was_page=true;page_pending=true;
    trofy_artwork_tick();assert(started&&!page_running&&page_pending&&requests.size()==4);
    for(const auto& r:requests)assert(r.kind=="mediaThumb");
    trofy_stop_artwork();trofy_release_artwork();
    puts("PASS: dedicated cover pool survives Gallery churn, batch-8 warming, LRU budget, retirement grace, idle reuse and release");
}
