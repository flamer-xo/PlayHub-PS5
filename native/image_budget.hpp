#pragma once
#include <algorithm>
#include <array>
#include <cstddef>
#include <string_view>
namespace trofy {
constexpr std::size_t kBudgetMiB = 1024u * 1024u;
// Boot-safe native arena tiers tried largest-first (must match hui_heap_sizes in scripts/build-ps5.py).
constexpr std::array<std::size_t, 4> kArenaTiersMiB = {320u, 256u, 224u, 192u};
constexpr std::size_t kArenaReserveBytes = 96u * kBudgetMiB;
// A 3840x2160 ARGB buffer uses 31.64 MiB of the 32 MiB prefetch allowance.
constexpr std::size_t kFull4kPhotoBytes = 3840u * 2160u * 4u;

enum class PixelPool { Covers, Gallery, Icons, Photo };
constexpr PixelPool pixel_pool(std::string_view kind) {
    return kind=="cover" ? PixelPool::Covers : kind=="mediaThumb" ? PixelPool::Gallery
        : kind=="photo" ? PixelPool::Photo : PixelPool::Icons;
}
constexpr std::size_t pool_bytes(PixelPool pool) {
    return (pool==PixelPool::Photo ? 64u : pool==PixelPool::Icons ? 48u : 96u)*kBudgetMiB;
}
// Reserve registry entries for avatar, blurred backdrop and boot assets.
constexpr std::size_t pool_slots(PixelPool pool) {
    return pool==PixelPool::Gallery ? 64 : pool==PixelPool::Icons ? 28 : pool==PixelPool::Photo ? 1 : 160;
}
struct ArenaBudget {
    std::size_t arena_bytes;
    std::size_t covers_bytes;
    std::size_t gallery_bytes;
    std::size_t icons_bytes;
    std::size_t photo_bytes;
    std::size_t covers_slots;
    std::size_t gallery_slots;
    std::size_t icons_slots;
    std::size_t photo_slots = 1u;
    constexpr std::size_t cache_bytes() const { return covers_bytes + gallery_bytes + icons_bytes; }
    constexpr std::size_t total_bytes() const { return cache_bytes() + photo_bytes; }
    constexpr std::size_t bytes_for(PixelPool pool) const {
        return pool==PixelPool::Covers ? covers_bytes
             : pool==PixelPool::Gallery ? gallery_bytes
             : pool==PixelPool::Photo ? photo_bytes
             : icons_bytes;
    }
    constexpr std::size_t slots_for(PixelPool pool) const {
        return pool==PixelPool::Covers ? covers_slots
             : pool==PixelPool::Gallery ? gallery_slots
             : pool==PixelPool::Photo ? photo_slots
             : icons_slots;
    }
};
// Scale pool caps to the actually mapped arena while preserving >=60 MiB for QuickJS/runtime
// and >=36 MiB dedicated headroom for the active 4K photo, plus 32 MiB per speculative neighbor.
constexpr ArenaBudget pool_budget_for_arena(std::size_t arena_bytes) {
    if (arena_bytes >= 384u * kBudgetMiB) {
        return {arena_bytes, 80u * kBudgetMiB, 96u * kBudgetMiB, 48u * kBudgetMiB, 100u * kBudgetMiB, 160u, 64u, 26u, 3u};
    }
    if (arena_bytes >= 320u * kBudgetMiB) {
        return {arena_bytes, 64u * kBudgetMiB, 60u * kBudgetMiB, 36u * kBudgetMiB, 100u * kBudgetMiB, 160u, 64u, 26u, 3u};
    }
    if (arena_bytes >= 256u * kBudgetMiB) {
        return {arena_bytes, 56u * kBudgetMiB, 44u * kBudgetMiB, 28u * kBudgetMiB, 68u * kBudgetMiB, 128u, 48u, 24u, 2u};
    }
    if (arena_bytes >= 224u * kBudgetMiB) {
        return {arena_bytes, 56u * kBudgetMiB, 40u * kBudgetMiB, 28u * kBudgetMiB, 36u * kBudgetMiB, 112u, 40u, 20u};
    }
    // 192 MiB fallback (and conservative cap when arena capacity is 0/unknown).
    return {arena_bytes, 44u * kBudgetMiB, 32u * kBudgetMiB, 20u * kBudgetMiB, 36u * kBudgetMiB, 88u, 32u, 16u};
}
// Mirrors the tiered reservation logic in app_heap.c for host unit tests.
template<class MapFn>
inline std::size_t select_arena_bytes(std::size_t available, bool known, std::size_t reserve, MapFn&& try_map) {
    for (std::size_t i = 0; i < kArenaTiersMiB.size(); ++i) {
        const std::size_t size = kArenaTiersMiB[i] * kBudgetMiB;
        const bool last = (i + 1 == kArenaTiersMiB.size());
        if (known && !last && size + reserve > available) continue;
        if (try_map(size)) return size;
    }
    return 0;
}
template<class Assets>
auto oldest_idle(Assets& assets, PixelPool pool, std::size_t frame) {
    auto oldest=assets.end();
    for(auto it=assets.begin();it!=assets.end();++it){
        const auto& a=it->second;
        if(pixel_pool(a.request.kind)!=pool || a.refs || a.loading || a.image.argb.empty() || frame<a.retire)continue;
        if(oldest==assets.end()||a.touched<oldest->second.touched)oldest=it;
    }
    return oldest;
}
}

namespace trofy {
// Normalize legacy cache hits, still images and video keyframes identically.
// Center crop to the card aspect ratio and average source pixels on reduction.
template<class Image> void fit_gallery_card(Image& image){
    constexpr unsigned w=640,h=360;
    const unsigned sw=image.width,sh=image.height;
    if(!sw||!sh||(sw==w&&sh==h))return;
    const unsigned cw=std::max(1u,std::min(sw,sh*16/9));
    const unsigned ch=std::max(1u,std::min(sh,sw*9/16));
    decltype(image.argb) card(w*h);
    for(unsigned y=0;y<h;y++){
        const unsigned top=(sh-ch)/2+y*ch/h;
        const unsigned bottom=std::max(top+1,(sh-ch)/2+(y+1)*ch/h);
        for(unsigned x=0;x<w;x++){
            const unsigned left=(sw-cw)/2+x*cw/w;
            const unsigned right=std::max(left+1,(sw-cw)/2+(x+1)*cw/w);
            unsigned r=0,g=0,b=0,a=0;
            for(unsigned j=top;j<bottom;j++)for(unsigned i=left;i<right;i++){
                auto p=image.argb[j*sw+i];
                a+=p>>24;r+=(p>>16)&255;g+=(p>>8)&255;b+=p&255;
            }
            unsigned n=(bottom-top)*(right-left);
            card[y*w+x]=(a/n<<24)|(r/n<<16)|(g/n<<8)|(b/n);
        }
    }
    image.width=w;image.height=h;image.argb.swap(card);
}
}
