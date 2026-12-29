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
extern "C" {
int sceNetInit(void);
int sceNetTerm(void);
int sceNetPoolCreate(const char*, int, int);
int sceNetPoolDestroy(int);
int sceNetSocket(const char*, int, int, int);
int sceNetSocketClose(int);
int sceNetConnect(int, const void*, std::uint32_t);
int sceNetSend(int, const void*, std::size_t, int);
int sceNetRecv(int, void*, std::size_t, int);
int sceNetSetsockopt(int, int, int, const void*, std::uint32_t);
int* sceNetErrnoLoc(void);
int sceKernelUsleep(unsigned);
extern const unsigned char trofy_reader_elf[];
extern const unsigned long trofy_reader_elf_size;
}
#endif

namespace trofy {
class VideoStreamClient {
#ifdef TROFY_LOCAL_READER
    struct Address { std::uint8_t length, family; std::uint16_t port; std::uint32_t ip; std::uint16_t vport; std::uint8_t zero[6]; };
    int initialized_ = -1;
    int pool_ = -1;
    int socket_ = -1;
    std::uint64_t file_size_ = 0;
    std::uint64_t cursor_ = 0;
    bool open_ = false;

    static void set_err(std::string* out, const std::string& msg) {
        if (out) *out = msg;
    }

    static bool is_retryable_net_err(std::uint32_t err) {
        return err == EAGAIN || err == ETIMEDOUT || err == 0x80410123u || err == 0x8041013cu;
    }

    bool send_all(const void* data, std::size_t size, const std::atomic<bool>& cancel, int timeout_ms = 5000) {
        using Clock = std::chrono::steady_clock;
        const auto deadline = Clock::now() + std::chrono::milliseconds(timeout_ms);
        auto p = static_cast<const unsigned char*>(data);
        while (size && !cancel.load() && Clock::now() < deadline) {
            int n = sceNetSend(socket_, p, std::min<std::size_t>(size, 32768), 0);
            if (n == 0) return false;
            if (n < 0) {
                const auto err = static_cast<std::uint32_t>(*sceNetErrnoLoc());
                if (is_retryable_net_err(err)) continue;
                return false;
            }
            if (static_cast<std::size_t>(n) > size) return false;
            p += n;
            size -= static_cast<std::size_t>(n);
        }
        return size == 0;
    }

    bool recv_all(void* data, std::size_t size, const std::atomic<bool>& cancel, int timeout_ms = 5000) {
        using Clock = std::chrono::steady_clock;
        const auto deadline = Clock::now() + std::chrono::milliseconds(timeout_ms);
        auto p = static_cast<unsigned char*>(data);
        while (size && !cancel.load() && Clock::now() < deadline) {
            int n = sceNetRecv(socket_, p, std::min<std::size_t>(size, 32768), 0);
            if (n == 0) return false;
            if (n < 0) {
                const auto err = static_cast<std::uint32_t>(*sceNetErrnoLoc());
                if (is_retryable_net_err(err)) continue;
                return false;
            }
            if (static_cast<std::size_t>(n) > size) return false;
            p += n;
            size -= static_cast<std::size_t>(n);
        }
        return size == 0;
    }

    static std::string describe_ext(const std::string& key) {
        const auto dot = key.rfind('.');
        if (dot == std::string::npos || dot + 1 >= key.size()) return "none";
        return key.substr(dot);
    }

    static std::string tail55(const std::string& path) {
        if (path.size() <= 55) return path;
        return "..." + path.substr(path.size() - 52);
    }

    static std::string format_header_err(const VideoStreamHeader& hdr, const std::string& key) {
        char buf[220]{};
        const auto ext = describe_ext(key);
        const std::string tail = tail55("/user/av_contents/" + key);
        switch (hdr.status) {
            case 1:
                std::snprintf(buf, sizeof buf, "TFV1 rejected path/ext (%s, len=%zu) path=%s", ext.c_str(), key.size(), tail.c_str());
                break;
            case 2: {
                const unsigned open_err = hdr.length & 0xffu;
                const unsigned raw_err = (hdr.length >> 8) & 0xffu;
                if (raw_err) {
                    std::snprintf(buf, sizeof buf, "open=%u raw=%u path=%s", open_err, raw_err, tail.c_str());
                } else {
                    std::snprintf(buf, sizeof buf, "open=%u (%s) path=%s", open_err, ext.c_str(), tail.c_str());
                }
                break;
            }
            case 3:
                std::snprintf(buf, sizeof buf, "fstat=%u (%s) path=%s", hdr.length, ext.c_str(), tail.c_str());
                break;
            case 4:
                std::snprintf(buf, sizeof buf, "empty clip (%s) path=%s", ext.c_str(), tail.c_str());
                break;
            default:
                std::snprintf(buf, sizeof buf, "TFV1 status=%u detail=%u (%s) path=%s", hdr.status, hdr.length, ext.c_str(), tail.c_str());
                break;
        }
        return buf;
    }
#endif

public:
    ~VideoStreamClient() { close(); }

    bool open(unsigned profile, const std::string& key, const std::atomic<bool>& cancel, std::string* out_error = nullptr) {
        close();
#ifndef TROFY_LOCAL_READER
        (void)profile; (void)key; (void)cancel;
        if (out_error) *out_error = "local reader disabled in build";
        return false;
#else
        if (!valid_video_stream_key(key.data(), key.size())) {
            char buf[128]{};
            std::snprintf(buf, sizeof buf, "invalid clip key (len=%zu, ext=%s)", key.size(), describe_ext(key).c_str());
            set_err(out_error, buf);
            return false;
        }
        if (trofy_reader_elf_size < 64 || trofy_reader_elf_size > 6 * 1024 * 1024) {
            set_err(out_error, "reader payload size out of bounds");
            return false;
        }
        if (cancel.load()) {
            set_err(out_error, "stream open canceled before connect");
            return false;
        }

        for (int attempt = 0; attempt < 2; ++attempt) {
            if (attempt > 0) {
                close();
                if (cancel.load()) { set_err(out_error, "stream open canceled"); return false; }
                sceKernelUsleep(50000);
            }
            initialized_ = sceNetInit();
            pool_ = sceNetPoolCreate("trofy-video-stream", 131072, 0);
            if (pool_ < 0) {
                char buf[96]{};
                std::snprintf(buf, sizeof buf, "sceNetPoolCreate failed (rc=%d)", pool_);
                set_err(out_error, buf);
                close();
                continue;
            }
            socket_ = sceNetSocket("trofy-video", 2, 1, 6);
            if (socket_ < 0) {
                char buf[96]{};
                std::snprintf(buf, sizeof buf, "sceNetSocket failed (rc=%d)", socket_);
                set_err(out_error, buf);
                close();
                continue;
            }
            bool opts_ok = true;
            for (int opt : {0x1105, 0x1106, 0x1109}) {
                int val = (opt == 0x1109) ? 500000 : 250000;
                if (sceNetSetsockopt(socket_, 0xffff, opt, &val, sizeof val) < 0) {
                    char buf[96]{};
                    std::snprintf(buf, sizeof buf, "sceNetSetsockopt(0x%x) failed", opt);
                    set_err(out_error, buf);
                    opts_ok = false;
                    break;
                }
            }
            if (!opts_ok) { close(); continue; }
            Address addr{16, 2, 0x3d23, 0x0100007f, 0, {}};
            if (sceNetConnect(socket_, &addr, sizeof addr) < 0) {
                char buf[96]{};
                std::snprintf(buf, sizeof buf, "connect 127.0.0.1:9021 errno=%d", *sceNetErrnoLoc());
                set_err(out_error, buf);
                close();
                continue;
            }
            if (!send_all(trofy_reader_elf, trofy_reader_elf_size, cancel, 6000)) {
                char buf[96]{};
                std::snprintf(buf, sizeof buf, "send reader ELF failed (errno=%d cancel=%d)", *sceNetErrnoLoc(), cancel.load() ? 1 : 0);
                set_err(out_error, buf);
                close();
                if (cancel.load()) return false;
                continue;
            }
            char ready[4]{};
            if (!recv_all(ready, 4, cancel, 4000)) {
                char buf[96]{};
                std::snprintf(buf, sizeof buf, "reader handshake timeout (errno=%d)", *sceNetErrnoLoc());
                set_err(out_error, buf);
                close();
                if (cancel.load()) return false;
                continue;
            }
            if (std::memcmp(ready, reader_ready, 4) != 0) {
                char buf[96]{};
                std::snprintf(buf, sizeof buf, "reader handshake rx=%02X%02X%02X%02X",
                              static_cast<unsigned char>(ready[0]), static_cast<unsigned char>(ready[1]),
                              static_cast<unsigned char>(ready[2]), static_cast<unsigned char>(ready[3]));
                set_err(out_error, buf);
                close();
                return false;
            }

            const auto nonce = static_cast<std::uint64_t>(std::chrono::steady_clock::now().time_since_epoch().count()) | 1ULL;
            ReaderFrame frame{{'T', 'F', 'V', '1'}, profile, nonce, sizeof(VideoStreamOpen), 0};
            VideoStreamOpen req{};
            std::memcpy(req.key, key.data(), key.size());
            if (!send_all(&frame, sizeof frame, cancel, 3000) || !send_all(&req, sizeof req, cancel, 3000)) {
                set_err(out_error, "send TFV1 open request failed");
                close();
                continue;
            }
            VideoStreamHeader hdr{};
            if (!recv_all(&hdr, sizeof hdr, cancel, 4000)) {
                set_err(out_error, "TFV1 open response timeout");
                close();
                continue;
            }
            if (hdr.status != 0 || hdr.size == 0) {
                set_err(out_error, format_header_err(hdr, key));
                close();
                return false;
            }
            file_size_ = hdr.size;
            cursor_ = 0;
            open_ = true;
            set_err(out_error, "");
            return true;
        }
        return false;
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
        if (cursor_ >= file_size_) return 0; // Clean EOF for FFmpeg AVIOContext.
        const std::uint32_t want = static_cast<std::uint32_t>(
            std::min<std::uint64_t>(static_cast<std::uint64_t>(std::min(max_bytes, 512 * 1024)), file_size_ - cursor_));
        VideoStreamRead req{cursor_, want, 1};
        if (!send_all(&req, sizeof req, cancel, 5000)) return -1;
        VideoStreamHeader hdr{};
        if (!recv_all(&hdr, sizeof hdr, cancel, 5000)) return -1;
        if (hdr.status == 1 && hdr.length == 0) return 0; // EOF
        if (hdr.status != 0 || hdr.length > want) return -1;
        if (hdr.length == 0) return 0;
        if (!recv_all(dst, hdr.length, cancel, 5000)) return -1;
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
        if (whence == 0x10000 /* AVSEEK_SIZE */) return static_cast<std::int64_t>(file_size_);
        std::int64_t next = 0;
        if (whence == 0 /* SEEK_SET */) next = offset;
        else if (whence == 1 /* SEEK_CUR */) next = static_cast<std::int64_t>(cursor_) + offset;
        else if (whence == 2 /* SEEK_END */) next = static_cast<std::int64_t>(file_size_) + offset;
        else return -1;
        if (next < 0) next = 0;
        if (static_cast<std::uint64_t>(next) > file_size_) next = static_cast<std::int64_t>(file_size_);
        cursor_ = static_cast<std::uint64_t>(next);
        return next;
#endif
    }

    void close() {
#ifdef TROFY_LOCAL_READER
        if (open_ && socket_ >= 0) {
            VideoStreamRead bye{0, 0, 0};
            (void)sceNetSend(socket_, &bye, sizeof bye, 0);
        }
        open_ = false;
        file_size_ = 0;
        cursor_ = 0;
        if (socket_ >= 0) { sceNetSocketClose(socket_); socket_ = -1; }
        if (pool_ >= 0) { sceNetPoolDestroy(pool_); pool_ = -1; }
        if (initialized_ == 0) { sceNetTerm(); initialized_ = -1; }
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

        int init = sceNetInit();
        int pool = sceNetPoolCreate("trofy-thumb-save", 65536, 0);
        if (pool < 0) { if (init == 0) sceNetTerm(); return false; }
        int sock = sceNetSocket("trofy-thumb", 2, 1, 6);
        auto cleanup = [&]() {
            if (sock >= 0) sceNetSocketClose(sock);
            if (pool >= 0) sceNetPoolDestroy(pool);
            if (init == 0) sceNetTerm();
        };
        if (sock < 0) { cleanup(); return false; }
        for (int opt : {0x1105, 0x1106, 0x1109}) {
            int val = (opt == 0x1109) ? 300000 : 250000;
            if (sceNetSetsockopt(sock, 0xffff, opt, &val, sizeof val) < 0) { cleanup(); return false; }
        }
        Address addr{16, 2, 0x3d23, 0x0100007f, 0, {}};
        if (sceNetConnect(sock, &addr, sizeof addr) < 0) { cleanup(); return false; }
        auto send_bytes = [&](const void* data, std::size_t sz) {
            using Clock = std::chrono::steady_clock;
            const auto deadline = Clock::now() + std::chrono::milliseconds(4000);
            auto p = static_cast<const unsigned char*>(data);
            while (sz && !cancel.load() && Clock::now() < deadline) {
                int n = sceNetSend(sock, p, std::min<std::size_t>(sz, 32768), 0);
                if (n == 0) return false;
                if (n < 0) {
                    const auto err = static_cast<std::uint32_t>(*sceNetErrnoLoc());
                    if (is_retryable_net_err(err)) continue;
                    return false;
                }
                if (static_cast<std::size_t>(n) > sz) return false;
                p += n; sz -= static_cast<std::size_t>(n);
            }
            return sz == 0;
        };
        auto recv_bytes = [&](void* data, std::size_t sz) {
            using Clock = std::chrono::steady_clock;
            const auto deadline = Clock::now() + std::chrono::milliseconds(3000);
            auto p = static_cast<unsigned char*>(data);
            while (sz && !cancel.load() && Clock::now() < deadline) {
                int n = sceNetRecv(sock, p, std::min<std::size_t>(sz, 32768), 0);
                if (n == 0) return false;
                if (n < 0) {
                    const auto err = static_cast<std::uint32_t>(*sceNetErrnoLoc());
                    if (is_retryable_net_err(err)) continue;
                    return false;
                }
                if (static_cast<std::size_t>(n) > sz) return false;
                p += n; sz -= static_cast<std::size_t>(n);
            }
            return sz == 0;
        };
        if (!send_bytes(trofy_reader_elf, trofy_reader_elf_size)) { cleanup(); return false; }
        char ready[4]{};
        if (!recv_bytes(ready, 4) || std::memcmp(ready, reader_ready, 4) != 0) { cleanup(); return false; }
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
        cleanup();
        return ok;
#endif
    }
};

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
        if (!fetch_(ctx_, 0, kChunkBytes - 1, total, status, body) || (status != 200 && status != 206) || total == 0) {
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
            if (!fetch_(ctx_, cursor_, end, total, status, body) || (status != 200 && status != 206) || body.empty()) {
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
        else if (whence == 1 /* SEEK_CUR */) next = static_cast<std::int64_t>(cursor_) + offset;
        else if (whence == 2 /* SEEK_END */) next = static_cast<std::int64_t>(total_size_) + offset;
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
}

