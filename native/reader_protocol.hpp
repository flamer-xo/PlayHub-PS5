// Trofy local one-shot reader protocol. GPL-3.0-or-later.
#pragma once
#include <cstdint>
#include <cstring>
#include <string>
namespace trofy {
// Metadata only. Originals use a separate bounded binary stream on demand.
constexpr std::uint32_t reader_max_bytes = 2 * 1024 * 1024;
constexpr char reader_ready[]="TFY3";
constexpr unsigned art_batch_max=16;
struct PageWireRequest {std::uint32_t budget_ms,kind;char game[10],cursor[102];};
static_assert(sizeof(PageWireRequest)==120);
constexpr std::size_t capture_key_limit=240;
struct ArtWireRequest {std::uint32_t kind;char key[244];};
struct ArtWireBatch {std::uint32_t count,budget_ms,pixel_budget,reserved;ArtWireRequest requests[art_batch_max];};
struct ArtWireImage {std::uint32_t status,width,height,index;};
struct VideoStreamOpen {std::uint32_t reserved;char key[248];};
struct VideoStreamRead {std::uint64_t offset;std::uint32_t length,op;};
struct VideoStreamHeader {std::uint64_t size;std::uint32_t status,length;};
struct VideoThumbSave {std::uint32_t width,height;char key[248];};
static_assert(sizeof(ArtWireRequest)==248&&sizeof(ArtWireImage)==16);
static_assert(sizeof(VideoStreamOpen)==252&&sizeof(VideoStreamRead)==16&&sizeof(VideoStreamHeader)==16);
static_assert(sizeof(VideoThumbSave)==256);
// Shared video key validator matching collector safe_media_segment() so client and payload never diverge.
// Allows spaces, parentheses, UTF-8, _QkVidEdt, _ContExpt, and lengths up to 240 bytes while blocking traversal.
inline bool valid_video_stream_key(const char* data,std::size_t len){
    if(!data||len<8||len>240||std::memcmp(data,"video/",6)!=0)return false;
    std::size_t start=0;unsigned segments=0;
    for(std::size_t i=0;i<=len;++i){
        const char ch=(i<len)?data[i]:'/';
        if(ch=='\\')return false;
        if(ch=='/'){
            const std::size_t seg_len=i-start;
            if(seg_len==0||seg_len>128||data[start]=='.')return false;
            for(std::size_t j=start;j<i;++j){
                const unsigned char c=static_cast<unsigned char>(data[j]);
                if(c<0x20||c==0x7f)return false;
                if(c=='.'&&j+1<i&&data[j+1]=='.')return false;
            }
            ++segments;start=i+1;
        }
    }
    if(segments<3||segments>8)return false;
    auto ends_ci=[&](const char* ext){
        const std::size_t n=std::strlen(ext);
        if(len<=n)return false;
        const std::size_t off=len-n;
        for(std::size_t k=0;k<n;++k){
            unsigned char a=static_cast<unsigned char>(data[off+k]);
            const unsigned char b=static_cast<unsigned char>(ext[k]);
            if(a>='A'&&a<='Z')a=static_cast<unsigned char>(a-'A'+'a');
            if(a!=b)return false;
        }
        return true;
    };
    return ends_ci(".webm")||ends_ci(".mp4")||ends_ci(".mkv")||ends_ci(".mov");
}
inline bool valid_art_key(const std::string& kind,const std::string& key){
    if(key.empty()||key.size()>capture_key_limit||key.find("..")!=key.npos)return false;
    if((kind=="mediaThumb"||kind=="photo")&&(key.starts_with("video/")||key.starts_with("photo/"))){
        for(unsigned char c:key)if(c<32||c==127||c=='\\')return false;
        return key.back()!='/'&&key.find("//")==key.npos&&key.find("/.")==key.npos;
    }
    return key.size()<160&&key.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789/_-.")==key.npos;
}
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
