// GPL-3.0-or-later. stb_image retains its own public-domain/MIT license.
#include "artwork.hpp"
#include <algorithm>
#include <cstddef>
#include <cstdlib>
#include <cstring>
#include <limits>
namespace {
// A temporary reader invokes the decoder serially on demand. Bound even a
// malformed PNG's inflation allocations, not just its declared dimensions.
struct alignas(std::max_align_t) Allocation {std::size_t bytes;};
thread_local std::size_t decode_bytes=0;
thread_local std::size_t decode_limit=12*1024*1024;
void* image_allocate(std::size_t n){
    if(n>decode_limit||decode_bytes>decode_limit-n)return nullptr;
    auto p=static_cast<Allocation*>(std::malloc(sizeof(Allocation)+n));
    if(!p)return nullptr;p->bytes=n;decode_bytes+=n;return p+1;
}
void image_free(void* p){if(!p)return;auto h=static_cast<Allocation*>(p)-1;decode_bytes-=h->bytes;std::free(h);}
void* image_resize(void* p,std::size_t n){
    if(!p)return image_allocate(n);auto h=static_cast<Allocation*>(p)-1;auto old=h->bytes;
    if(n>decode_limit||decode_bytes-old>decode_limit-n)return nullptr;
    auto next=static_cast<Allocation*>(std::realloc(h,sizeof(Allocation)+n));
    if(!next)return nullptr;decode_bytes=decode_bytes-old+n;next->bytes=n;return next+1;
}
}
#define STBI_MALLOC(n) image_allocate(n)
#define STBI_REALLOC(p,n) image_resize(p,n)
#define STBI_FREE(p) image_free(p)
#define STBI_ONLY_PNG
#define STBI_ONLY_JPEG
#define STBI_NO_STDIO
#define STBI_NO_HDR
#define STBI_NO_LINEAR
#define STBI_MAX_DIMENSIONS 8192
#define STB_IMAGE_IMPLEMENTATION
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wunused-function"
#include "stb_image.h"
#pragma clang diagnostic pop
namespace trofy {
namespace {
constexpr char alphabet[]="ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
int digit(char c){const char* p=std::strchr(alphabet,c);return c&&p?static_cast<int>(p-alphabet):-1;}
std::string encode(const std::vector<unsigned char>& bytes){
    std::string out;out.reserve(((bytes.size()+2)/3)*4);
    for(std::size_t i=0;i<bytes.size();i+=3){
        unsigned n=unsigned(bytes[i])<<16;bool b=i+1<bytes.size(),c=i+2<bytes.size();
        if(b)n|=unsigned(bytes[i+1])<<8;if(c)n|=bytes[i+2];
        out+=alphabet[n>>18];out+=alphabet[(n>>12)&63];out+=b?alphabet[(n>>6)&63]:'=';out+=c?alphabet[n&63]:'=';
    }return out;
}
}
bool png_thumbnail(const std::vector<unsigned char>& png,std::string& output,unsigned side){
    decode_limit=12*1024*1024;
    output.clear();constexpr unsigned char signature[]={137,80,78,71,13,10,26,10};
    if((side!=thumbnail_side&&side!=trophy_thumbnail_side&&side!=hero_thumbnail_side)||png.size()<33||png.size()>artwork_source_limit||std::memcmp(png.data(),signature,8))return false;
    int w=0,h=0,c=0;
    if(!stbi_info_from_memory(png.data(),static_cast<int>(png.size()),&w,&h,&c)||w<1||h<1||w>1024||h>1024)return false;
    auto source=stbi_load_from_memory(png.data(),static_cast<int>(png.size()),&w,&h,&c,4);
    if(!source)return false;
    std::vector<unsigned char> rgb(side*side*2);
    unsigned fit_w=side,fit_h=side;
    if(w>h)fit_h=std::max(1u,side*unsigned(h)/unsigned(w));
    else fit_w=std::max(1u,side*unsigned(w)/unsigned(h));
    unsigned left=(side-fit_w)/2,top=(side-fit_h)/2;
    for(unsigned y=0;y<side;y++)for(unsigned x=0;x<side;x++){
        unsigned r=41,g=58,b=80;
        if(x>=left&&x<left+fit_w&&y>=top&&y<top+fit_h){
            // Integrate the complete source footprint. Nearest-neighbour
            // discarded thin strokes/detail even at the same UI dimensions.
            // Integer overlap weights also handle non-integer aspect ratios.
            unsigned x0=(x-left)*unsigned(w),x1=x0+unsigned(w);
            unsigned y0=(y-top)*unsigned(h),y1=y0+unsigned(h);
            std::uint64_t rr=0,gg=0,bb=0;
            for(unsigned sy=y0/fit_h;sy<(y1+fit_h-1)/fit_h;sy++){
                unsigned wy=std::min(y1,(sy+1)*fit_h)-std::max(y0,sy*fit_h);
                for(unsigned sx=x0/fit_w;sx<(x1+fit_w-1)/fit_w;sx++){
                    unsigned wx=std::min(x1,(sx+1)*fit_w)-std::max(x0,sx*fit_w);
                    auto p=source+(std::size_t(sy)*w+sx)*4;unsigned a=p[3];
                    auto weight=std::uint64_t(wx)*wy;
                    // Premultiply alpha before filtering to avoid coloured
                    // fringes from transparent PNG pixels around the badge.
                    rr+=(p[0]*a+r*(255-a))*weight;
                    gg+=(p[1]*a+g*(255-a))*weight;
                    bb+=(p[2]*a+b*(255-a))*weight;
                }
            }
            auto divisor=std::uint64_t(w)*h*255;
            r=static_cast<unsigned>((rr+divisor/2)/divisor);
            g=static_cast<unsigned>((gg+divisor/2)/divisor);
            b=static_cast<unsigned>((bb+divisor/2)/divisor);
        }
        auto v=static_cast<std::uint16_t>((((r*31+127)/255)<<11)|(((g*63+127)/255)<<5)|((b*31+127)/255));
        auto i=(y*side+x)*2;rgb[i]=v&255;rgb[i+1]=v>>8;
    }
    stbi_image_free(source);output=encode(rgb);return true;
}
bool unpack_thumbnail(const std::string& encoded,std::vector<std::uint16_t>& pixels,unsigned side){
    pixels.clear();if((side!=thumbnail_side&&side!=trophy_thumbnail_side&&side!=hero_thumbnail_side)||encoded.size()!=thumbnail_text_size(side))return false;
    auto byte_count=side*side*2;
    std::vector<unsigned char> raw;raw.reserve(byte_count);
    for(std::size_t i=0;i<encoded.size();i+=4){
        int a=digit(encoded[i]),b=digit(encoded[i+1]);bool last=i+4==encoded.size();
        int c=encoded[i+2]=='='?-2:digit(encoded[i+2]),d=encoded[i+3]=='='?-2:digit(encoded[i+3]);
        if(a<0||b<0||c==-1||d==-1||(!last&&(c<0||d<0))||c==-2||(d==-2&&(!last||(c&3))))return false;
        unsigned n=(unsigned(a)<<18)|(unsigned(b)<<12)|(unsigned(c)<<6)|(d>=0?unsigned(d):0);
        raw.push_back(n>>16);raw.push_back((n>>8)&255);if(d>=0)raw.push_back(n&255);
    }
    if(raw.size()!=byte_count)return false;
    pixels.resize(byte_count/2);
    for(std::size_t i=0;i<pixels.size();i++)pixels[i]=std::uint16_t(raw[i*2])|(std::uint16_t(raw[i*2+1])<<8);
    return true;
}
bool original_raster(const std::vector<unsigned char>& png,OriginalImage& result,std::size_t max_pixels,std::size_t* required_pixels){
    result={};constexpr unsigned char signature[]={137,80,78,71,13,10,26,10};
    if(required_pixels)*required_pixels=0;
    bool jpeg=png.size()>=3&&png[0]==255&&png[1]==216&&png[2]==255;
    if(png.size()<33||png.size()>capture_source_limit||(!jpeg&&std::memcmp(png.data(),signature,8)))return false;
    int w=0,h=0,c=0;
    if(!stbi_info_from_memory(png.data(),static_cast<int>(png.size()),&w,&h,&c)||w<1||h<1
       ||w>8192||h>8192||std::size_t(w)*h>photo_pixel_limit)return false;
    if(required_pixels)*required_pixels=std::size_t(w)*h;
    if(std::size_t(w)*h>max_pixels)return false;
    // Serial, isolated asset decoder: preserve the native dimensions and
    // RGBA channels. Refuse an over-budget source instead of shrinking it.
    // stb holds compressed IDAT and the inflated scanlines concurrently.
    decode_limit=(png.size()>original_source_limit||std::size_t(w)*h>original_image_pixels?144u:80u)*1024*1024;
    auto source=stbi_load_from_memory(png.data(),static_cast<int>(png.size()),&w,&h,&c,4);
    decode_limit=12*1024*1024;
    if(!source)return false;
    result.argb.resize(std::size_t(w)*h);
    for(std::size_t i=0;i<result.argb.size();i++){
        auto p=source+i*4;unsigned a=p[3];
        if(a==255){
            result.argb[i]=0xff000000u|(unsigned(p[0])<<16)|(unsigned(p[1])<<8)|p[2];
            continue;
        }
        result.argb[i]=(a<<24)|(((p[0]*a+127)/255)<<16)|(((p[1]*a+127)/255)<<8)|((p[2]*a+127)/255);
    }
    stbi_image_free(source);result.width=w;result.height=h;return true;
}
bool custom_raster(const std::vector<unsigned char>& raw,OriginalImage& result,unsigned max_w,unsigned max_h,std::size_t max_pixels,std::size_t* required_pixels){
    result={};constexpr unsigned char signature[]={137,80,78,71,13,10,26,10};
    if(required_pixels)*required_pixels=0;
    if(!max_w||!max_h)return false;
    bool jpeg=raw.size()>=3&&raw[0]==255&&raw[1]==216&&raw[2]==255;
    if(raw.size()<33||raw.size()>4*1024*1024||(!jpeg&&std::memcmp(raw.data(),signature,8)))return false;
    int w=0,h=0,c=0;
    if(!stbi_info_from_memory(raw.data(),static_cast<int>(raw.size()),&w,&h,&c)||w<1||h<1||w>4096||h>4096)return false;
    unsigned dst_w=static_cast<unsigned>(w),dst_h=static_cast<unsigned>(h);
    if(dst_w>max_w){dst_h=std::max(1u,static_cast<unsigned>((std::uint64_t(dst_h)*max_w+dst_w/2)/dst_w));dst_w=max_w;}
    if(dst_h>max_h){dst_w=std::max(1u,static_cast<unsigned>((std::uint64_t(dst_w)*max_h+dst_h/2)/dst_h));dst_h=max_h;}
    const std::size_t out_pixels=std::size_t(dst_w)*dst_h;
    if(required_pixels)*required_pixels=out_pixels;
    if(out_pixels>max_pixels)return false;
    decode_limit=80*1024*1024;
    auto source=stbi_load_from_memory(raw.data(),static_cast<int>(raw.size()),&w,&h,&c,4);
    decode_limit=12*1024*1024;
    if(!source)return false;
    result.argb.resize(out_pixels);
    bool opaque=true;
    if(dst_w==static_cast<unsigned>(w)&&dst_h==static_cast<unsigned>(h)){
        for(std::size_t i=0;i<out_pixels;i++){
            auto p=source+i*4;unsigned a=p[3];if(a<255)opaque=false;
            result.argb[i]=(a<<24)|(((p[0]*a+127)/255)<<16)|(((p[1]*a+127)/255)<<8)|((p[2]*a+127)/255);
        }
    }else{
        const unsigned sw=static_cast<unsigned>(w),sh=static_cast<unsigned>(h);
        for(unsigned y=0;y<dst_h;y++){
            unsigned sy0=static_cast<unsigned>(std::uint64_t(y)*sh/dst_h);
            unsigned sy1=std::max(sy0+1u,static_cast<unsigned>((std::uint64_t(y+1)*sh+dst_h-1)/dst_h));
            if(sy1>sh)sy1=sh;
            for(unsigned x=0;x<dst_w;x++){
                unsigned sx0=static_cast<unsigned>(std::uint64_t(x)*sw/dst_w);
                unsigned sx1=std::max(sx0+1u,static_cast<unsigned>((std::uint64_t(x+1)*sw+dst_w-1)/dst_w));
                if(sx1>sw)sx1=sw;
                std::uint64_t aa=0,rr=0,gg=0,bb=0,cnt=0;
                for(unsigned sy=sy0;sy<sy1;sy++){
                    for(unsigned sx=sx0;sx<sx1;sx++){
                        auto p=source+(std::size_t(sy)*sw+sx)*4;unsigned a=p[3];
                        aa+=a;rr+=p[0]*a;gg+=p[1]*a;bb+=p[2]*a;cnt++;
                    }
                }
                const unsigned a=static_cast<unsigned>((aa+cnt/2)/cnt);
                if(a<255)opaque=false;
                const std::uint64_t denom=cnt*255ULL;
                result.argb[std::size_t(y)*dst_w+x]=(a<<24)
                    |(static_cast<unsigned>((rr+denom/2)/denom)<<16)
                    |(static_cast<unsigned>((gg+denom/2)/denom)<<8)
                    |static_cast<unsigned>((bb+denom/2)/denom);
            }
        }
    }
    stbi_image_free(source);
    result.width=dst_w;result.height=dst_h;result.opaque=opaque;
    return true;
}
bool downscale_image(const OriginalImage& src,OriginalImage& dst,unsigned max_w,unsigned max_h){
    if(!src.width||!src.height||!max_w||!max_h||src.argb.size()!=std::size_t(src.width)*src.height)return false;
    unsigned dst_w=src.width,dst_h=src.height;
    if(dst_w>max_w){dst_h=std::max(1u,static_cast<unsigned>((std::uint64_t(dst_h)*max_w+dst_w/2)/dst_w));dst_w=max_w;}
    if(dst_h>max_h){dst_w=std::max(1u,static_cast<unsigned>((std::uint64_t(dst_w)*max_h+dst_h/2)/dst_h));dst_h=max_h;}
    if(dst_w==src.width&&dst_h==src.height){dst=src;return true;}
    const unsigned sw=src.width,sh=src.height;
    // Separable premultiplied Catmull-Rom bicubic resampling with anti-aliased
    // filter support for downscaling (>1.0 ratio). Preserves crisp edges and
    // fine UI/text detail on 4K TVs without nearest-neighbor aliasing or blur.
    auto catmull_rom=[](double x)->double{
        const double ax=x<0.0?-x:x;
        if(ax<1.0)return ((1.5*ax-2.5)*ax*ax)+1.0;
        if(ax<2.0)return ((-0.5*ax+2.5)*ax-4.0)*ax+2.0;
        return 0.0;
    };
    auto clamp_u8=[](double v,double hi)->unsigned{
        if(v<=0.0)return 0u;
        if(v>=hi)return static_cast<unsigned>(hi+0.5);
        return static_cast<unsigned>(v+0.5);
    };
    struct Tap {unsigned start;std::vector<double> weights;};
    auto build_taps=[&](unsigned in_size,unsigned out_size)->std::vector<Tap>{
        const double scale=static_cast<double>(in_size)/static_cast<double>(out_size);
        const double support=scale>1.0?2.0*scale:2.0;
        const double inv_scale=scale>1.0?1.0/scale:1.0;
        std::vector<Tap> taps(out_size);
        for(unsigned o=0;o<out_size;o++){
            const double center=(static_cast<double>(o)+0.5)*scale-0.5;
            const int i0=std::max(0,static_cast<int>(center-support));
            const int i1=std::min(static_cast<int>(in_size)-1,static_cast<int>(center+support+1.0));
            Tap t{static_cast<unsigned>(i0),{}};
            t.weights.reserve(static_cast<std::size_t>(i1-i0+1));
            double sum=0.0;
            for(int i=i0;i<=i1;i++){
                const double w=catmull_rom((static_cast<double>(i)-center)*inv_scale);
                t.weights.push_back(w);
                sum+=w;
            }
            if(sum!=0.0){
                const double inv_sum=1.0/sum;
                for(double& w:t.weights)w*=inv_sum;
            }
            taps[o]=std::move(t);
        }
        return taps;
    };
    const auto h_taps=build_taps(sw,dst_w);
    const auto v_taps=build_taps(sh,dst_h);
    // Horizontal pass: sw x sh -> dst_w x sh (floating premultiplied RGBA).
    std::vector<float> tmp(std::size_t(sh)*dst_w*4u);
    for(unsigned y=0;y<sh;y++){
        const std::uint32_t* srow=src.argb.data()+std::size_t(y)*sw;
        float* trow=tmp.data()+std::size_t(y)*dst_w*4u;
        for(unsigned x=0;x<dst_w;x++){
            const auto& t=h_taps[x];
            double aa=0.0,rr=0.0,gg=0.0,bb=0.0;
            for(std::size_t k=0;k<t.weights.size();k++){
                const double w=t.weights[k];
                const std::uint32_t px=srow[t.start+k];
                aa+=static_cast<double>((px>>24)&255u)*w;
                rr+=static_cast<double>((px>>16)&255u)*w;
                gg+=static_cast<double>((px>>8)&255u)*w;
                bb+=static_cast<double>(px&255u)*w;
            }
            trow[x*4u+0]=static_cast<float>(aa);
            trow[x*4u+1]=static_cast<float>(rr);
            trow[x*4u+2]=static_cast<float>(gg);
            trow[x*4u+3]=static_cast<float>(bb);
        }
    }
    // Vertical pass: dst_w x sh -> dst_w x dst_h.
    OriginalImage out;
    out.width=dst_w;out.height=dst_h;out.opaque=src.opaque;
    out.argb.resize(std::size_t(dst_w)*dst_h);
    for(unsigned y=0;y<dst_h;y++){
        const auto& t=v_taps[y];
        std::uint32_t* drow=out.argb.data()+std::size_t(y)*dst_w;
        for(unsigned x=0;x<dst_w;x++){
            double aa=0.0,rr=0.0,gg=0.0,bb=0.0;
            for(std::size_t k=0;k<t.weights.size();k++){
                const double w=t.weights[k];
                const float* s=tmp.data()+(std::size_t(t.start+k)*dst_w+x)*4u;
                aa+=s[0]*w;rr+=s[1]*w;gg+=s[2]*w;bb+=s[3]*w;
            }
            const unsigned a=src.opaque?255u:clamp_u8(aa,255.0);
            const double hi=static_cast<double>(a);
            drow[x]=(a<<24)|(clamp_u8(rr,hi)<<16)|(clamp_u8(gg,hi)<<8)|clamp_u8(bb,hi);
        }
    }
    dst=std::move(out);
    return true;
}
std::string thumb_cache_key(const std::string& kind,const std::string& identity){
    if(kind.empty()||identity.empty())return {};
    std::string input="TFTC2|"+kind+"|"+identity;
    std::uint64_t h1=14695981039346656037ULL,h2=0x9e3779b97f4a7c15ULL;
    for(unsigned char c:input){
        h1^=c;h1*=1099511628211ULL;
        h2^=c+(h2<<6)+(h2>>2);h2*=0xbf58476d1ce4e5b9ULL;
    }
    h2^=h2>>30;h2*=0xbf58476d1ce4e5b9ULL;h2^=h2>>27;h2*=0x94d049bb133111ebULL;h2^=h2>>31;
    constexpr char hex[]="0123456789abcdef";
    std::string out(32,'0');
    for(int i=0;i<16;i++){out[i]=hex[(h1>>((15-i)*4))&15];out[16+i]=hex[(h2>>((15-i)*4))&15];}
    return out;
}
}
