// GPL-3.0-or-later. Multi-threaded native WebM (VP9/VP8 + Opus/Vorbis) and MP4
// (H.264/AVC + AAC) decoder backed by minimal static FFmpeg + runtime libSceAudioOut.
// Zero direct file imports inside the sandboxed app: reads through VideoStreamClient (TFV1)
// or a caller-provided read/seek callback for host verification.
#pragma once
#include "artwork.hpp"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <pthread.h>
#include <string>
#include <vector>

#ifdef TROFY_HAVE_FFMPEG
extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/channel_layout.h>
#include <libavutil/imgutils.h>
#include <libavutil/opt.h>
#include <libavutil/pixfmt.h>
#include <libswresample/swresample.h>
}
#endif

#include "video_stream_client.hpp"

#ifndef TROFY_HOST_VIDEO_TEST
extern "C" {
int sceKernelLoadStartModule(const char*, std::size_t, const void*, unsigned, const void*, int*);
int sceKernelStopUnloadModule(int, std::size_t, const void*, unsigned, const void*, int*);
int sceKernelDlsym(int, const char*, void**);
int sceKernelUsleep(unsigned);
}
void trofy_clip_audio(bool active);
#endif

namespace trofy {

struct YuvFrame {
    std::vector<unsigned char> y;
    std::vector<unsigned char> u;
    std::vector<unsigned char> v;
    int width = 0;
    int height = 0;
    int stride_y = 0;
    int stride_uv = 0;
    int64_t pts_ms = 0;
    bool full_range = false;
    bool bt709 = true;
};

struct VideoProgress {
    int64_t position_ms = 0;
    int64_t duration_ms = 0;
    bool paused = false;
    bool playing = false;
    std::string error;
};

struct CustomVideoIO {
    void* ctx = nullptr;
    int (*read)(void* ctx, unsigned char* buf, int size) = nullptr;
    int64_t (*seek)(void* ctx, int64_t offset, int whence) = nullptr;
};

#ifdef TROFY_HAVE_FFMPEG
// Convert one decoded YUV420P/YUVJ420P AVFrame directly into a bounded ARGB OriginalImage
// (bilinear/box downsample when oversized) without requiring libswscale.
inline bool avframe_to_argb(const AVFrame* frame, OriginalImage& out, unsigned max_w, unsigned max_h) {
    out = {};
    if (!frame || frame->width <= 0 || frame->height <= 0 || !frame->data[0] || !frame->data[1] || !frame->data[2]) return false;
    const int sw = frame->width, sh = frame->height;
    const auto fmt = static_cast<AVPixelFormat>(frame->format);
    if (fmt != AV_PIX_FMT_YUV420P && fmt != AV_PIX_FMT_YUVJ420P && fmt != AV_PIX_FMT_YUV420P10LE) return false;
    const bool is_10bit = (fmt == AV_PIX_FMT_YUV420P10LE);
    const bool full = (fmt == AV_PIX_FMT_YUVJ420P || frame->color_range == AVCOL_RANGE_JPEG);
    const bool bt709 = (frame->colorspace == AVCOL_SPC_BT709 || (frame->colorspace == AVCOL_SPC_UNSPECIFIED && sh >= 720));

    unsigned dw = static_cast<unsigned>(sw), dh = static_cast<unsigned>(sh);
    if (dw > max_w) { dh = std::max(1u, static_cast<unsigned>((uint64_t(dh) * max_w + dw / 2) / dw)); dw = max_w; }
    if (dh > max_h) { dw = std::max(1u, static_cast<unsigned>((uint64_t(dw) * max_h + dh / 2) / dh)); dh = max_h; }
    out.width = dw;
    out.height = dh;
    out.opaque = true;
    out.argb.resize(static_cast<std::size_t>(dw) * dh);

    auto clamp_u8 = [](int v) -> unsigned { return static_cast<unsigned>(v < 0 ? 0 : (v > 255 ? 255 : v)); };
    auto sample = [is_10bit](const unsigned char* plane, int stride, int x, int y) -> int {
        if (!is_10bit) return plane[y * stride + x];
        const auto* row = reinterpret_cast<const uint16_t*>(plane + y * stride);
        return static_cast<int>(row[x] >> 2);
    };

    for (unsigned y = 0; y < dh; ++y) {
        const int sy = std::min(sh - 1, static_cast<int>((uint64_t(y) * sh) / dh));
        const int sy_uv = sy >> 1;
        uint32_t* dst = out.argb.data() + static_cast<std::size_t>(y) * dw;
        for (unsigned x = 0; x < dw; ++x) {
            const int sx = std::min(sw - 1, static_cast<int>((uint64_t(x) * sw) / dw));
            const int sx_uv = sx >> 1;
            int Y = sample(frame->data[0], frame->linesize[0], sx, sy);
            int U = sample(frame->data[1], frame->linesize[1], sx_uv, sy_uv) - 128;
            int V = sample(frame->data[2], frame->linesize[2], sx_uv, sy_uv) - 128;
            float yf = full ? static_cast<float>(Y) : (static_cast<float>(Y - 16) * (255.0f / 219.0f));
            float uf = full ? static_cast<float>(U) : (static_cast<float>(U) * (255.0f / 224.0f));
            float vf = full ? static_cast<float>(V) : (static_cast<float>(V) * (255.0f / 224.0f));
            int r, g, b;
            if (bt709) {
                r = static_cast<int>(yf + 1.5748f * vf + 0.5f);
                g = static_cast<int>(yf - 0.1873f * uf - 0.4681f * vf + 0.5f);
                b = static_cast<int>(yf + 1.8556f * uf + 0.5f);
            } else {
                r = static_cast<int>(yf + 1.4020f * vf + 0.5f);
                g = static_cast<int>(yf - 0.3441f * uf - 0.7141f * vf + 0.5f);
                b = static_cast<int>(yf + 1.7720f * uf + 0.5f);
            }
            dst[x] = 0xFF000000u | (clamp_u8(r) << 16) | (clamp_u8(g) << 8) | clamp_u8(b);
        }
    }
    return true;
}

inline bool extract_video_keyframe_io(CustomVideoIO io, OriginalImage& out, unsigned max_w = thumb_cache_max_w, unsigned max_h = thumb_cache_max_h) {
    out = {};
    if (!io.read) return false;
    constexpr int io_buf_size = 256 * 1024;
    auto* io_buf = static_cast<unsigned char*>(av_malloc(io_buf_size));
    if (!io_buf) return false;
    AVIOContext* avio = avio_alloc_context(io_buf, io_buf_size, 0, &io,
        [](void* opaque, uint8_t* buf, int size) -> int {
            auto* c = static_cast<CustomVideoIO*>(opaque);
            int n = c->read(c->ctx, buf, size);
            return n > 0 ? n : AVERROR_EOF;
        },
        nullptr,
        io.seek ? [](void* opaque, int64_t offset, int whence) -> int64_t {
            auto* c = static_cast<CustomVideoIO*>(opaque);
            return c->seek(c->ctx, offset, whence);
        } : nullptr);
    if (!avio) { av_free(io_buf); return false; }

    AVFormatContext* fmt = avformat_alloc_context();
    if (!fmt) { avio_context_free(&avio); return false; }
    fmt->pb = avio;
    fmt->flags |= AVFMT_FLAG_CUSTOM_IO;

    bool ok = false;
    AVCodecContext* vctx = nullptr;
    AVPacket* pkt = av_packet_alloc();
    AVFrame* frame = av_frame_alloc();
    if (pkt && frame && avformat_open_input(&fmt, nullptr, nullptr, nullptr) == 0 &&
        avformat_find_stream_info(fmt, nullptr) >= 0) {
        int vidx = av_find_best_stream(fmt, AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
        if (vidx >= 0) {
            const AVCodecParameters* par = fmt->streams[vidx]->codecpar;
            const AVCodec* dec = avcodec_find_decoder(par->codec_id);
            if (dec) {
                vctx = avcodec_alloc_context3(dec);
                if (vctx && avcodec_parameters_to_context(vctx, par) == 0) {
                    vctx->thread_count = 4;
                    vctx->thread_type = FF_THREAD_FRAME | FF_THREAD_SLICE;
                    if (avcodec_open2(vctx, dec, nullptr) == 0) {
                        // Seek briefly to ~10% of duration if possible to avoid black intro frames.
                        if (fmt->duration > 2 * AV_TIME_BASE) {
                            int64_t target = std::min<int64_t>(fmt->duration / 10, 5 * AV_TIME_BASE);
                            (void)av_seek_frame(fmt, -1, target, AVSEEK_FLAG_BACKWARD);
                        }
                        int reads = 0;
                        while (reads++ < 180 && av_read_frame(fmt, pkt) >= 0) {
                            if (pkt->stream_index == vidx) {
                                if (avcodec_send_packet(vctx, pkt) == 0) {
                                    if (avcodec_receive_frame(vctx, frame) == 0) {
                                        ok = avframe_to_argb(frame, out, max_w, max_h);
                                        av_packet_unref(pkt);
                                        break;
                                    }
                                }
                            }
                            av_packet_unref(pkt);
                        }
                    }
                }
            }
        }
    }
    if (frame) av_frame_free(&frame);
    if (pkt) av_packet_free(&pkt);
    if (vctx) avcodec_free_context(&vctx);
    if (fmt) avformat_close_input(&fmt);
    if (avio) avio_context_free(&avio);
    return ok;
}
#endif

class NativeVideoPlayer {
    static constexpr std::size_t kMaxQueuedFrames = 4;
    static constexpr std::size_t kAudioGrainFrames = 1024;
    static constexpr std::size_t kAudioRingSamples = 48000 * 2 * 2; // 2 seconds stereo S16LE

    VideoStreamClient stream_;
    CustomVideoIO custom_io_{};
    bool use_custom_io_ = false;
    unsigned profile_ = 0;

    pthread_t thread_{};
    bool thread_started_ = false;
    std::atomic<bool> closing_{false};
    std::atomic<bool> paused_{false};
    std::atomic<bool> running_{false};
    std::atomic<int64_t> seek_request_ms_{-1};
    std::atomic<int64_t> position_ms_{0};
    std::atomic<int64_t> duration_ms_{0};
    std::atomic<int64_t> audio_played_samples_{0};
    std::atomic<int64_t> audio_base_pts_ms_{0};
    std::atomic<bool> audio_active_{false};

    mutable std::mutex mutex_;
    std::string error_;
    std::vector<YuvFrame> frame_queue_;
    std::vector<int16_t> audio_ring_;
    std::size_t audio_read_ = 0;
    std::size_t audio_write_ = 0;
    std::size_t audio_count_ = 0;

#ifndef TROFY_HOST_VIDEO_TEST
    int audio_mod_ = -1;
    int audio_port_ = -1;
    bool owns_audio_ = false;
    int (*audio_init_)() = nullptr;
    int (*audio_open_)(int, int, int, unsigned, unsigned, unsigned) = nullptr;
    int (*audio_output_)(int, const void*) = nullptr;
    int (*audio_close_)(int) = nullptr;

    template<class T>
    static bool load_sym(int mod, const char* name, T& fn) {
        void* addr = nullptr;
        if (sceKernelDlsym(mod, name, &addr) || !addr) return false;
        fn = reinterpret_cast<T>(addr);
        return true;
    }

    bool init_audio() {
        audio_mod_ = sceKernelLoadStartModule("/system/common/lib/libSceAudioOut.sprx", 0, nullptr, 0, nullptr, nullptr);
        if (audio_mod_ < 0) return false;
        if (!load_sym(audio_mod_, "sceAudioOutInit", audio_init_) ||
            !load_sym(audio_mod_, "sceAudioOutOpen", audio_open_) ||
            !load_sym(audio_mod_, "sceAudioOutOutput", audio_output_) ||
            !load_sym(audio_mod_, "sceAudioOutClose", audio_close_)) {
            release_audio();
            return false;
        }
        const int rc = audio_init_();
        if (rc && static_cast<unsigned>(rc) != 0x8026000eu) {
            release_audio();
            return false;
        }
        audio_port_ = audio_open_(0xff, 0, 0, kAudioGrainFrames, 48000, 1);
        if (audio_port_ < 0) {
            release_audio();
            return false;
        }
        trofy_clip_audio(true);
        owns_audio_ = true;
        audio_active_.store(true);
        return true;
    }

    void release_audio() {
        audio_active_.store(false);
        if (audio_port_ >= 0 && audio_close_) { audio_close_(audio_port_); audio_port_ = -1; }
        if (audio_mod_ >= 0) { sceKernelStopUnloadModule(audio_mod_, 0, nullptr, 0, nullptr, nullptr); audio_mod_ = -1; }
        audio_init_ = nullptr;
        audio_open_ = nullptr;
        audio_output_ = nullptr;
        audio_close_ = nullptr;
        if (owns_audio_) { trofy_clip_audio(false); owns_audio_ = false; }
    }
#else
    bool init_audio() { return false; }
    void release_audio() {}
#endif

    void set_error(const std::string& msg) {
        std::lock_guard<std::mutex> lock(mutex_);
        error_ = msg;
    }

    void clear_queues() {
        std::lock_guard<std::mutex> lock(mutex_);
        frame_queue_.clear();
        audio_read_ = 0;
        audio_write_ = 0;
        audio_count_ = 0;
    }

    void push_audio(const int16_t* samples, std::size_t count) {
        std::lock_guard<std::mutex> lock(mutex_);
        if (audio_ring_.empty()) audio_ring_.resize(kAudioRingSamples, 0);
        for (std::size_t i = 0; i < count; ++i) {
            if (audio_count_ == kAudioRingSamples) break;
            audio_ring_[audio_write_] = samples[i];
            audio_write_ = (audio_write_ + 1) % kAudioRingSamples;
            audio_count_++;
        }
    }

    bool pop_audio_grain(int16_t* dst) {
        constexpr std::size_t need = kAudioGrainFrames * 2;
        std::lock_guard<std::mutex> lock(mutex_);
        if (audio_count_ < need) return false;
        for (std::size_t i = 0; i < need; ++i) {
            dst[i] = audio_ring_[audio_read_];
            audio_read_ = (audio_read_ + 1) % kAudioRingSamples;
        }
        audio_count_ -= need;
        return true;
    }

    int io_read(unsigned char* buf, int size) {
        if (closing_.load()) return -1;
        return use_custom_io_ ? custom_io_.read(custom_io_.ctx, buf, size) : stream_.read(buf, size, closing_);
    }

    int64_t io_seek(int64_t offset, int whence) {
        return use_custom_io_ ? (custom_io_.seek ? custom_io_.seek(custom_io_.ctx, offset, whence) : -1)
                              : stream_.seek(offset, whence);
    }

#ifdef TROFY_HAVE_FFMPEG
    static bool copy_yuv_frame(const AVFrame* src, YuvFrame& dst, const AVRational& tb) {
        if (!src || src->width <= 0 || src->height <= 0) return false;
        const auto fmt = static_cast<AVPixelFormat>(src->format);
        const bool is_10bit = (fmt == AV_PIX_FMT_YUV420P10LE);
        if (fmt != AV_PIX_FMT_YUV420P && fmt != AV_PIX_FMT_YUVJ420P && !is_10bit) return false;
        const int w = src->width & ~1;
        const int h = src->height & ~1;
        if (w <= 0 || h <= 0 || w > 4096 || h > 2160) return false;
        const int cw = w / 2, ch = h / 2;
        dst.width = w;
        dst.height = h;
        dst.stride_y = w;
        dst.stride_uv = cw;
        dst.full_range = (fmt == AV_PIX_FMT_YUVJ420P || src->color_range == AVCOL_RANGE_JPEG);
        dst.bt709 = (src->colorspace == AVCOL_SPC_BT709 || (src->colorspace == AVCOL_SPC_UNSPECIFIED && h >= 720));
        dst.pts_ms = (src->best_effort_timestamp != AV_NOPTS_VALUE)
            ? static_cast<int64_t>(av_rescale_q(src->best_effort_timestamp, tb, AVRational{1, 1000}))
            : 0;
        dst.y.resize(static_cast<std::size_t>(w) * h);
        dst.u.resize(static_cast<std::size_t>(cw) * ch);
        dst.v.resize(static_cast<std::size_t>(cw) * ch);
        if (!is_10bit) {
            for (int r = 0; r < h; ++r) std::memcpy(dst.y.data() + r * w, src->data[0] + r * src->linesize[0], w);
            for (int r = 0; r < ch; ++r) {
                std::memcpy(dst.u.data() + r * cw, src->data[1] + r * src->linesize[1], cw);
                std::memcpy(dst.v.data() + r * cw, src->data[2] + r * src->linesize[2], cw);
            }
        } else {
            for (int r = 0; r < h; ++r) {
                const auto* srow = reinterpret_cast<const uint16_t*>(src->data[0] + r * src->linesize[0]);
                for (int c = 0; c < w; ++c) dst.y[r * w + c] = static_cast<unsigned char>(srow[c] >> 2);
            }
            for (int r = 0; r < ch; ++r) {
                const auto* su = reinterpret_cast<const uint16_t*>(src->data[1] + r * src->linesize[1]);
                const auto* sv = reinterpret_cast<const uint16_t*>(src->data[2] + r * src->linesize[2]);
                for (int c = 0; c < cw; ++c) {
                    dst.u[r * cw + c] = static_cast<unsigned char>(su[c] >> 2);
                    dst.v[r * cw + c] = static_cast<unsigned char>(sv[c] >> 2);
                }
            }
        }
        return true;
    }

    static void* decode_entry(void* arg) {
        static_cast<NativeVideoPlayer*>(arg)->decode_loop();
        return nullptr;
    }

    void decode_loop() {
        constexpr int io_buf_size = 256 * 1024;
        auto* io_buf = static_cast<unsigned char*>(av_malloc(io_buf_size));
        if (!io_buf) { set_error("Out of memory"); running_.store(false); return; }
        AVIOContext* avio = avio_alloc_context(io_buf, io_buf_size, 0, this,
            [](void* opaque, uint8_t* buf, int size) -> int {
                int n = static_cast<NativeVideoPlayer*>(opaque)->io_read(buf, size);
                return n > 0 ? n : AVERROR_EOF;
            },
            nullptr,
            [](void* opaque, int64_t offset, int whence) -> int64_t {
                return static_cast<NativeVideoPlayer*>(opaque)->io_seek(offset, whence);
            });
        if (!avio) { av_free(io_buf); set_error("IO init failed"); running_.store(false); return; }

        AVFormatContext* fmt = avformat_alloc_context();
        if (!fmt) { avio_context_free(&avio); set_error("Format init failed"); running_.store(false); return; }
        fmt->pb = avio;
        fmt->flags |= AVFMT_FLAG_CUSTOM_IO;

        AVCodecContext* vctx = nullptr;
        AVCodecContext* actx = nullptr;
        SwrContext* swr = nullptr;
        AVPacket* pkt = av_packet_alloc();
        AVFrame* vframe = av_frame_alloc();
        AVFrame* aframe = av_frame_alloc();

        auto cleanup = [&] {
            if (aframe) av_frame_free(&aframe);
            if (vframe) av_frame_free(&vframe);
            if (pkt) av_packet_free(&pkt);
            if (swr) swr_free(&swr);
            if (actx) avcodec_free_context(&actx);
            if (vctx) avcodec_free_context(&vctx);
            if (fmt) avformat_close_input(&fmt);
            if (avio) avio_context_free(&avio);
        };

        if (!pkt || !vframe || !aframe ||
            avformat_open_input(&fmt, nullptr, nullptr, nullptr) != 0 ||
            avformat_find_stream_info(fmt, nullptr) < 0) {
            set_error("Unsupported or unreadable container");
            cleanup();
            running_.store(false);
            return;
        }

        if (fmt->duration > 0) duration_ms_.store(fmt->duration / 1000);
        const int vidx = av_find_best_stream(fmt, AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
        const int aidx = av_find_best_stream(fmt, AVMEDIA_TYPE_AUDIO, -1, -1, nullptr, 0);
        if (vidx < 0) {
            set_error("No video track");
            cleanup();
            running_.store(false);
            return;
        }

        const AVCodec* vdec = avcodec_find_decoder(fmt->streams[vidx]->codecpar->codec_id);
        if (!vdec || !(vctx = avcodec_alloc_context3(vdec)) ||
            avcodec_parameters_to_context(vctx, fmt->streams[vidx]->codecpar) != 0) {
            set_error("Unsupported video codec");
            cleanup();
            running_.store(false);
            return;
        }
        // PS5 8-core Zen 2: multi-threaded frame + slice decode.
        vctx->thread_count = 6;
        vctx->thread_type = FF_THREAD_FRAME | FF_THREAD_SLICE;
        if (avcodec_open2(vctx, vdec, nullptr) != 0) {
            set_error("Video decoder init failed");
            cleanup();
            running_.store(false);
            return;
        }

        // Audio is optional: gracefully fall back to silent video if codec/audio init fails.
        bool has_audio = false;
        if (aidx >= 0) {
            const AVCodec* adec = avcodec_find_decoder(fmt->streams[aidx]->codecpar->codec_id);
            if (adec && (actx = avcodec_alloc_context3(adec)) &&
                avcodec_parameters_to_context(actx, fmt->streams[aidx]->codecpar) == 0 &&
                avcodec_open2(actx, adec, nullptr) == 0) {
                AVChannelLayout out_layout = AV_CHANNEL_LAYOUT_STEREO;
                if (swr_alloc_set_opts2(&swr, &out_layout, AV_SAMPLE_FMT_S16, 48000,
                                        &actx->ch_layout, actx->sample_fmt, actx->sample_rate, 0, nullptr) == 0 &&
                    swr_init(swr) == 0) {
                    has_audio = true;
                    (void)init_audio();
                }
            }
        }

        const AVRational vtb = fmt->streams[vidx]->time_base;
        const AVRational atb = (aidx >= 0) ? fmt->streams[aidx]->time_base : AVRational{1, 1000};
        auto start_clock = std::chrono::steady_clock::now();
        int64_t paused_offset_ms = 0;
        bool was_paused = false;
        auto pause_begin = start_clock;
        int64_t base_pts_ms = 0;
        bool got_first_pts = false;
        bool eof = false;
        alignas(64) int16_t audio_grain[kAudioGrainFrames * 2];
        std::vector<int16_t> resample_buf;

        while (!closing_.load()) {
            const int64_t seek_ms = seek_request_ms_.exchange(-1);
            if (seek_ms >= 0) {
                const int64_t target_ts = seek_ms * (AV_TIME_BASE / 1000);
                (void)av_seek_frame(fmt, -1, target_ts, AVSEEK_FLAG_BACKWARD);
                avcodec_flush_buffers(vctx);
                if (actx) avcodec_flush_buffers(actx);
                clear_queues();
                eof = false;
                base_pts_ms = seek_ms;
                audio_base_pts_ms_.store(seek_ms);
                audio_played_samples_.store(0);
                position_ms_.store(seek_ms);
                start_clock = std::chrono::steady_clock::now();
                paused_offset_ms = 0;
                pause_begin = start_clock;
                got_first_pts = true;
            }

            const bool is_paused = paused_.load();
            if (is_paused != was_paused) {
                if (is_paused) pause_begin = std::chrono::steady_clock::now();
                else paused_offset_ms += std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - pause_begin).count();
                was_paused = is_paused;
            }

            if (is_paused) {
#ifndef TROFY_HOST_VIDEO_TEST
                sceKernelUsleep(10000);
#endif
                continue;
            }

            // Pump audio grain when audio hardware port is active.
#ifndef TROFY_HOST_VIDEO_TEST
            if (audio_active_.load() && audio_port_ >= 0 && audio_output_) {
                if (pop_audio_grain(audio_grain)) {
                    if (audio_output_(audio_port_, audio_grain) < 0) release_audio();
                    else audio_played_samples_.fetch_add(static_cast<int64_t>(kAudioGrainFrames));
                }
            }
#else
            (void)audio_grain;
#endif

            std::size_t qlen = 0;
            {
                std::lock_guard<std::mutex> lock(mutex_);
                qlen = frame_queue_.size();
            }
            if (qlen >= kMaxQueuedFrames) {
#ifndef TROFY_HOST_VIDEO_TEST
                sceKernelUsleep(4000);
#endif
                continue;
            }
            if (eof) {
                if (qlen == 0) break;
#ifndef TROFY_HOST_VIDEO_TEST
                sceKernelUsleep(8000);
#endif
                continue;
            }

            if (av_read_frame(fmt, pkt) < 0) {
                eof = true;
                (void)avcodec_send_packet(vctx, nullptr);
                while (avcodec_receive_frame(vctx, vframe) == 0 && !closing_.load()) {
                    YuvFrame yf;
                    if (copy_yuv_frame(vframe, yf, vtb)) {
                        std::lock_guard<std::mutex> lock(mutex_);
                        if (frame_queue_.size() < kMaxQueuedFrames) frame_queue_.push_back(std::move(yf));
                    }
                }
                continue;
            }

            if (pkt->stream_index == vidx) {
                if (avcodec_send_packet(vctx, pkt) == 0) {
                    while (avcodec_receive_frame(vctx, vframe) == 0 && !closing_.load()) {
                        YuvFrame yf;
                        if (copy_yuv_frame(vframe, yf, vtb)) {
                            if (!got_first_pts) {
                                got_first_pts = true;
                                base_pts_ms = yf.pts_ms;
                                audio_base_pts_ms_.store(yf.pts_ms);
                                start_clock = std::chrono::steady_clock::now();
                            }
                            std::lock_guard<std::mutex> lock(mutex_);
                            if (frame_queue_.size() < kMaxQueuedFrames) frame_queue_.push_back(std::move(yf));
                        }
                    }
                }
            } else if (has_audio && pkt->stream_index == aidx && actx && swr) {
                if (avcodec_send_packet(actx, pkt) == 0) {
                    while (avcodec_receive_frame(actx, aframe) == 0 && !closing_.load()) {
                        if (!got_first_pts && aframe->best_effort_timestamp != AV_NOPTS_VALUE) {
                            audio_base_pts_ms_.store(static_cast<int64_t>(av_rescale_q(aframe->best_effort_timestamp, atb, AVRational{1, 1000})));
                        }
                        const int out_samples = swr_get_out_samples(swr, aframe->nb_samples);
                        if (out_samples > 0) {
                            resample_buf.resize(static_cast<std::size_t>(out_samples) * 2);
                            uint8_t* out_ptr = reinterpret_cast<uint8_t*>(resample_buf.data());
                            const int converted = swr_convert(swr, &out_ptr, out_samples,
                                const_cast<const uint8_t**>(aframe->data), aframe->nb_samples);
                            if (converted > 0) push_audio(resample_buf.data(), static_cast<std::size_t>(converted) * 2);
                        }
                    }
                }
            }
            av_packet_unref(pkt);

            // Track clock position cleanly using audio playback when available.
            if (audio_active_.load()) {
                position_ms_.store(audio_base_pts_ms_.load() + (audio_played_samples_.load() * 1000) / 48000);
            } else {
                const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start_clock).count() - paused_offset_ms;
                position_ms_.store(base_pts_ms + std::max<int64_t>(0, elapsed));
            }
        }

        release_audio();
        cleanup();
        running_.store(false);
    }
#endif

public:
    bool open(unsigned profile, const std::string& key) {
        shutdown();
#ifndef TROFY_HAVE_FFMPEG
        (void)profile; (void)key;
        set_error("Native video decoder not linked");
        return false;
#else
        if (!key.starts_with("video/") || key.size() >= 160 ||
            (!key.ends_with(".webm") && !key.ends_with(".WEBM") && !key.ends_with(".mp4") && !key.ends_with(".MP4"))) {
            set_error("Unsupported clip format");
            return false;
        }
        profile_ = profile;
        use_custom_io_ = false;
        if (!stream_.open(profile_, key, closing_)) {
            set_error("Unable to open clip stream");
            return false;
        }
        closing_.store(false);
        paused_.store(false);
        seek_request_ms_.store(-1);
        position_ms_.store(0);
        duration_ms_.store(0);
        audio_played_samples_.store(0);
        audio_base_pts_ms_.store(0);
        set_error("");
        running_.store(true);
        pthread_attr_t attr;
        int rc = pthread_attr_init(&attr);
        if (!rc) {
            (void)pthread_attr_setstacksize(&attr, 2 * 1024 * 1024);
            rc = pthread_create(&thread_, &attr, decode_entry, this);
            pthread_attr_destroy(&attr);
        }
        if (rc) {
            running_.store(false);
            stream_.close();
            set_error("Video thread creation failed");
            return false;
        }
        thread_started_ = true;
        return true;
#endif
    }

    bool open_custom(CustomVideoIO io) {
        shutdown();
#ifndef TROFY_HAVE_FFMPEG
        (void)io;
        set_error("Native video decoder not linked");
        return false;
#else
        if (!io.read) return false;
        custom_io_ = io;
        use_custom_io_ = true;
        closing_.store(false);
        paused_.store(false);
        seek_request_ms_.store(-1);
        position_ms_.store(0);
        duration_ms_.store(0);
        audio_played_samples_.store(0);
        audio_base_pts_ms_.store(0);
        set_error("");
        running_.store(true);
        pthread_attr_t attr;
        int rc = pthread_attr_init(&attr);
        if (!rc) {
            (void)pthread_attr_setstacksize(&attr, 2 * 1024 * 1024);
            rc = pthread_create(&thread_, &attr, decode_entry, this);
            pthread_attr_destroy(&attr);
        }
        if (rc) {
            running_.store(false);
            set_error("Video thread creation failed");
            return false;
        }
        thread_started_ = true;
        return true;
#endif
    }

    bool running() const { return running_.load(); }
    bool paused() const { return paused_.load(); }

    bool next_frame(YuvFrame& out) {
        if (!running_.load() || paused_.load()) return false;
        std::lock_guard<std::mutex> lock(mutex_);
        if (frame_queue_.empty()) return false;
        const int64_t clock_ms = position_ms_.load();
        if (frame_queue_.front().pts_ms > clock_ms + 30 && frame_queue_.size() < kMaxQueuedFrames) return false;
        out = std::move(frame_queue_.front());
        frame_queue_.erase(frame_queue_.begin());
        return true;
    }

    void command(const std::string& action) {
        if (action == "stop") { shutdown(); return; }
        if (!running_.load()) return;
        if (action == "pause") paused_.store(true);
        else if (action == "resume") paused_.store(false);
        else if (action == "rewind") {
            const int64_t cur = position_ms_.load();
            seek_request_ms_.store(std::max<int64_t>(0, cur - 10000));
        } else if (action == "forward") {
            const int64_t cur = position_ms_.load();
            const int64_t dur = duration_ms_.load();
            const int64_t tgt = cur + 10000;
            seek_request_ms_.store(dur > 0 ? std::min(tgt, dur) : tgt);
        }
    }

    VideoProgress progress() const {
        VideoProgress p;
        p.position_ms = position_ms_.load();
        p.duration_ms = duration_ms_.load();
        p.paused = paused_.load();
        p.playing = running_.load();
        std::lock_guard<std::mutex> lock(mutex_);
        p.error = error_;
        return p;
    }

    void shutdown() {
        closing_.store(true);
        if (thread_started_) {
            pthread_join(thread_, nullptr);
            thread_started_ = false;
        }
        stream_.close();
        release_audio();
        clear_queues();
        running_.store(false);
        paused_.store(false);
    }

    ~NativeVideoPlayer() { shutdown(); }
};

} // namespace trofy
