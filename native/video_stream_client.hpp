// GPL-3.0-or-later. Read-only loopback video stream client (127.0.0.1:9021 TFV1).
// Keeps eboot.bin 100% sandboxed with zero direct filesystem imports.
#pragma once
#include "reader_protocol.hpp"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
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

    bool send_all(const void* data, std::size_t size, const std::atomic<bool>& cancel) {
        auto p = static_cast<const unsigned char*>(data);
        while (size && !cancel.load()) {
            int n = sceNetSend(socket_, p, std::min<std::size_t>(size, 32768), 0);
            if (n <= 0 || static_cast<std::size_t>(n) > size) return false;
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
                if (err == EAGAIN || err == ETIMEDOUT || err == 0x80410123u || err == 0x8041013cu) continue;
                return false;
            }
            if (static_cast<std::size_t>(n) > size) return false;
            p += n;
            size -= static_cast<std::size_t>(n);
        }
        return size == 0;
    }
#endif

public:
    ~VideoStreamClient() { close(); }

    bool open(unsigned profile, const std::string& key, const std::atomic<bool>& cancel) {
        close();
#ifndef TROFY_LOCAL_READER
        (void)profile; (void)key; (void)cancel;
        return false;
#else
        if (key.empty() || key.size() >= 160 || !key.starts_with("video/") ||
            key.find("..") != std::string::npos || key.find("//") != std::string::npos ||
            key.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789/_-.") != std::string::npos) {
            return false;
        }
        if (trofy_reader_elf_size < 64 || trofy_reader_elf_size > 6 * 1024 * 1024) return false;
        initialized_ = sceNetInit();
        pool_ = sceNetPoolCreate("trofy-video-stream", 131072, 0);
        if (pool_ < 0) { close(); return false; }
        socket_ = sceNetSocket("trofy-video", 2, 1, 6);
        if (socket_ < 0) { close(); return false; }
        for (int opt : {0x1105, 0x1106, 0x1109}) {
            int val = (opt == 0x1109) ? 300000 : 250000;
            if (sceNetSetsockopt(socket_, 0xffff, opt, &val, sizeof val) < 0) { close(); return false; }
        }
        Address addr{16, 2, 0x3d23, 0x0100007f, 0, {}};
        if (sceNetConnect(socket_, &addr, sizeof addr) < 0) { close(); return false; }
        if (!send_all(trofy_reader_elf, trofy_reader_elf_size, cancel)) { close(); return false; }
        char ready[4]{};
        if (!recv_all(ready, 4, cancel, 3000) || std::memcmp(ready, reader_ready, 4) != 0) { close(); return false; }

        const auto nonce = static_cast<std::uint64_t>(std::chrono::steady_clock::now().time_since_epoch().count()) | 1ULL;
        ReaderFrame frame{{'T', 'F', 'V', '1'}, profile, nonce, sizeof(VideoStreamOpen), 0};
        VideoStreamOpen req{};
        std::memcpy(req.key, key.data(), key.size());
        if (!send_all(&frame, sizeof frame, cancel) || !send_all(&req, sizeof req, cancel)) { close(); return false; }
        VideoStreamHeader hdr{};
        if (!recv_all(&hdr, sizeof hdr, cancel, 3000) || hdr.status != 0 || hdr.size == 0) { close(); return false; }
        file_size_ = hdr.size;
        cursor_ = 0;
        open_ = true;
        return true;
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
        if (!open_ || !dst || max_bytes <= 0 || cursor_ >= file_size_) return -1;
        const std::uint32_t want = static_cast<std::uint32_t>(
            std::min<std::uint64_t>(static_cast<std::uint64_t>(std::min(max_bytes, 512 * 1024)), file_size_ - cursor_));
        VideoStreamRead req{cursor_, want, 1};
        if (!send_all(&req, sizeof req, cancel)) return -1;
        VideoStreamHeader hdr{};
        if (!recv_all(&hdr, sizeof hdr, cancel, 5000) || hdr.status != 0 || hdr.length > want) return -1;
        if (hdr.length == 0) return -1;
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
        if (key.empty() || key.size() >= 160 || !key.starts_with("video/") ||
            key.find("..") != std::string::npos || key.find("//") != std::string::npos ||
            key.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789/_-.") != std::string::npos) {
            return false;
        }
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
            auto p = static_cast<const unsigned char*>(data);
            while (sz && !cancel.load()) {
                int n = sceNetSend(sock, p, std::min<std::size_t>(sz, 32768), 0);
                if (n <= 0 || static_cast<std::size_t>(n) > sz) return false;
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
                    if (err == EAGAIN || err == ETIMEDOUT || err == 0x80410123u || err == 0x8041013cu) continue;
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
}
