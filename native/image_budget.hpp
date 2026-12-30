#pragma once
#include <algorithm>
#include <cstddef>
#include <string_view>
namespace trofy {
enum class PixelPool { Covers, Gallery, Icons, Photo };
constexpr PixelPool pixel_pool(std::string_view kind) {
    return kind=="cover" ? PixelPool::Covers : kind=="mediaThumb" ? PixelPool::Gallery
        : kind=="photo" ? PixelPool::Photo : PixelPool::Icons;
}
constexpr std::size_t pool_bytes(PixelPool pool) {
    return (pool==PixelPool::Photo ? 64u : pool==PixelPool::Icons ? 48u : 96u)*1024*1024;
}
// Reserve registry entries for avatar, blurred backdrop and boot assets.
constexpr std::size_t pool_slots(PixelPool pool) {
    return pool==PixelPool::Gallery ? 64 : pool==PixelPool::Icons ? 28 : pool==PixelPool::Photo ? 1 : 160;
}
template<class Assets>
auto oldest_idle(Assets& assets, PixelPool pool, std::size_t frame) {
    auto oldest=assets.end();
    for(auto it=assets.begin();it!=assets.end();++it){
        const auto& a=it->second;
        if(pixel_pool(a.request.kind)!=pool || a.refs || a.loading || frame<a.retire)continue;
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
