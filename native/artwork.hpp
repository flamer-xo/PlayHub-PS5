// GPL-3.0-or-later. In-memory PNG thumbnails; no filesystem or network API.
#pragma once
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>
namespace trofy {
struct OriginalImage {unsigned width=0,height=0;std::vector<std::uint32_t> argb;bool opaque=false;};
constexpr std::size_t original_image_pixels=8*1024*1024;
constexpr std::size_t original_source_limit=16*1024*1024; // non-capture assets
constexpr std::size_t capture_source_limit=64*1024*1024;
constexpr std::size_t photo_pixel_limit=capture_source_limit/sizeof(std::uint32_t);
// Maximum pixels kept in the app, independent of collection size. Runtime
// adapts this down if a smaller main heap was obtained. Transport is unchanged.
constexpr std::size_t original_cache_budget=192*1024*1024;
constexpr std::size_t original_transport_budget=96*1024*1024;
bool original_raster(const std::vector<unsigned char>&,OriginalImage&,std::size_t max_pixels=original_image_pixels,std::size_t* required_pixels=nullptr);
bool custom_raster(const std::vector<unsigned char>&,OriginalImage&,unsigned max_w,unsigned max_h,std::size_t max_pixels=original_image_pixels,std::size_t* required_pixels=nullptr);
constexpr unsigned thumb_cache_max_w=1280;
constexpr unsigned thumb_cache_max_h=720;
bool downscale_image(const OriginalImage& src,OriginalImage& dst,unsigned max_w,unsigned max_h);
std::string thumb_cache_key(const std::string& kind,const std::string& identity);
constexpr unsigned thumbnail_side=256;
constexpr unsigned hero_thumbnail_side=512;
constexpr unsigned trophy_thumbnail_side=128;
constexpr std::size_t thumbnail_bytes=thumbnail_side*thumbnail_side*2;
constexpr std::size_t thumbnail_text_bytes=((thumbnail_bytes+2)/3)*4;
// Transport cap, not an allocation per image. Final RGB565 assets occupy
// at most 3 MiB; source decoding remains serial with its separate 12 MiB cap.
constexpr std::size_t artwork_wire_budget=4*1024*1024;
constexpr std::size_t artwork_source_limit=1024*1024;
constexpr std::size_t thumbnail_text_size(unsigned side){return ((side*side*2+2)/3)*4;}
bool png_thumbnail(const std::vector<unsigned char>& png,std::string& output,unsigned side=thumbnail_side);
bool unpack_thumbnail(const std::string& encoded,std::vector<std::uint16_t>& pixels,unsigned side=thumbnail_side);
}
