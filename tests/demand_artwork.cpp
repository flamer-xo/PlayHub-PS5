// PC-only renderer and reader mocks. No console sockets or filesystem access.
#include "../native/demand_artwork.cpp"
#include <cassert>
#include "../native/media_counts.hpp"
namespace {unsigned unloaded=0,reads=0; std::size_t mock_arena_bytes=384u*1024*1024;}
extern "C" int sceUserServiceGetForegroundUser(int* user){*user=1;return 0;}
extern "C" void er_image_unload(const char*){unloaded++;}
extern "C" bool er_image_load_argb(const char*,const void*,int,int,bool){return true;}
extern "C" void hui_heap_capacity(std::size_t* size,std::size_t* before,std::size_t* after){
    if(size)*size=mock_arena_bytes;
    if(before)*before=mock_arena_bytes;
    if(after)*after=0;
}
namespace trofy {
bool cached_artwork(unsigned,const std::string&,const std::string&,OriginalImage&,std::size_t){return false;}
bool save_artwork(unsigned,const std::string&,const std::string&,const OriginalImage&){return true;}
std::string update_catalog(unsigned,const std::string& value){return value;}
std::vector<ArtReply> read_original_batch(unsigned,std::atomic<bool>&,int,const std::vector<ArtRequest>&,std::size_t){reads++;return {};}
std::string read_through_loader(unsigned,std::atomic<bool>&,int,const PageRequest&){reads++;return "{}";}
}
int main(){
    trofy::MediaCounts counts;
    assert(!counts.total&&!counts.photos&&!counts.videos);
    for(unsigned i=0;i<120;i++)counts.add(i%3==0);
    assert(counts.total==120&&counts.photos==80&&counts.videos==40);
    constexpr std::size_t mib=1024*1024;
    assert(trofy_card_blur(nullptr,1600,900).empty());
    std::vector<std::uint32_t> solid(1600*900,0xff123456u);
    auto blur=trofy_card_blur(solid.data(),1600,900);
    assert(blur.size()==200*112&&std::all_of(blur.begin(),blur.end(),[](auto pixel){return pixel==0xff123456u;}));
    assert(trofy_card_blur(solid.data(),8192,900).empty());

    static_assert(pool_bytes(PixelPool::Photo)==64*mib);
    static_assert(pool_bytes(PixelPool::Gallery)==96*mib);
    static_assert(pool_bytes(PixelPool::Icons)==48*mib);
    static_assert(pool_slots(PixelPool::Covers)==160);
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
    started=true;page_running=true;clicked.loading=false;
    prioritize_visible(clicked);
    assert(canceled);
    canceled=false;started=page_running=false;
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
    add("visible",32,1);add("cached",16,0);assets["cached"].retire=13;
    assert(!make_room(PixelPool::Icons,8*mib));
    trofy_artwork_tick();
    assert(assets.contains("cached")&&reads==0&&unloaded==0);
    assert(make_room(PixelPool::Photo,32*mib));
    frame=13;assert(make_room(PixelPool::Icons,8*mib));
    assert(assets.contains("visible")&&!assets.contains("cached")&&unloaded==1);
    add("old",8,0);add("recent",8,0);
    assert(make_room(PixelPool::Icons,8*mib));
    assert(!assets.contains("old")&&assets.contains("recent"));
    assert(!make_room(PixelPool::Icons,48*mib)&&assets.contains("visible"));
    Asset failed;failed.request={"mediaThumb","temporary"};failed.pending=false;failed.error="ART:ERROR:1";
    assets.emplace("failed",std::move(failed));
    Asset loading;loading.loading=true;loading.error="ART:INCOMPLETE";assets.emplace("loading",std::move(loading));
    assert(retry_failed()==1);
    assert(assets["failed"].pending&&assets["failed"].error.empty());
    assert(assets["loading"].loading&&!assets["loading"].error.empty());
    assert(!assets["visible"].pending); // Successful originals are not reread.
    trofy_release_artwork();assert(bytes()==0&&assets.empty());
    add("hero",32,1);
    add("cover:game",4,0);assets["cover:game"].request.kind="cover";
    auto& full=assets["photo:4k"];
    full.request={"photo","4k"};full.refs=1;full.pending=false;
    full.image.width=3840;full.image.height=2160;
    full.image.argb.assign(3840*2160,0xff557799u);
    auto card=full.image;
    trofy::fit_gallery_card(card);
    assert(card.width==640&&card.height==360&&card.argb.back()==0xff557799u);
    for(int i=0;i<128;i++){
        assert(make_room(PixelPool::Gallery,card.argb.size()*4));
        auto& a=assets["thumb"+std::to_string(i)];
        a.request.kind="mediaThumb";a.touched=++touch;a.image=card;a.pending=false;
        a.refs=i==0;
        if(i==63)assets["thumb1"].touched=++touch;
        if(i==64)assert(assets.contains("thumb1")&&!assets.contains("thumb2"));
    }
    assert(assets.contains("thumb0")&&assets.contains("thumb127"));
    assert(assets.contains("hero")&&assets.contains("cover:game")&&failure_history.empty());
    assert(trofy_active_photo("4k")->argb.size()==3840*2160);
    assert(make_room(PixelPool::Photo,32*mib));
    mock_arena_bytes=192u*mib;
    assert(!make_room(PixelPool::Photo,32*mib));
    full.refs=0;
    assert(make_room(PixelPool::Photo,32*mib)&&!assets.contains("photo:4k"));
    mock_arena_bytes=384u*mib;
    for(unsigned i=0;i<20;i++)record_failure("photo:"+std::to_string(i),"ART:ERROR:3");
    assert(failure_history.size()==12);
    assets.erase("thumb1");assert(failure_history.size()==12);
    trofy_release_artwork();assert(failure_history.empty()&&bytes()==0);
    add("background:peek",32,0);assets["background:peek"].request.kind="background";
    assert(peek_asset("background","peek")&&assets["background:peek"].retire==frame+3);
    assert(!make_room(PixelPool::Icons,32*mib));
    frame+=3;assert(make_room(PixelPool::Icons,32*mib)&&!assets.contains("background:peek"));
    trofy_release_artwork();
    for(unsigned i=0;i<pool_slots(PixelPool::Covers);i++){
        auto& cover=assets["cover:"+std::to_string(i)];
        cover.request.kind="cover";cover.touched=++touch;cover.refs=i==0;
    }
    assert(evict_cover_slot()&&cover_count()==159);
    assert(!assets.contains("cover:1")&&assets.contains("cover:0"));
    trofy_release_artwork();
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
    assert(trofy::original_transport_budget==96*mib);
    auto pending_asset=[](const char* kind,const char* key,unsigned refs,bool warm){Asset a;a.request={kind,key};a.refs=refs;a.warming=warm;assets.emplace(std::string(kind)+":"+key,std::move(a));};
    Asset unavailable;unavailable.pending=false;unavailable.error="ART:MEMORY_BUDGET";
    assert(recover_on_revisit(unavailable)&&unavailable.pending&&unavailable.error.empty());
    unavailable.pending=false;unavailable.error="ART:MEMORY_BUDGET";assert(recover_on_revisit(unavailable));
    unavailable.pending=false;unavailable.error="ART:MEMORY_BUDGET";assert(!recover_on_revisit(unavailable));
    unavailable.recovery_attempts=0;unavailable.error="ART:ERROR:2";assert(!recover_on_revisit(unavailable));
    unavailable.error="ART:ERROR:1";assert(!recover_on_revisit(unavailable));
    for(unsigned i=0;i<4;i++)pending_asset("mediaThumb",std::to_string(i).c_str(),1,false);
    pending_asset("cover","PPSA00001",0,true);
    next_batch=Clock::time_point{};page_pending=true;
    trofy_artwork_tick();assert(started&&!page_running&&page_pending&&requests.size()==3);
    for(const auto& r:requests)assert(r.kind=="mediaThumb");
    trofy_stop_artwork();trofy_release_artwork();
    // Visible cover/trophy batches scale to 6 concurrent workers.
    for(unsigned i=0;i<8;i++){
        std::string id="PPSA0000"+std::to_string(i);
        pending_asset("cover",id.c_str(),1,false);
    }
    next_batch=Clock::time_point{};
    trofy_artwork_tick();
    assert(started&&requests.size()==6);
    for(const auto& r:requests)assert(r.kind=="cover");
    trofy_stop_artwork();trofy_release_artwork();
    // Idle error-only negative-cache entries stay bounded at 64.
    for(unsigned i=0;i<90;i++){
        std::string key="bad_"+std::to_string(i);
        Asset a;a.request={"mediaThumb",key};a.pending=false;a.error="ART:KEYFRAME";a.touched=++touch;
        assets.emplace("mediaThumb:"+key,std::move(a));
    }
    trofy_artwork_tick();
    unsigned err_count=0;
    for(const auto& [id,a]:assets){(void)id;if(!a.error.empty())++err_count;}
    assert(err_count==64u&&!assets.contains("mediaThumb:bad_0")&&assets.contains("mediaThumb:bad_89"));
    trofy_release_artwork();
    // 192 MiB fallback arena scales Gallery/icon pools down while still fitting a full 4K photo cleanly.
    mock_arena_bytes=192u*mib;
    assert(active_budget().gallery_bytes==32u*mib&&active_budget().gallery_slots==32u);
    assert(active_budget().icons_bytes==20u*mib&&active_budget().photo_bytes>=3840u*2160u*4u);
    {
        trofy::OriginalImage small_card{640,360,std::vector<std::uint32_t>(640*360,0xff224466u),true};
        for(int i=0;i<48;i++){
            assert(make_room(PixelPool::Gallery,small_card.argb.size()*4));
            auto& t=assets["fb_thumb"+std::to_string(i)];
            t.request={"mediaThumb",std::to_string(i)};t.touched=++touch;t.image=small_card;t.pending=false;
        }
        unsigned gcount=0;
        for(const auto& [id,a]:assets){(void)id;if(a.request.kind=="mediaThumb")gcount++;}
        assert(gcount==32u);
        assert(make_room(PixelPool::Photo,3840u*2160u*4u));
        auto& p=assets["photo:fb4k"];
        p.request={"photo","fb4k"};p.refs=1;p.pending=false;
        p.image={3840,2160,std::vector<std::uint32_t>(3840*2160,0xff335577u),true};
        assert(trofy_active_photo("fb4k")->argb.size()==3840u*2160u);
    }
    trofy_release_artwork();
    mock_arena_bytes=384u*mib;
    puts("PASS: dedicated cover pool survives Gallery churn, batch-8 warming, LRU budget, retirement grace, idle reuse, 6-wide covers, bounded errors, 192 MiB 4K fallback and release");
}
