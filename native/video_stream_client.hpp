// GPL-3.0-or-later. Read-only loopback video stream client (127.0.0.1:9021 TFV1).
// Keeps eboot.bin 100% sandboxed with zero direct filesystem imports.
#pragma once
#include "reader_protocol.hpp"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>

#ifdef TROFY_LOCAL_READER
#include <cerrno>
#include "reader_socket.hpp"
extern "C" const unsigned long trofy_reader_elf_size;
#endif

namespace trofy {
// Pure, 64-bit seekable HTTP Range reader usable as a buffered AVIOContext
// fallback whenever direct filesystem open returns EPERM.
class HttpRangeStream {
public:
    using FetchFn = bool (*)(void* ctx, std::uint64_t start, std::uint64_t end,
                             std::uint64_t& out_total, int& out_status,
                             std::string& out_body);
private:
    void* ctx_ = nullptr;
    FetchFn fetch_ = nullptr;
    std::uint64_t total_size_ = 0;
    std::uint64_t cursor_ = 0;
    std::uint64_t buf_start_ = 0;
    std::string buf_;
    int last_status_ = 0;
    bool open_ = false;
    static constexpr std::uint64_t kChunkBytes = 256 * 1024;
public:
    static bool parse_content_range_total(const std::string& header, std::uint64_t& out_total) {
        const auto slash = header.rfind('/');
        if (slash == std::string::npos || slash + 1 >= header.size()) return false;
        const std::string tail = header.substr(slash + 1);
        if (tail == "*") return false;
        std::uint64_t val = 0;
        for (char c : tail) {
            if (c < '0' || c > '9') break;
            if (val > (UINT64_MAX - 9) / 10) return false;
            val = val * 10 + static_cast<std::uint64_t>(c - '0');
        }
        if (val == 0) return false;
        out_total = val;
        return true;
    }
    bool open(void* ctx, FetchFn fn, int* out_http_status = nullptr) {
        close();
        if (!fn) return false;
        ctx_ = ctx;
        fetch_ = fn;
        std::uint64_t total = 0;
        int status = 0;
        std::string body;
        if (!fetch_(ctx_, 0, kChunkBytes - 1, total, status, body) || (status != 200 && status != 206) || total == 0 || total > INT64_MAX || body.empty() || body.size()>std::min(total,kChunkBytes)) {
            last_status_ = status;
            if (out_http_status) *out_http_status = status;
            return false;
        }
        total_size_ = total;
        buf_start_ = 0;
        buf_ = std::move(body);
        cursor_ = 0;
        last_status_ = status;
        open_ = true;
        if (out_http_status) *out_http_status = status;
        return true;
    }
    int last_status() const { return last_status_; }
    std::uint64_t size() const { return total_size_; }
    int read(unsigned char* dst, int max_bytes) {
        if (!open_ || !dst || max_bytes <= 0) return -1;
        if (cursor_ >= total_size_) return 0;
        if (cursor_ < buf_start_ || cursor_ >= buf_start_ + buf_.size()) {
            const std::uint64_t end = std::min<std::uint64_t>(total_size_ - 1, cursor_ + kChunkBytes - 1);
            std::uint64_t total = total_size_;
            int status = 0;
            std::string body;
            if (!fetch_(ctx_, cursor_, end, total, status, body) || (status != 200 && status != 206) || total!=total_size_ || body.empty() || body.size()>end-cursor_+1 || (cursor_&&status!=206)) {
                last_status_ = status;
                return -1;
            }
            total_size_ = total;
            buf_start_ = cursor_;
            buf_ = std::move(body);
            last_status_ = status;
        }
        const std::size_t off = static_cast<std::size_t>(cursor_ - buf_start_);
        const std::size_t avail = buf_.size() - off;
        const std::size_t take = std::min<std::size_t>(static_cast<std::size_t>(max_bytes), avail);
        std::memcpy(dst, buf_.data() + off, take);
        cursor_ += take;
        return static_cast<int>(take);
    }
    std::int64_t seek(std::int64_t offset, int whence) {
        if (!open_) return -1;
        if (whence == 0x10000 /* AVSEEK_SIZE */) return static_cast<std::int64_t>(total_size_);
        std::int64_t next = 0;
        if (whence == 0 /* SEEK_SET */) next = offset;
        else if (whence == 1 /* SEEK_CUR */) next = offset>INT64_MAX-static_cast<std::int64_t>(cursor_) ? INT64_MAX : static_cast<std::int64_t>(cursor_) + offset;
        else if (whence == 2 /* SEEK_END */) next = offset>INT64_MAX-static_cast<std::int64_t>(total_size_) ? INT64_MAX : static_cast<std::int64_t>(total_size_) + offset;
        else return -1;
        if (next < 0) next = 0;
        if (static_cast<std::uint64_t>(next) > total_size_) next = static_cast<std::int64_t>(total_size_);
        cursor_ = static_cast<std::uint64_t>(next);
        return next;
    }
    void close() {
        open_ = false;
        ctx_ = nullptr;
        fetch_ = nullptr;
        total_size_ = 0;
        cursor_ = 0;
        buf_start_ = 0;
        buf_.clear();
    }
};

class VideoStreamClient {
#ifdef TROFY_LOCAL_READER
    ReaderSocket socket_;
    HttpRangeStream range_;
    unsigned profile_=0;
    std::string key_;
    const std::atomic<bool>* cancel_=nullptr;
    std::uint64_t file_size_=0,cursor_=0;
    bool open_=false;
    bool fallback(){
        return !*cancel_&&range_.open(this,[](void* ctx,std::uint64_t start,std::uint64_t end,
                     std::uint64_t& total,int& status,std::string& body){
            auto& self=*static_cast<VideoStreamClient*>(ctx);
            return web_range(self.profile_,self.key_,*self.cancel_,start,end,total,status,body);
        });
    }
    static void set_err(std::string* out, const std::string& msg) {
        if (out) *out = msg;
    }

    bool send_all(const void* p,std::size_t n,const std::atomic<bool>& cancel,int ms){
        return socket_.transfer(const_cast<void*>(p),n,true,cancel,ReaderClock::now()+std::chrono::milliseconds(ms));
    }
    bool recv_all(void* p,std::size_t n,const std::atomic<bool>& cancel,int ms){
        return socket_.transfer(p,n,false,cancel,ReaderClock::now()+std::chrono::milliseconds(ms));
    }
    static std::string describe_ext(const std::string& key) {
        const auto dot = key.rfind('.');
        if (dot == std::string::npos || dot + 1 >= key.size()) return "none";
        return key.substr(dot);
    }

    static std::string format_header_err(const VideoStreamHeader& hdr) {
        switch(hdr.status){
            case 1:return "TFV1 rejected key";
            case 2:return "TFV1 open="+std::to_string(hdr.length&255)+" raw="+std::to_string((hdr.length>>8)&255);
            case 3:return "TFV1 fstat";
            case 4:return "TFV1 empty clip";
            default:return "TFV1 status="+std::to_string(hdr.status);
        }
    }
#endif

public:
    ~VideoStreamClient() { close(); }

    bool open(unsigned profile, const std::string& key, const std::atomic<bool>& cancel, std::string* out_error = nullptr, bool prefer_range = false) {
        close();
#ifndef TROFY_LOCAL_READER
        (void)profile; (void)key; (void)cancel; (void)prefer_range;
        if (out_error) *out_error = "local reader disabled in build";
        return false;
#else
        if (!valid_video_stream_key(key.data(), key.size())) {
            char buf[128]{};
            std::snprintf(buf, sizeof buf, "invalid clip key (len=%zu, ext=%s)", key.size(), describe_ext(key).c_str());
            set_err(out_error, buf);
            return false;
        }
        profile_=profile;key_=key;cancel_=&cancel;
        if(prefer_range&&fallback()){file_size_=range_.size();open_=true;return true;}
        std::unique_lock<std::mutex> gate;
        std::string stage;
        if(socket_.start(cancel,ReaderClock::now()+std::chrono::seconds(4),gate,stage)){
            const auto nonce=static_cast<std::uint64_t>(ReaderClock::now().time_since_epoch().count())|1ULL;
            ReaderFrame frame{{'T','F','V','1'},profile,nonce,sizeof(VideoStreamOpen),0};
            VideoStreamOpen req{};
            std::memcpy(req.key,key.data(),key.size());
            VideoStreamHeader hdr{};
            if(!send_all(&frame,sizeof frame,cancel,1000)||!send_all(&req,sizeof req,cancel,1000))stage="TFV1 request";
            else if(!recv_all(&hdr,sizeof hdr,cancel,2000))stage="TFV1 header";
            else if(hdr.status||!hdr.size||hdr.size>INT64_MAX){
                stage=format_header_err(hdr);
                socket_.error=(hdr.status==2||hdr.status==3)?static_cast<int>(hdr.length&255):EINVAL;
            }else{
                file_size_=hdr.size;open_=true;
                return true;
            }
        }
        socket_.close();
        if(gate.owns_lock())gate.unlock();
        if(fallback()){file_size_=range_.size();open_=true;return true;}
        set_err(out_error,stage+" HTTP="+std::to_string(range_.last_status()));
        return false;
#endif
    }

    int last_error() const {
#ifdef TROFY_LOCAL_READER
        return socket_.error;
#else
        return 0;
#endif
    }

    std::uint64_t size() const {
#ifdef TROFY_LOCAL_READER
        return file_size_;
#else
        return 0;
#endif
    }

    int read(unsigned char* dst, int max_bytes, const std::atomic<bool>& cancel) {
#ifndef TROFY_LOCAL_READER
        (void)dst; (void)max_bytes; (void)cancel;
        return -1;
#else
        if (!open_ || !dst || max_bytes <= 0) return -1;
        if (range_.size()) return range_.read(dst,max_bytes);
        if (cursor_ >= file_size_) return 0; // Clean EOF for FFmpeg AVIOContext.
        const std::uint32_t want = static_cast<std::uint32_t>(
            std::min<std::uint64_t>(static_cast<std::uint64_t>(std::min(max_bytes, 512 * 1024)), file_size_ - cursor_));
        VideoStreamHeader hdr{};
        auto read_block=[&]{
            VideoStreamRead req{cursor_,want,1};
            return send_all(&req,sizeof req,cancel,2000)&&recv_all(&hdr,sizeof hdr,cancel,2000)
                &&hdr.size==file_size_&&!hdr.status&&hdr.length&&hdr.length<=want
                &&recv_all(dst,hdr.length,cancel,2000);
        };
        if(!read_block()){
            // A suspended helper or broken pipe must not discard the AVIO offset.
            const auto offset=cursor_,length=file_size_;
            const auto key=key_;
            if(cancel||!open(profile_,key,cancel)||size()!=length||seek(offset,0)<0){
                close();return -1;
            }
            if(range_.size())return range_.read(dst,max_bytes);
            if(!read_block()){close();return -1;}
        }
        cursor_ += hdr.length;
        return static_cast<int>(hdr.length);
#endif
    }

    std::int64_t seek(std::int64_t offset, int whence) {
#ifndef TROFY_LOCAL_READER
        (void)offset; (void)whence;
        return -1;
#else
        if (!open_) return -1;
        if (range_.size()) return range_.seek(offset,whence);
        if (whence == 0x10000 /* AVSEEK_SIZE */) return static_cast<std::int64_t>(file_size_);
        std::int64_t next = 0;
        if (whence == 0 /* SEEK_SET */) next = offset;
        else if (whence == 1 /* SEEK_CUR */) next = offset>INT64_MAX-static_cast<std::int64_t>(cursor_) ? INT64_MAX : static_cast<std::int64_t>(cursor_) + offset;
        else if (whence == 2 /* SEEK_END */) next = offset>INT64_MAX-static_cast<std::int64_t>(file_size_) ? INT64_MAX : static_cast<std::int64_t>(file_size_) + offset;
        else return -1;
        if (next < 0) next = 0;
        if (static_cast<std::uint64_t>(next) > file_size_) next = static_cast<std::int64_t>(file_size_);
        cursor_ = static_cast<std::uint64_t>(next);
        return next;
#endif
    }

    void close() {
#ifdef TROFY_LOCAL_READER
        // Closing the peer wakes the payload even if cancellation interrupted a partial reply.
        socket_.close();range_.close();key_.clear();cancel_=nullptr;
        open_=false;cursor_=file_size_=0;
#endif
    }

    static bool save_video_thumb(unsigned profile, const std::string& key, unsigned width, unsigned height, const std::uint32_t* argb, const std::atomic<bool>& cancel) {
#ifndef TROFY_LOCAL_READER
        (void)profile; (void)key; (void)width; (void)height; (void)argb; (void)cancel;
        return false;
#else
        if (!argb || !width || !height || width > 1280 || height > 720) return false;
        if (!valid_video_stream_key(key.data(), key.size())) return false;
        if (trofy_reader_elf_size < 64 || trofy_reader_elf_size > 6 * 1024 * 1024) return false;
        const std::size_t pixel_bytes = static_cast<std::size_t>(width) * height * 4;
        if (sizeof(VideoThumbSave) + pixel_bytes > 4 * 1024 * 1024) return false;

        std::unique_lock<std::mutex> gate;
        ReaderSocket socket;std::string stage;
        auto until=ReaderClock::now()+std::chrono::seconds(3);
        if(!socket.start(cancel,until,gate,stage))return false;
        auto send_bytes=[&](const void* p,std::size_t n){return socket.transfer(const_cast<void*>(p),n,true,cancel,until);};
        auto recv_bytes=[&](void* p,std::size_t n){return socket.transfer(p,n,false,cancel,until);};
        const auto nonce = static_cast<std::uint64_t>(std::chrono::steady_clock::now().time_since_epoch().count()) | 1ULL;
        const auto amount = static_cast<std::uint32_t>(sizeof(VideoThumbSave) + pixel_bytes);
        ReaderFrame frame{{'T', 'F', 'S', '6'}, profile, nonce, amount, 0};
        VideoThumbSave hdr{width, height, {}};
        std::memcpy(hdr.key, key.data(), key.size());
        bool ok = send_bytes(&frame, sizeof frame) && send_bytes(&hdr, sizeof hdr) && send_bytes(argb, pixel_bytes);
        if (ok) {
            ReaderFrame reply{};
            char ack = 0;
            ok = recv_bytes(&reply, sizeof reply) && reader_frame(reply, "TFR2", profile, nonce, 64) && recv_bytes(&ack, 1) && ack == '1';
        }
        return ok;
#endif
    }
};

}
