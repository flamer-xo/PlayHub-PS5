// Trofy local one-shot reader protocol. GPL-3.0-or-later.
#pragma once
#include <cstdint>
#include <cstring>
namespace trofy {
// Metadata only. Originals use a separate bounded binary stream on demand.
constexpr std::uint32_t reader_max_bytes = 2 * 1024 * 1024;
constexpr char reader_ready[]="TFY3";
constexpr unsigned art_batch_max=16;
struct PageWireRequest {std::uint32_t budget_ms,kind;char game[10],cursor[102];};
static_assert(sizeof(PageWireRequest)==120);
struct ArtWireRequest {std::uint32_t kind;char key[160];};
struct ArtWireBatch {std::uint32_t count,budget_ms,pixel_budget,reserved;ArtWireRequest requests[art_batch_max];};
struct ArtWireImage {std::uint32_t status,width,height,index;};
struct VideoStreamOpen {std::uint32_t reserved;char key[160];};
struct VideoStreamRead {std::uint64_t offset;std::uint32_t length,op;};
struct VideoStreamHeader {std::uint64_t size;std::uint32_t status,length;};
struct VideoThumbSave {std::uint32_t width,height;char key[160];};
static_assert(sizeof(ArtWireRequest)==164&&sizeof(ArtWireImage)==16);
static_assert(sizeof(VideoStreamOpen)==164&&sizeof(VideoStreamRead)==16&&sizeof(VideoStreamHeader)==16);
static_assert(sizeof(VideoThumbSave)==168);
struct ReaderFrame { char magic[4]; std::uint32_t profile; std::uint64_t nonce; std::uint32_t amount; std::uint32_t reserved; };
static_assert(sizeof(ReaderFrame)==24);
inline bool reader_frame(const ReaderFrame& f,const char* magic,unsigned profile,std::uint64_t nonce,unsigned max) {
    return !std::memcmp(f.magic,magic,4)&&f.profile==profile&&f.nonce==nonce&&nonce&&f.amount&&f.amount<=max&&!f.reserved;
}
// Only request frames may carry this small, tagged language enum. Responses
// retain the original strict reserved==0 validation.
inline unsigned language_tag(int id) {
    return 0x544c0000u | (id==7||id==17?1u:id==3||id==20?2u:id==2||id==22?3u:id==0?5u:id==9?6u:id==11?7u:id==4?8u:id==5?9u:id==8?10u:4u);
}
inline bool reader_request_frame(const ReaderFrame& f,const char* magic,unsigned max) {
    if(f.reserved && (f.reserved<0x544c0001u||f.reserved>0x544c000au))return false;
    auto copy=f;copy.reserved=0;return reader_frame(copy,magic,f.profile,f.nonce,max);
}
inline int request_language_id(const ReaderFrame& f) {
    return f.reserved==0x544c0001u?17:f.reserved==0x544c0002u?3:f.reserved==0x544c0003u?2:f.reserved==0x544c0005u?0:f.reserved==0x544c0006u?9:f.reserved==0x544c0007u?11:f.reserved==0x544c0008u?4:f.reserved==0x544c0009u?5:f.reserved==0x544c000au?8:1;
}
}
