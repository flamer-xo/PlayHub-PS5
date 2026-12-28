// Host-only PNG/base64 boundary check. No console calls.
#include "../native/artwork.hpp"
#include <cassert>
#include <fstream>
#include <iterator>
#include <algorithm>
int main(int argc,char** argv){
    assert(argc>=4);
    std::string encoded;std::vector<std::uint16_t> pixels;
    auto read=[](const char* path){std::ifstream f(path,std::ios::binary);return std::vector<unsigned char>(std::istreambuf_iterator<char>(f),{});};
    auto red=read(argv[1]);
    trofy::OriginalImage original;
    assert(trofy::original_raster(red,original)&&original.width==1&&original.height==1);
    assert(original.argb==std::vector<unsigned>{0xffff0000});
    assert(!trofy::original_raster(red,original,0)&&original.argb.empty());
    auto lines=read(argv[2]);
    assert(trofy::original_raster(lines,original)&&original.width==512&&original.height==512);
    for(unsigned x=0;x<512;x++)assert(original.argb[x]==(x%2?0xffffffff:0xff000000));
    assert(trofy::png_thumbnail(red,encoded));
    assert(encoded.size()==trofy::thumbnail_text_bytes&&trofy::unpack_thumbnail(encoded,pixels));
    assert(pixels.size()==256*256&&std::all_of(pixels.begin(),pixels.end(),[](auto p){return p==0xf800;}));
    auto bad=encoded;bad.back()='A';assert(!trofy::unpack_thumbnail(bad,pixels));
    bad=encoded;bad[0]='!';assert(!trofy::unpack_thumbnail(bad,pixels));
    bad=encoded;bad[bad.size()-2]='B';assert(!trofy::unpack_thumbnail(bad,pixels));
    assert(!trofy::unpack_thumbnail(encoded+"AAAA",pixels));
    assert(!trofy::png_thumbnail({},encoded));
    assert(!trofy::png_thumbnail(std::vector<unsigned char>(1024*1024+1),encoded));
    for(int i=3;i<argc;i++)assert(!trofy::png_thumbnail(read(argv[i]),encoded));
    // Failed/malformed decodes must release their quota before the next icon.
    assert(trofy::png_thumbnail(red,encoded)&&trofy::unpack_thumbnail(encoded,pixels));
    assert(trofy::png_thumbnail(red,encoded,128)&&trofy::unpack_thumbnail(encoded,pixels,128));
    assert(pixels.size()==128*128&&std::all_of(pixels.begin(),pixels.end(),[](auto p){return p==0xf800;}));
    assert(!trofy::unpack_thumbnail(encoded,pixels,256));
    assert(trofy::png_thumbnail(red,encoded,512)&&trofy::unpack_thumbnail(encoded,pixels,512));
    assert(pixels.size()==512*512&&std::all_of(pixels.begin(),pixels.end(),[](auto p){return p==0xf800;}));
    // Fine black/white 1px lines must average to grey, not disappear into
    // black as they did with nearest-neighbour decimation in 0.2.5.
    auto detail=read(argv[2]);
    for(unsigned side:{128u,256u}){
        assert(trofy::png_thumbnail(detail,encoded,side)&&trofy::unpack_thumbnail(encoded,pixels,side));
        assert(std::all_of(pixels.begin(),pixels.end(),[](auto p){return p==0x8410;}));
    }
    assert(trofy::png_thumbnail(detail,encoded,512)&&trofy::unpack_thumbnail(encoded,pixels,512));
    assert(pixels[0]==0&&pixels[1]==0xffff&&pixels[512]==0);
    assert(!trofy::png_thumbnail(red,encoded,64));
    assert(!trofy::png_thumbnail(red,encoded,4096));
    // Verify high-quality downscale_image keeps images <= max_w x max_h untouched,
    // resamples oversized 1920x1080 photos crisply to 1280x720, and clamps alpha.
    trofy::OriginalImage hd;hd.width=1920;hd.height=1080;hd.opaque=true;hd.argb.assign(1920u*1080u,0xff102030u);
    for(unsigned y=0;y<1080;y++)for(unsigned x=960;x<1920;x++)hd.argb[std::size_t(y)*1920u+x]=0xffe0e8f0u;
    trofy::OriginalImage scaled;
    assert(trofy::downscale_image(hd,scaled,1280,720));
    assert(scaled.width==1280&&scaled.height==720&&scaled.opaque);
    assert(scaled.argb[0]==0xff102030u);
    assert(scaled.argb[1279]==0xffe0e8f0u);
    // Exact 1:1 copy when already within bounds (zero quality loss).
    trofy::OriginalImage same;
    assert(trofy::downscale_image(scaled,same,1280,720));
    assert(same.width==1280&&same.height==720&&same.argb==scaled.argb);
    // Cache key format is 32 lowercase hex chars and changes with identity/kind.
    auto k1=trofy::thumb_cache_key("mediaThumb","photo-a");
    auto k2=trofy::thumb_cache_key("mediaThumb","photo-b");
    auto k3=trofy::thumb_cache_key("cover","photo-a");
    assert(k1.size()==32&&k1!=k2&&k1!=k3);
    for(char c:k1)assert((c>='0'&&c<='9')||(c>='a'&&c<='f'));
}
