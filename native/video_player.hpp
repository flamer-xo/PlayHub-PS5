// GPL-3.0-or-later. Multi-threaded native WebM (VP9/VP8 + Opus/Vorbis) and MP4
// (H.264/AVC + AAC) decoder backed by minimal static FFmpeg + runtime libSceAudioOut.
// Zero direct file imports inside the sandboxed app: reads through VideoStreamClient (TFV1)
// or a caller-provided read/seek callback for host verification.
#pragma once
#include "artwork.hpp"
#include "video_pacing.hpp"
#include <algorithm>
#include <atomic>
#include <array>
#include <memory>
#include <span>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <mutex>
#include <pthread.h>
#ifdef PROSPERO
#include <pthread_np.h>
#endif
#include <string>
#include <vector>

#ifdef TROFY_HAVE_FFMPEG
extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/channel_layout.h>
#include <libavutil/error.h>
#include <libavutil/imgutils.h>
#include <libavutil/opt.h>
#include <libavutil/pixdesc.h>
#include <libavutil/pixfmt.h>
#include <libswresample/swresample.h>
#include <libswscale/swscale.h>
}
#endif

#include "video_stream_client.hpp"
#include "video_read_ahead.hpp"

#ifndef TROFY_HOST_VIDEO_TEST
extern "C" {
int sceAudioOutInit(void);
int sceAudioOutOpen(int user, int type, int index, unsigned grain_frames,
                    unsigned frequency, unsigned format);
int sceAudioOutSetVolume(int handle, int flag, const int* vol);
int sceAudioOutOutput(int handle, const void* samples);
int sceAudioOutClose(int handle);
int sceKernelUsleep(unsigned);
}
void trofy_clip_audio(bool active);
#endif

namespace trofy {

enum class AudioStage : uint8_t {
    None,
    Init,
    Open,
    Vol,
    Thread,
    Out,
    Codec,
    Resample,
    Ring,
};

inline const char* audio_stage_name(AudioStage stage) {
    switch (stage) {
        case AudioStage::Init: return "init";
        case AudioStage::Open: return "open";
        case AudioStage::Vol: return "vol";
        case AudioStage::Thread: return "thread";
        case AudioStage::Out: return "out";
        case AudioStage::Codec: return "codec";
        case AudioStage::Resample: return "swr";
        case AudioStage::Ring: return "ring";
        case AudioStage::None: break;
    }
    return "unknown";
}

inline std::string format_audio_status(AudioStage stage, int error, bool submitted) {
    if (error != 0) {
        char buf[64]{};
        std::snprintf(buf, sizeof buf, "aud:err:%s:0x%08x",
                      audio_stage_name(stage), static_cast<unsigned>(error));
        return buf;
    }
    return submitted ? "aud:ok" : "aud:none";
}

constexpr int64_t clip_time(int64_t ms, int64_t duration) {
    return std::max<int64_t>(0, duration > 0 ? std::min(ms,duration) : ms);
}
struct ClipTimeline {
    int64_t base_ms;
    constexpr int64_t relative(int64_t pts) const { return std::max<int64_t>(0,pts-base_ms); }
    constexpr int64_t target(int64_t request, int64_t duration) const {
        return base_ms+clip_time(request,duration);
    }
};
constexpr int visible_height(int w, int h, bool vp9) {
    if(w==3840 && h==2176)return 2160;
    return vp9 && w==1920 && h==1088 ? 1080 : h;
}

// colorspace: 0=BT.601, 1=BT.709, 2=BT.2020 NCL
// transfer:   0=SDR (BT.709/sRGB), 1=PQ (SMPTE ST 2084), 2=HLG (ARIB STD-B67)
struct YuvFrame {
    int coded_width = 0, coded_height = 0;
#ifdef TROFY_HAVE_FFMPEG
    struct FreeFrame { void operator()(AVFrame* frame) const { av_frame_free(&frame); } };
    std::unique_ptr<AVFrame,FreeFrame> owner;
#endif
    std::span<const unsigned char> y,u,v;
    int width = 0;
    int height = 0;
    int stride_y = 0;   // in pixels
    int stride_uv = 0;  // in pixels
    int bit_depth = 8;  // 8, 10, or 12
    int colorspace = 1; // 0=BT.601, 1=BT.709, 2=BT.2020
    int transfer = 0;   // 0=SDR, 1=PQ, 2=HLG
    int64_t pts_ms = 0;
    bool full_range = false;
    bool bt709 = true;
    bool chroma_left = true;
};

// Each row starts on a uint boundary. The shader uses the same word pitch.
// Copy directly into mapped GPU storage, excluding decoder stride and bottom padding.
struct VideoLayout {
    int bytes, yPitch, uvPitch, uOffset, vOffset, size;
    explicit VideoLayout(const YuvFrame& f)
        : bytes(f.bit_depth>8?2:1), yPitch((f.width*bytes+3)/4),
          uvPitch((f.width/2*bytes+3)/4), uOffset(yPitch*f.height),
          vOffset(uOffset+uvPitch*(f.height/2)), size(4*(vOffset+uvPitch*(f.height/2))) {}
    void write(void* mapping,const YuvFrame& f) const {
        auto copy=[&](int offset,int pitch,auto data,int stride,int w,int h){
            auto* dst=static_cast<unsigned char*>(mapping)+4*offset;
            if(stride==w && pitch*4==w*bytes){
                std::memcpy(dst,data.data(),size_t(h)*pitch*4);
                return;
            }
            for(int row=0;row<h;++row)
                std::memcpy(dst+row*pitch*4,data.data()+row*stride*bytes,w*bytes);
        };
        copy(0,yPitch,f.y,f.stride_y,f.width,f.height);
        copy(uOffset,uvPitch,f.u,f.stride_uv,f.width/2,f.height/2);
        copy(vOffset,uvPitch,f.v,f.stride_uv,f.width/2,f.height/2);
    }
};

inline const unsigned char* pack_plane(std::vector<unsigned char>& scratch,
        std::span<const unsigned char> data, int w, int h, int stride, int bpp) {
    if (stride == w) return data.data();
    const size_t row = size_t(w)*bpp;
    scratch.resize(row*h);
    for (int i=0; i<h; ++i)
        std::memcpy(scratch.data()+i*row,data.data()+size_t(i)*stride*bpp,row);
    return scratch.data();
}
enum class Presentation { Wait, Show, Drop };
constexpr Presentation presentation(int64_t pts, int64_t clock) {
    return pts>clock ? Presentation::Wait : clock-pts>40 ? Presentation::Drop : Presentation::Show;
}
constexpr bool skip_nonref(int64_t pts,int64_t clock) { return clock-pts>150; }

constexpr std::size_t max_queued_frames_for(int width, int height, int bit_depth) {
    return (int64_t(width) * height > 1920 * 1088 || bit_depth > 8) ? 3u : 8u;
}

struct VideoProgress {
    int64_t position_ms = 0;
    int64_t duration_ms = 0;
    bool paused = false;
    bool playing = false;
    bool seeking = false;
    std::string error;
};

struct VideoDiagnostics {
    std::string audio_status="aud:none";
    StageAverage decode;
    StageAverage io_read;
    int actual_fps=0, target_fps=0;
    int active_thread_type=0, thread_count=0, has_b_frames=0;
    uint64_t avio_seeks=0;
    uint64_t dropped_frames=0;
    int64_t sync_ms=0;
    int64_t decoded_video_frames = 0;
    int64_t decoded_audio_samples = 0;
    int width = 0;
    int height = 0;
    int bit_depth = 0;
    int colorspace = 0;
    int transfer = 0;
    std::string pix_fmt;
    std::string video_codec;
    std::string audio_codec;
    std::string error;
};

struct CustomVideoIO {
    void* ctx = nullptr;
    int (*read)(void* ctx, unsigned char* buf, int size) = nullptr;
    int64_t (*seek)(void* ctx, int64_t offset, int whence) = nullptr;
};

inline float clamp01(float v) { return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v); }

inline float pq_eotf(float v) {
    constexpr float m1 = 2610.0f / 16384.0f;
    constexpr float m2 = (2523.0f / 4096.0f) * 128.0f;
    constexpr float c1 = 3424.0f / 4096.0f;
    constexpr float c2 = (2413.0f / 4096.0f) * 32.0f;
    constexpr float c3 = (2392.0f / 4096.0f) * 32.0f;
    const float p = std::pow(clamp01(v), 1.0f / m2);
    const float num = std::max(0.0f, p - c1);
    const float den = c2 - c3 * p;
    return den > 1e-6f ? std::pow(num / den, 1.0f / m1) * 10000.0f : 0.0f; // nits
}

inline float hlg_inv_oetf(float e) {
    e = clamp01(e);
    constexpr float a = 0.17883277f, b = 1.0f - 4.0f * a, c = 0.55991073f;
    return e <= 0.5f ? (e * e) / 3.0f : (std::exp((e - c) / a) + b) / 12.0f;
}

inline float srgb_oetf(float lin) {
    lin = clamp01(lin);
    return lin <= 0.0031308f ? lin * 12.92f : 1.055f * std::pow(lin, 1.0f / 2.4f) - 0.055f;
}

inline void bt2020_to_bt709(float& r, float& g, float& b) {
    const float r7 = 1.6605f * r - 0.5876f * g - 0.0728f * b;
    const float g7 = -0.1246f * r + 1.1329f * g - 0.0083f * b;
    const float b7 = -0.0182f * r - 0.1006f * g + 1.1187f * b;
    r = r7; g = g7; b = b7;
}

inline void gamut_compress_negatives(float& r, float& g, float& b) {
    const float luma = std::max(0.2126f * r + 0.7152f * g + 0.0722f * b, 0.0f);
    const float min_c = std::min({r, g, b});
    if (min_c < 0.0f && luma > min_c) {
        const float t = luma / (luma - min_c);
        r = luma + (r - luma) * t;
        g = luma + (g - luma) * t;
        b = luma + (b - luma) * t;
    }
    r = std::max(r, 0.0f);
    g = std::max(g, 0.0f);
    b = std::max(b, 0.0f);
}

inline void tone_map_hdr_filmic(float& r, float& g, float& b) {
    gamut_compress_negatives(r, g, b);
    const float lum = std::max(0.2126f * r + 0.7152f * g + 0.0722f * b, 1e-6f);
    const float x = lum * 0.70f;
    constexpr float knee = 0.45f, peak = 14.0f;
    float tm = x;
    if (x > knee) {
        const float t = x - knee;
        constexpr float k = 1.0f - knee;
        constexpr float p = peak - knee;
        constexpr float coeff = (p - k) / (k * p);
        tm = std::min(knee + t / (1.0f + t * coeff), 1.0f);
    }
    const float scale = tm / lum;
    r *= scale; g *= scale; b *= scale;
    const float max_c = std::max({r, g, b});
    if (max_c > 1.0f) {
        const float sat = tm < 1.0f ? clamp01((1.0f - tm) / std::max(max_c - tm, 1e-6f)) : 0.0f;
        r = tm + (r - tm) * sat;
        g = tm + (g - tm) * sat;
        b = tm + (b - tm) * sat;
    }
    r = clamp01(r); g = clamp01(g); b = clamp01(b);
}

inline void yuv_to_rgb_unit(float y, float u, float v, int bit_depth, bool full_range,
                            int colorspace, float& r, float& g, float& b) {
    if (bit_depth == 10) {
        if (!full_range) {
            y = (y - 64.0f / 1023.0f) * (1023.0f / 876.0f);
            u = (u - 512.0f / 1023.0f) * (1023.0f / 896.0f);
            v = (v - 512.0f / 1023.0f) * (1023.0f / 896.0f);
        } else {
            u -= 512.0f / 1023.0f; v -= 512.0f / 1023.0f;
        }
    } else if (bit_depth == 12) {
        if (!full_range) {
            y = (y - 256.0f / 4095.0f) * (4095.0f / 3504.0f);
            u = (u - 2048.0f / 4095.0f) * (4095.0f / 3584.0f);
            v = (v - 2048.0f / 4095.0f) * (4095.0f / 3584.0f);
        } else {
            u -= 2048.0f / 4095.0f; v -= 2048.0f / 4095.0f;
        }
    } else {
        if (!full_range) {
            y = (y - 16.0f / 255.0f) * (255.0f / 219.0f);
            u = (u - 128.0f / 255.0f) * (255.0f / 224.0f);
            v = (v - 128.0f / 255.0f) * (255.0f / 224.0f);
        } else {
            u -= 128.0f / 255.0f; v -= 128.0f / 255.0f;
        }
    }
    if (colorspace == 2) {
        r = y + 1.4746f * v;
        g = y - 0.164553f * u - 0.571353f * v;
        b = y + 1.8814f * u;
    } else if (colorspace == 1) {
        r = y + 1.5748f * v;
        g = y - 0.187324f * u - 0.468124f * v;
        b = y + 1.8556f * u;
    } else {
        r = y + 1.402f * v;
        g = y - 0.344136f * u - 0.714136f * v;
        b = y + 1.772f * u;
    }
}

inline std::array<float, 4> catmull_rom_weights(float f) {
    const float f2 = f * f, f3 = f2 * f;
    return {
        -0.5f * f + f2 - 0.5f * f3,
        1.0f - 2.5f * f2 + 1.5f * f3,
        0.5f * f + 2.0f * f2 - 1.5f * f3,
        -0.5f * f2 + 0.5f * f3,
    };
}

#ifdef TROFY_HAVE_FFMPEG
inline std::string ff_err_str(const char* stage, int code) {
    char avbuf[128]{};
    av_strerror(code, avbuf, sizeof avbuf);
    return std::string(stage) + ": " + avbuf;
}

inline int detect_colorspace(const AVFrame* f, int w, int h, const AVCodecParameters* stream = nullptr) {
    const auto spc = f->colorspace != AVCOL_SPC_UNSPECIFIED ? f->colorspace
                   : (stream ? stream->color_space : AVCOL_SPC_UNSPECIFIED);
    const auto pri = f->color_primaries != AVCOL_PRI_UNSPECIFIED ? f->color_primaries
                   : (stream ? stream->color_primaries : AVCOL_PRI_UNSPECIFIED);
    if (spc == AVCOL_SPC_BT2020_NCL || spc == AVCOL_SPC_BT2020_CL || pri == AVCOL_PRI_BT2020) return 2;
    if (spc == AVCOL_SPC_BT709) return 1;
    if (spc == AVCOL_SPC_BT470BG || spc == AVCOL_SPC_SMPTE170M) return 0;
    return (w >= 1280 || h >= 720) ? 1 : 0;
}

inline int detect_transfer(const AVFrame* f, const AVCodecParameters* stream = nullptr) {
    const auto trc = f->color_trc != AVCOL_TRC_UNSPECIFIED ? f->color_trc
                   : (stream ? stream->color_trc : AVCOL_TRC_UNSPECIFIED);
    if (trc == AVCOL_TRC_SMPTE2084) return 1;
    if (trc == AVCOL_TRC_ARIB_STD_B67) return 2;
    return 0;
}

inline bool detect_full_range(const AVFrame* f, AVPixelFormat fmt, const AVCodecParameters* stream = nullptr) {
    if (fmt == AV_PIX_FMT_YUVJ420P) return true;
    const auto range = f->color_range != AVCOL_RANGE_UNSPECIFIED ? f->color_range
                     : (stream ? stream->color_range : AVCOL_RANGE_UNSPECIFIED);
    return range == AVCOL_RANGE_JPEG;
}

inline bool detect_chroma_left(const AVFrame* f, int colorspace, const AVCodecParameters* stream = nullptr) {
    const auto loc = f->chroma_location != AVCHROMA_LOC_UNSPECIFIED ? f->chroma_location
                   : (stream ? stream->chroma_location : AVCHROMA_LOC_UNSPECIFIED);
    if (loc == AVCHROMA_LOC_CENTER) return false;
    if (loc == AVCHROMA_LOC_LEFT) return true;
    return colorspace >= 1;
}

// Apply container and frame visibility before conversion or upload. Plane
// pitch still describes the coded storage owned by the decoder.
inline bool crop_video(AVFrame* frame, const AVCodecParameters& stream) {
    if (av_frame_apply_cropping(frame,AV_FRAME_CROP_UNALIGNED)<0) return false;
    if (stream.width>0) frame->width=std::min(frame->width,stream.width);
    if (stream.height>0) frame->height=std::min(frame->height,stream.height);
    frame->width &= ~1;
    frame->height=visible_height(frame->width,frame->height,stream.codec_id==AV_CODEC_ID_VP9) & ~1;
    return frame->width>0 && frame->height>0;
}

inline double resolve_frame_rate(AVFormatContext* fmt, AVStream* vs) {
    auto valid_fps = [](AVRational q) -> double {
        if (q.num <= 0 || q.den <= 0) return 0.0;
        const double fps = av_q2d(q);
        return (fps >= 1.0 && fps <= 240.0) ? fps : 0.0;
    };
    if (!vs) return 0.0;
    double fps = valid_fps(vs->avg_frame_rate);
    if (fps <= 0.0) fps = valid_fps(vs->r_frame_rate);
    if (fps <= 0.0 && fmt) fps = valid_fps(av_guess_frame_rate(fmt, vs, nullptr));
    return fps;
}

inline int64_t compute_clip_origin_ms(const AVFormatContext* fmt, int vidx, int aidx) {
    int64_t v_start = AV_NOPTS_VALUE;
    int64_t a_start = AV_NOPTS_VALUE;
    if (vidx >= 0 && fmt->streams[vidx]->start_time != AV_NOPTS_VALUE) {
        const auto* vs = fmt->streams[vidx];
        v_start = av_rescale_q(vs->start_time, vs->time_base, {1, 1000});
    }
    if (aidx >= 0 && fmt->streams[aidx]->start_time != AV_NOPTS_VALUE) {
        const auto* as = fmt->streams[aidx];
        a_start = av_rescale_q(as->start_time, as->time_base, {1, 1000});
    }
    // MP4 edit-list / AAC priming: if video starts at 0 and audio has only a
    // short negative priming lead-in, anchor at video 0:00 instead of shifting
    // the whole video timeline forward.
    if (v_start != AV_NOPTS_VALUE && a_start != AV_NOPTS_VALUE) {
        if (v_start == 0 && a_start < 0 && a_start >= -120) return 0;
        return std::min(v_start, a_start);
    }
    if (fmt->start_time != AV_NOPTS_VALUE) return fmt->start_time / 1000;
    if (v_start != AV_NOPTS_VALUE) return v_start;
    return a_start;
}

// Convert one decoded YUV frame (8/10/12-bit planar, NV12, P010LE, or any swscale format)
// into a bounded ARGB OriginalImage with BT.2020 PQ/HLG-to-SDR tone-mapping.
inline bool avframe_to_argb(const AVFrame* frame, OriginalImage& out, unsigned max_w, unsigned max_h,
                            const AVCodecParameters* stream = nullptr) {
    out = {};
    if (!frame || frame->width <= 0 || frame->height <= 0 || !frame->data[0]) return false;
    const int sw = frame->width, sh = frame->height;
    const auto fmt = static_cast<AVPixelFormat>(frame->format);

    AVFrame* converted = nullptr;
    const AVFrame* src = frame;
    const bool direct = (fmt == AV_PIX_FMT_YUV420P || fmt == AV_PIX_FMT_YUVJ420P ||
                         fmt == AV_PIX_FMT_YUV420P10LE || fmt == AV_PIX_FMT_YUV420P12LE ||
                         fmt == AV_PIX_FMT_NV12 || fmt == AV_PIX_FMT_P010LE);
    if (!direct) {
        SwsContext* sws = sws_getContext(sw, sh, fmt, sw, sh, AV_PIX_FMT_YUV420P, SWS_BILINEAR, nullptr, nullptr, nullptr);
        if (!sws) return false;
        converted = av_frame_alloc();
        if (!converted || av_image_alloc(converted->data, converted->linesize, sw, sh, AV_PIX_FMT_YUV420P, 32) < 0) {
            if (converted) av_frame_free(&converted);
            sws_freeContext(sws);
            return false;
        }
        converted->width = sw;
        converted->height = sh;
        converted->format = AV_PIX_FMT_YUV420P;
        converted->color_range = frame->color_range;
        converted->colorspace = frame->colorspace;
        converted->color_primaries = frame->color_primaries;
        converted->color_trc = frame->color_trc;
        sws_scale(sws, frame->data, frame->linesize, 0, sh, converted->data, converted->linesize);
        sws_freeContext(sws);
        src = converted;
    }

    const auto sfmt = static_cast<AVPixelFormat>(src->format);
    const bool is_nv12 = (sfmt == AV_PIX_FMT_NV12);
    const bool is_p010 = (sfmt == AV_PIX_FMT_P010LE);
    const bool is_10bit = (sfmt == AV_PIX_FMT_YUV420P10LE);
    const bool is_12bit = (sfmt == AV_PIX_FMT_YUV420P12LE);
    const int bit_depth = is_12bit ? 12 : ((is_10bit || is_p010) ? 10 : 8);
    const bool full = detect_full_range(src, sfmt, stream);
    const int cs = detect_colorspace(src, sw, sh, stream);
    const int trc = detect_transfer(src, stream);
    const float max_val = (is_10bit || is_p010) ? 1023.0f : (is_12bit ? 4095.0f : 255.0f);

    unsigned dw = static_cast<unsigned>(sw), dh = static_cast<unsigned>(sh);
    if (dw > max_w) { dh = std::max(1u, static_cast<unsigned>((uint64_t(dh) * max_w + dw / 2) / dw)); dw = max_w; }
    if (dh > max_h) { dw = std::max(1u, static_cast<unsigned>((uint64_t(dw) * max_h + dh / 2) / dh)); dh = max_h; }
    out.width = dw;
    out.height = dh;
    out.opaque = true;
    out.argb.resize(static_cast<std::size_t>(dw) * dh);

    auto clamp_u8 = [](float v) -> unsigned {
        int iv = static_cast<int>(clamp01(v) * 255.0f + 0.5f);
        return static_cast<unsigned>(iv < 0 ? 0 : (iv > 255 ? 255 : iv));
    };
    auto sample_y = [&](int x, int y) -> float {
        if (is_10bit || is_12bit) {
            return static_cast<float>(reinterpret_cast<const uint16_t*>(src->data[0] + y * src->linesize[0])[x]) / max_val;
        }
        if (is_p010) {
            return static_cast<float>(reinterpret_cast<const uint16_t*>(src->data[0] + y * src->linesize[0])[x] >> 6) / 1023.0f;
        }
        return static_cast<float>(src->data[0][y * src->linesize[0] + x]) / 255.0f;
    };
    auto sample_uv = [&](int x, int y, float& u, float& v) {
        if (is_nv12) {
            const unsigned char* p = src->data[1] + y * src->linesize[1] + x * 2;
            u = static_cast<float>(p[0]) / 255.0f;
            v = static_cast<float>(p[1]) / 255.0f;
        } else if (is_p010) {
            const auto* p = reinterpret_cast<const uint16_t*>(src->data[1] + y * src->linesize[1]) + x * 2;
            u = static_cast<float>(p[0] >> 6) / 1023.0f;
            v = static_cast<float>(p[1] >> 6) / 1023.0f;
        } else if (is_10bit || is_12bit) {
            u = static_cast<float>(reinterpret_cast<const uint16_t*>(src->data[1] + y * src->linesize[1])[x]) / max_val;
            v = static_cast<float>(reinterpret_cast<const uint16_t*>(src->data[2] + y * src->linesize[2])[x]) / max_val;
        } else {
            u = static_cast<float>(src->data[1][y * src->linesize[1] + x]) / 255.0f;
            v = static_cast<float>(src->data[2][y * src->linesize[2] + x]) / 255.0f;
        }
    };

    for (unsigned y = 0; y < dh; ++y) {
        const int sy = std::min(sh - 1, static_cast<int>((uint64_t(y) * sh) / dh));
        const int sy_uv = sy >> 1;
        uint32_t* dst = out.argb.data() + static_cast<std::size_t>(y) * dw;
        for (unsigned x = 0; x < dw; ++x) {
            const int sx = std::min(sw - 1, static_cast<int>((uint64_t(x) * sw) / dw));
            const int sx_uv = sx >> 1;
            float Y = sample_y(sx, sy);
            float U = 0.0f, V = 0.0f;
            sample_uv(sx_uv, sy_uv, U, V);
            float r, g, b;
            yuv_to_rgb_unit(Y, U, V, bit_depth, full, cs, r, g, b);
            if (trc == 1) {
                r = pq_eotf(r) / 203.0f; g = pq_eotf(g) / 203.0f; b = pq_eotf(b) / 203.0f;
                if (cs == 2) bt2020_to_bt709(r, g, b);
                tone_map_hdr_filmic(r, g, b);
                r = srgb_oetf(r); g = srgb_oetf(g); b = srgb_oetf(b);
            } else if (trc == 2) {
                r = hlg_inv_oetf(r); g = hlg_inv_oetf(g); b = hlg_inv_oetf(b);
                const float ys = std::max(cs == 2 ? (0.2627f * r + 0.6780f * g + 0.0593f * b)
                                                  : (0.2126f * r + 0.7152f * g + 0.0722f * b), 1e-6f);
                const float ootf = std::pow(ys, 0.2f) * (1000.0f / 203.0f);
                r *= ootf; g *= ootf; b *= ootf;
                if (cs == 2) bt2020_to_bt709(r, g, b);
                tone_map_hdr_filmic(r, g, b);
                r = srgb_oetf(r); g = srgb_oetf(g); b = srgb_oetf(b);
            } else if (cs == 2) {
                r = std::pow(std::max(clamp01(r), 1e-6f), 2.2f);
                g = std::pow(std::max(clamp01(g), 1e-6f), 2.2f);
                b = std::pow(std::max(clamp01(b), 1e-6f), 2.2f);
                bt2020_to_bt709(r, g, b);
                gamut_compress_negatives(r, g, b);
                r = srgb_oetf(r); g = srgb_oetf(g); b = srgb_oetf(b);
            }
            dst[x] = 0xFF000000u | (clamp_u8(r) << 16) | (clamp_u8(g) << 8) | clamp_u8(b);
        }
    }
    if (converted) {
        av_freep(&converted->data[0]);
        av_frame_free(&converted);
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
            if (n > 0) return n;
            return n == 0 ? AVERROR_EOF : AVERROR(EIO);
        },
        nullptr,
        io.seek ? [](void* opaque, int64_t offset, int whence) -> int64_t {
            auto* c = static_cast<CustomVideoIO*>(opaque);
            return c->seek(c->ctx, offset, whence);
        } : nullptr);
    if (!avio) { av_free(io_buf); return false; }

    AVFormatContext* fmt = avformat_alloc_context();
    if (!fmt) { av_freep(&avio->buffer); avio_context_free(&avio); return false; }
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
                        if (fmt->duration > 2 * AV_TIME_BASE) {
                            int64_t target = std::min<int64_t>(fmt->duration / 10, 5 * AV_TIME_BASE);
                            if(fmt->start_time!=AV_NOPTS_VALUE)target+=fmt->start_time;
                            (void)av_seek_frame(fmt, -1, target, AVSEEK_FLAG_BACKWARD);
                        }
                        int reads = 0;
                        while (reads++ < 180 && av_read_frame(fmt, pkt) >= 0) {
                            if (pkt->stream_index == vidx) {
                                int sr = avcodec_send_packet(vctx, pkt);
                                if (sr == 0 || sr == AVERROR(EAGAIN)) {
                                    if (avcodec_receive_frame(vctx, frame) == 0) {
                                        ok = crop_video(frame,*par) && avframe_to_argb(frame, out, max_w, max_h, par);
                                        av_packet_unref(pkt);
                                        break;
                                    }
                                }
                            }
                            av_packet_unref(pkt);
                        }
                        if (!ok) {
                            (void)avcodec_send_packet(vctx, nullptr);
                            if (avcodec_receive_frame(vctx, frame) == 0) {
                                ok = crop_video(frame,*par) && avframe_to_argb(frame, out, max_w, max_h, par);
                            }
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
    if (avio) { av_freep(&avio->buffer); avio_context_free(&avio); }
    return ok;
}
#endif

class NativeVideoPlayer {
    static constexpr std::size_t kMaxQueuedFrames = 8;
    static constexpr std::size_t kAudioGrainFrames = 1024;
    static constexpr std::size_t kAudioRingSamples = 48000 * 2 * 2; // 2 seconds stereo S16LE
    static constexpr std::size_t kAudioLowSamples = 16 * kAudioGrainFrames * 2; // ~341 ms lookahead watermark
    static constexpr std::size_t kMaxPendingVideoPackets = 240; // ~4s @ 60fps compressed lookahead
    static constexpr std::size_t kMaxPendingVideoBytes = 8 * 1024 * 1024; // 8 MiB compressed cap

    VideoStreamClient stream_;
    std::string key_;
    CustomVideoIO custom_io_{};
    bool use_custom_io_ = false;
#ifdef TROFY_HAVE_FFMPEG
    unsigned profile_ = 0;
#endif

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
    std::atomic<AudioStage> audio_stage_{AudioStage::None};
    std::atomic<int> audio_error_{0};
    std::atomic<bool> submitted_{false};
    std::atomic<bool> audio_active_{false};

    void set_audio_error(AudioStage stage, int code) {
        audio_stage_.store(stage, std::memory_order_relaxed);
        audio_error_.store(code, std::memory_order_release);
    }

    mutable std::mutex mutex_;
    std::condition_variable queue_cv_;
    std::string error_;
    VideoDiagnostics diag_;
    std::chrono::steady_clock::time_point fps_epoch_{};
    int presented_=0;
    VideoReadAhead<VideoStreamClient> ahead_{stream_,closing_};
    std::array<YuvFrame,kMaxQueuedFrames> frame_queue_{};
    std::size_t head_=0,queued_=0,active_max_queued_=3;
    bool seeking_=false,video_ready_=false;
    int64_t pending_seek_ms_=0;
    std::atomic<uint64_t> seek_generation_{0};
    std::chrono::steady_clock::time_point audio_tick_{};
    YuvFrame& frame_at(std::size_t offset){
        return frame_queue_[(head_+offset)%kMaxQueuedFrames];
    }
    void pop_frame(){
        frame_at(0)={};
        head_=(head_+1)%kMaxQueuedFrames;
        --queued_;
    }
    std::unique_ptr<int16_t[],decltype(&std::free)> audio_ring_{nullptr,std::free};
    std::size_t audio_read_ = 0;
    std::size_t audio_write_ = 0;
    std::size_t audio_count_ = 0;

#ifndef TROFY_HOST_VIDEO_TEST
    int audio_port_ = -1;
    bool owns_audio_ = false;
    pthread_t audio_thread_{};
    bool audio_started_=false;
    std::atomic<bool> audio_empty_{true};
    std::atomic<unsigned> audio_generation_{0};

    // AudioOut blocks for a grain. Never serialize that wait with packet decode.
    static void* play_pcm(void* opaque) {
        auto& p=*static_cast<NativeVideoPlayer*>(opaque);
        alignas(64) int16_t grain[kAudioGrainFrames*2];
        while(p.audio_active_ && !p.closing_){
            unsigned generation=0;
            if(p.paused_ || !p.pop_audio_grain(grain,generation)){
                sceKernelUsleep(1000);
                continue;
            }
            if(generation!=p.audio_generation_ || p.closing_)continue;
            const int rc=sceAudioOutOutput(p.audio_port_,grain);
            if(rc<0){
                p.set_audio_error(AudioStage::Out,rc);
                p.audio_active_=false;
                break;
            }
            std::lock_guard lock(p.mutex_);
            if(generation!=p.audio_generation_ || p.seeking_)continue;
            p.submitted_=true;
            const auto samples=(p.audio_played_samples_+=kAudioGrainFrames);
            p.audio_tick_=std::chrono::steady_clock::now();
            p.position_ms_.store(p.audio_base_pts_ms_.load()+samples*1000/48000,std::memory_order_release);
        }
        return nullptr;
    }

    bool init_audio() {
        auto fail=[&](AudioStage stage,int code){
            release_audio(false);
            set_audio_error(stage,code);
            return false;
        };
        // libSceAudioOut is directly linked alongside hui::ps5::AudioOut (UI SFX).
        // Loading libSceAudioOut.sprx by path fails with 0x80020002 (ENOENT)
        // in the sandboxed PS5 app environment.
        // Stop the UI mixer first because it also owns system user MAIN:0.
        trofy_clip_audio(true);
        owns_audio_=true;
        constexpr int kAlreadyInitialized=static_cast<int>(0x8026000eu);
        const int rc=sceAudioOutInit();
        if(rc && rc!=kAlreadyInitialized)return fail(AudioStage::Init,rc);
        constexpr unsigned kS16Stereo=1;
        constexpr int kBusy=static_cast<int>(0x80260002u);
        constexpr int kPortFull=static_cast<int>(0x80260005u);
        for(int attempt=0;attempt<10 && !closing_;++attempt){
            audio_port_=sceAudioOutOpen(0xff,0,0,kAudioGrainFrames,48000,kS16Stereo);
            if(audio_port_>=0)break;
            if(audio_port_!=kBusy && audio_port_!=kPortFull)break;
            sceKernelUsleep(10000);
        }
        if(audio_port_<0)return fail(AudioStage::Open,audio_port_);
        constexpr int kUnity=1<<15; // SCE_AUDIO_VOLUME_0DB
        const int levels[8]={kUnity,kUnity};
        const int volume=sceAudioOutSetVolume(audio_port_,3,levels);
        if(volume<0)return fail(AudioStage::Vol,volume);
        audio_empty_=true;
        audio_active_.store(true);
        const int thread_error=pthread_create(&audio_thread_,nullptr,play_pcm,this);
        if(thread_error)return fail(AudioStage::Thread,thread_error);
        audio_started_=true;
        return true;
    }

    void release_audio(bool drain = true) {
        audio_active_.store(false);
        if(audio_started_){pthread_join(audio_thread_,nullptr);audio_started_=false;}
        if(audio_port_>=0){
            if(drain && !audio_error_.load(std::memory_order_acquire))
                (void)sceAudioOutOutput(audio_port_,nullptr); // drain queued grain
            (void)sceAudioOutClose(audio_port_);
            audio_port_=-1;
        }
        if(owns_audio_){trofy_clip_audio(false);owns_audio_=false;}
    }
#else
    bool init_audio() { return false; }
    void release_audio() {}
#endif

    void set_error(const std::string& msg, [[maybe_unused]] int code=0) {
        std::lock_guard<std::mutex> lock(mutex_);
        error_ = msg;
#ifdef TROFY_LOCAL_READER
        if(!msg.empty()&&!use_custom_io_){
            auto start=key_.size()>42?key_.size()-42:0;
            while(start<key_.size()&&(static_cast<unsigned char>(key_[start])&0xc0)==0x80)++start;
            error_+=" errno="+std::to_string(code)+" ELF="+std::to_string(trofy_reader_elf_size)
                +" path="+key_.substr(start);
        }
#endif
        diag_.error = error_;
    }

    void reset_diagnostics() {
        std::lock_guard<std::mutex> lock(mutex_);
        diag_ = {};
        audio_stage_.store(AudioStage::None, std::memory_order_relaxed);
        audio_error_.store(0, std::memory_order_release);
        submitted_=false;
        fps_epoch_={}; presented_=0;
    }

    void clear_queues() {
        std::lock_guard<std::mutex> lock(mutex_);
        while(queued_)pop_frame();
        audio_tick_={};
        video_ready_=false;
        seeking_=false;
        pending_seek_ms_=0;
        audio_read_ = 0;
        audio_write_ = 0;
        audio_count_ = 0;
#ifndef TROFY_HOST_VIDEO_TEST
        ++audio_generation_;
        audio_empty_=true;
#endif
    }

    void clear_queues_for_seek(uint64_t active_gen) {
        std::lock_guard<std::mutex> lock(mutex_);
        while(queued_)pop_frame();
        audio_tick_={};
        video_ready_=false;
        seeking_=!closing_.load() && (seek_generation_.load(std::memory_order_acquire) == active_gen || seek_request_ms_.load() >= 0);
        audio_read_ = 0;
        audio_write_ = 0;
        audio_count_ = 0;
#ifndef TROFY_HOST_VIDEO_TEST
        ++audio_generation_;
        audio_empty_=true;
#endif
    }

    void push_audio(const int16_t* samples, std::size_t count) {
        std::lock_guard<std::mutex> lock(mutex_);
#ifndef TROFY_HOST_VIDEO_TEST
        audio_empty_=false;
#endif
        count=std::min(count,kAudioRingSamples-audio_count_);
        const auto first=std::min(count,kAudioRingSamples-audio_write_);
        std::memcpy(audio_ring_.get()+audio_write_,samples,first*sizeof(*samples));
        if(count>first)std::memcpy(audio_ring_.get(),samples+first,(count-first)*sizeof(*samples));
        audio_write_=(audio_write_+count)%kAudioRingSamples;
        audio_count_+=count;
    }

#ifndef TROFY_HOST_VIDEO_TEST
    bool pop_audio_grain(int16_t* dst,unsigned& generation) {
        constexpr std::size_t need = kAudioGrainFrames * 2;
        std::lock_guard<std::mutex> lock(mutex_);
        generation=audio_generation_;
        // Frame threading buffers several packets before the first
        // picture. Do not spend that startup/seek latency on the audio clock.
        if(seeking_)return false;
        // Bound the initial picture wait to ~341 ms of buffered PCM so H.264
        // frame-threading + B-frame reordering finishes preroll before the
        // audio clock advances, without indefinitely suppressing audio.
        if(!video_ready_ && audio_count_<16*need)return false;
        if (audio_count_ < need) {
            audio_empty_=true;
            queue_cv_.notify_one();
            return false;
        }
        const auto first=std::min(need,kAudioRingSamples-audio_read_);
        std::memcpy(dst,audio_ring_.get()+audio_read_,first*sizeof(*dst));
        if(need>first)std::memcpy(dst+first,audio_ring_.get(),(need-first)*sizeof(*dst));
        audio_read_=(audio_read_+need)%kAudioRingSamples;
        // Interpolate the very first in-flight grain too. Waiting for its
        // completion would jump the clock by 21 ms after the first swap.
        if(!audio_tick_.time_since_epoch().count())audio_tick_=std::chrono::steady_clock::now();
        audio_count_ -= need;
        if(audio_count_ < kAudioLowSamples) queue_cv_.notify_one();
        return true;
    }

#endif
    int io_read(unsigned char* buf, int size) {
        if (closing_.load()) return -2;
        const auto begin = std::chrono::steady_clock::now();
        const int n = use_custom_io_ ? custom_io_.read(custom_io_.ctx, buf, size) : ahead_.read(buf, size);
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - begin).count();
        if (n > 0) {
            std::lock_guard<std::mutex> lock(mutex_);
            diag_.io_read.sample(ms);
        }
        return n;
    }

    int64_t io_seek(int64_t offset, int whence) {
        if ((whence & ~0x20000) != 0x10000) {
            std::lock_guard<std::mutex> lock(mutex_);
            ++diag_.avio_seeks;
        }
        return use_custom_io_ ? (custom_io_.seek ? custom_io_.seek(custom_io_.ctx, offset, whence) : -1)
                              : ahead_.seek(offset, whence);
    }

#ifdef TROFY_HAVE_FFMPEG
    static int take_yuv_frame(AVFrame* src, YuvFrame& dst, SwsContext*& sws,
                              const AVCodecParameters& stream) {
        if (!src || src->width <= 0 || src->height <= 0 || !src->data[0]) return AVERROR(EINVAL);
        dst.coded_width=src->width;
        dst.coded_height=src->height;
        if (!crop_video(src,stream)) return AVERROR(EINVAL);
        const int w=src->width, h=src->height;
        if (w <= 0 || h <= 0 || w > 4096 || h > 2160) return AVERROR(EINVAL);
        const int cw = w / 2, ch = h / 2;

        const auto fmt = static_cast<AVPixelFormat>(src->format);
        dst.width = w;
        dst.height = h;
        dst.stride_y = w;
        dst.stride_uv = cw;
        dst.full_range = detect_full_range(src, fmt, &stream);
        dst.colorspace = detect_colorspace(src, w, h, &stream);
        dst.transfer = detect_transfer(src, &stream);
        dst.bt709 = (dst.colorspace == 1);
        dst.chroma_left = detect_chroma_left(src, dst.colorspace, &stream);

        // Retain FFmpeg's reference-counted planes until the render thread has
        // uploaded them. A second 4K 10-bit copy would cost ~24 MiB per frame.
        dst.owner.reset(av_frame_alloc());
        auto* frame=dst.owner.get();
        if(!frame)return AVERROR(ENOMEM);
        const bool planar=fmt==AV_PIX_FMT_YUV420P||fmt==AV_PIX_FMT_YUVJ420P||
                          fmt==AV_PIX_FMT_YUV420P10LE||fmt==AV_PIX_FMT_YUV420P12LE;
        dst.bit_depth=fmt==AV_PIX_FMT_YUV420P12LE?12:
            (fmt==AV_PIX_FMT_YUV420P10LE||fmt==AV_PIX_FMT_P010LE)?10:8;
        const int bpp=dst.bit_depth>8?2:1;
        if(planar&&src->buf[0]&&src->linesize[0]>=w*bpp&&src->linesize[1]>=cw*bpp&&
           src->linesize[1]==src->linesize[2]){
            av_frame_move_ref(frame,src);
        }else{
            const auto target=dst.bit_depth==12?AV_PIX_FMT_YUV420P12LE:
                              dst.bit_depth==10?AV_PIX_FMT_YUV420P10LE:AV_PIX_FMT_YUV420P;
            frame->width=w;frame->height=h;frame->format=target;
            const int rc=av_frame_get_buffer(frame,32);
            if(rc<0)return rc;
            sws=sws_getCachedContext(sws,src->width,src->height,fmt,w,h,target,SWS_BILINEAR,nullptr,nullptr,nullptr);
            if(!sws)return AVERROR(ENOMEM);
            if(sws_scale(sws,src->data,src->linesize,0,src->height,frame->data,frame->linesize)!=h)
                return AVERROR(EIO);
        }
        if(!frame->data[1]||!frame->data[2]||frame->linesize[0]<w*bpp||frame->linesize[1]<cw*bpp||
           frame->linesize[0]%bpp||frame->linesize[1]%bpp||
           frame->linesize[1]!=frame->linesize[2])return AVERROR(EINVAL);
        dst.stride_y=frame->linesize[0]/bpp;
        dst.stride_uv=frame->linesize[1]/bpp;
        dst.y={frame->data[0],std::size_t(h-1)*frame->linesize[0]+w*bpp};
        dst.u={frame->data[1],std::size_t(ch-1)*frame->linesize[1]+cw*bpp};
        dst.v={frame->data[2],dst.u.size()};
        return 0;
    }

    bool start_worker(){
        running_.store(true);
        pthread_attr_t attr;
        int rc = pthread_attr_init(&attr);
        if (!rc) {
            rc = pthread_attr_setstacksize(&attr, 2 * 1024 * 1024);
            if(!rc)rc = pthread_create(&thread_, &attr, decode_entry, this);
            pthread_attr_destroy(&attr);
        }
        if (rc) {
            running_.store(false);
            stream_.close();
            set_error("Video thread creation failed",rc);
            return false;
        }
        thread_started_ = true;
        return true;
    }

    static void* decode_entry(void* arg) {
#ifdef PROSPERO
        pthread_set_name_np(pthread_self(),"playhub_video");
#elif defined(__linux__)
        (void)pthread_setname_np(pthread_self(),"playhub_video");
#endif
        auto& player=*static_cast<NativeVideoPlayer*>(arg);
        std::string stage;
        if(!player.use_custom_io_&&!player.stream_.open(player.profile_,player.key_,player.closing_,&stage)){
            if(!player.closing_)player.set_error(stage,player.stream_.last_error());
            player.running_=false;
            return nullptr;
        }
        if (!player.use_custom_io_) player.ahead_.start();
        player.decode_loop();
        player.ahead_.stop();
        player.stream_.close();
        return nullptr;
    }

    void decode_loop() {
        constexpr int io_buf_size = 256 * 1024;
        auto* io_buf = static_cast<unsigned char*>(av_malloc(io_buf_size));
        if (!io_buf) { set_error("FFmpeg IO buffer OOM"); running_.store(false); return; }
        AVIOContext* avio = avio_alloc_context(io_buf, io_buf_size, 0, this,
            [](void* opaque, uint8_t* buf, int size) -> int {
                auto* self = static_cast<NativeVideoPlayer*>(opaque);
                int n = self->io_read(buf, size);
                if (n > 0) return n;
                if (n == -2) return AVERROR_EXIT;
                return n == 0 ? AVERROR_EOF : AVERROR(EIO);
            },
            nullptr,
            [](void* opaque, int64_t offset, int whence) -> int64_t {
                return static_cast<NativeVideoPlayer*>(opaque)->io_seek(offset, whence);
            });
        if (!avio) { av_free(io_buf); set_error("AVIOContext init failed"); running_.store(false); return; }

        AVFormatContext* fmt = avformat_alloc_context();
        if (!fmt) { av_freep(&avio->buffer); avio_context_free(&avio); set_error("AVFormatContext alloc failed"); running_.store(false); return; }
        fmt->pb = avio;
        fmt->flags |= AVFMT_FLAG_CUSTOM_IO;
        fmt->interrupt_callback.opaque = this;
        fmt->interrupt_callback.callback = [](void* opaque) -> int {
            return static_cast<NativeVideoPlayer*>(opaque)->closing_.load() ? 1 : 0;
        };

        AVCodecContext* vctx = nullptr;
        AVCodecContext* actx = nullptr;
        SwrContext* swr = nullptr;
        SwsContext* sws = nullptr;
        AVPacket* pkt = av_packet_alloc();
        AVFrame* vframe = av_frame_alloc();
        AVFrame* aframe = av_frame_alloc();
        std::deque<AVPacket*> pending_video_pkts;
        std::size_t pending_video_bytes = 0;

        auto clear_pending_video = [&] {
            while (!pending_video_pkts.empty()) {
                AVPacket* p = pending_video_pkts.front();
                pending_video_pkts.pop_front();
                av_packet_free(&p);
            }
            pending_video_bytes = 0;
        };

        auto cleanup = [&] {
            clear_pending_video();
            if (sws) sws_freeContext(sws);
            if (aframe) av_frame_free(&aframe);
            if (vframe) av_frame_free(&vframe);
            if (pkt) av_packet_free(&pkt);
            if (swr) swr_free(&swr);
            if (actx) avcodec_free_context(&actx);
            if (vctx) avcodec_free_context(&vctx);
            if (fmt) avformat_close_input(&fmt);
            if (avio) { av_freep(&avio->buffer); avio_context_free(&avio); }
        };

        if (!pkt || !vframe || !aframe) {
            set_error("FFmpeg packet/frame alloc failed");
            cleanup();
            running_.store(false);
            return;
        }
        int rc = avformat_open_input(&fmt, nullptr, nullptr, nullptr);
        if (rc < 0) {
            if (!closing_.load()) set_error(ff_err_str("avformat_open_input", rc), AVUNERROR(rc));
            cleanup();
            running_.store(false);
            return;
        }
        rc = avformat_find_stream_info(fmt, nullptr);
        if (rc < 0) {
            if (!closing_.load()) set_error(ff_err_str("avformat_find_stream_info", rc), AVUNERROR(rc));
            cleanup();
            running_.store(false);
            return;
        }

        if (fmt->duration > 0) duration_ms_.store(fmt->duration / 1000);
        const int vidx = av_find_best_stream(fmt, AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
        const int aidx = av_find_best_stream(fmt, AVMEDIA_TYPE_AUDIO, -1, -1, nullptr, 0);
        if (vidx < 0) {
            set_error("No video track in clip");
            cleanup();
            running_.store(false);
            return;
        }

        const AVCodecParameters* vpar = fmt->streams[vidx]->codecpar;
        const AVCodec* vdec = avcodec_find_decoder(vpar->codec_id);
        if (!vdec) {
            set_error(std::string("Unsupported video codec: ") + avcodec_get_name(vpar->codec_id));
            cleanup();
            running_.store(false);
            return;
        }
        if (!(vctx = avcodec_alloc_context3(vdec)) || avcodec_parameters_to_context(vctx, vpar) != 0) {
            set_error(std::string("Video codec context init failed: ") + vdec->name);
            cleanup();
            running_.store(false);
            return;
        }
        // PS5 8-core Zen 2: multi-threaded frame + slice decode.
        // Keep VP9 at 6 threads (proven 60/60 fps on PS5), H.264/HEVC <=1080p at 4
        // for lower DPB/thread memory and faster startup preroll, and UHD at 2.
        const bool is_uhd = int64_t(vpar->width) * vpar->height > 1920 * 1088;
        vctx->thread_count = is_uhd ? 2 : (vpar->codec_id == AV_CODEC_ID_VP9 ? 6 : 4);
        vctx->thread_type = FF_THREAD_FRAME | FF_THREAD_SLICE;
        vctx->pkt_timebase = fmt->streams[vidx]->time_base;
        rc = avcodec_open2(vctx, vdec, nullptr);
        if (rc < 0) {
            set_error(ff_err_str((std::string("avcodec_open2(") + vdec->name + ")").c_str(), rc));
            cleanup();
            running_.store(false);
            return;
        }
        const double source_fps = resolve_frame_rate(fmt, fmt->streams[vidx]);
        const int64_t default_step_ms = source_fps > 0.0
            ? std::max<int64_t>(1, static_cast<int64_t>(std::llround(1000.0 / source_fps)))
            : 17;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (source_fps > 0.0) diag_.target_fps = static_cast<int>(std::round(source_fps));
            diag_.active_thread_type = vctx->active_thread_type;
            diag_.thread_count = vctx->thread_count;
            diag_.has_b_frames = vctx->has_b_frames;
            diag_.video_codec = vdec->name ? vdec->name : "";
        }

        // Audio is optional: gracefully fall back to silent video if codec/audio init fails.
        bool has_audio = false;
        if (aidx >= 0) {
            const AVCodecParameters* apar = fmt->streams[aidx]->codecpar;
            const AVCodec* adec = avcodec_find_decoder(apar->codec_id);
            if(adec)actx=avcodec_alloc_context3(adec);
            if(actx)actx->pkt_timebase=fmt->streams[aidx]->time_base;
            int arc = (!adec || !actx) ? AVERROR(EINVAL) : avcodec_parameters_to_context(actx, apar);
            if (arc == 0) arc = avcodec_open2(actx, adec, nullptr);
            if (arc != 0) {
                set_audio_error(AudioStage::Codec, AVUNERROR(arc));
            } else {
                AVChannelLayout out_layout = AV_CHANNEL_LAYOUT_STEREO;
                int src_rc = swr_alloc_set_opts2(&swr, &out_layout, AV_SAMPLE_FMT_S16, 48000,
                                                 &actx->ch_layout, actx->sample_fmt, actx->sample_rate, 0, nullptr);
                if (src_rc == 0) src_rc = swr_init(swr);
                if (src_rc != 0) {
                    set_audio_error(AudioStage::Resample, AVUNERROR(src_rc));
                } else {
                    // The console C++ allocator traps on OOM. Keep optional PCM
                    // buffers fallible, including when a large clip fills the heap.
                    audio_ring_.reset(static_cast<int16_t*>(std::malloc(kAudioRingSamples*sizeof(int16_t))));
                    if (!audio_ring_) {
                        set_audio_error(AudioStage::Ring, ENOMEM);
                    } else {
#ifdef TROFY_HOST_VIDEO_TEST
                        has_audio = true; // verify PCM without a device
#else
                        has_audio = init_audio();
#endif
                    }
                    {
                        std::lock_guard<std::mutex> lock(mutex_);
                        diag_.audio_codec = adec->name ? adec->name : "";
                    }
                }
            }
        }
        const AVRational vtb = fmt->streams[vidx]->time_base;
        const AVRational atb = (aidx >= 0) ? fmt->streams[aidx]->time_base : AVRational{1, 1000};
        auto start_clock = std::chrono::steady_clock::now();
        int64_t paused_offset_ms = 0;
        bool was_paused = false;
        auto pause_begin = start_clock;
        // The container origin survives seeks. The presentation epoch does not.
        ClipTimeline timeline{compute_clip_origin_ms(fmt, vidx, aidx)};
        auto relative_pts = [&](const AVFrame* frame, AVRational tb, int64_t fallback_ms) -> int64_t {
            const auto pts=frame->best_effort_timestamp!=AV_NOPTS_VALUE ? frame->best_effort_timestamp : frame->pts;
            if (pts==AV_NOPTS_VALUE) return fallback_ms;
            const auto ms=av_rescale_q(pts,tb,{1,1000});
            if (timeline.base_ms==AV_NOPTS_VALUE) timeline.base_ms=ms;
            return timeline.relative(ms);
        };
        int64_t discard_before=0;
        int64_t wall_epoch_ms = 0;
        int64_t last_video_pts_ms = 0;
        int64_t last_step_ms = default_step_ms;
        bool has_last_video_pts = false;
        bool got_first_pts = false;
        bool eof = false;
        bool video_flushed = false;
        bool audio_anchored=false;
        bool skip_nonref_active = false;
        bool skip_loop_active = false;
        const bool is_h264 = (vpar->codec_id == AV_CODEC_ID_H264);
        int late_video_frames = 0;
        int late_loop_frames = 0;
        int64_t preroll_started_ms = 0;
        uint64_t active_seek_gen = seek_generation_.load(std::memory_order_acquire);
        bool waiting_post_seek = false;
        int16_t* resample_buf=nullptr;
        unsigned resample_capacity=0;

        auto update_clock = [&] {
            if (!audio_active_.load() && got_first_pts) {
                std::lock_guard<std::mutex> lock(mutex_);
                if (seeking_) return;
                const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
                    std::chrono::steady_clock::now() - start_clock).count() - paused_offset_ms;
                position_ms_.store(wall_epoch_ms + std::max<int64_t>(0, elapsed), std::memory_order_release);
            }
        };

        // Accumulate send/receive CPU wall time across delayed packets,
        // excluding demux, audio, queue backpressure and presentation.
        using Clock=std::chrono::steady_clock;
        double decode_ms=0;
        auto send_video=[&](AVPacket* packet){
            const auto begin=Clock::now();
            const int result=avcodec_send_packet(vctx,packet);
            decode_ms+=std::chrono::duration<double,std::milli>(Clock::now()-begin).count();
            return result;
        };
        auto drain_video = [&] {
            while (!closing_) {
                {
                    std::lock_guard<std::mutex> lock(mutex_);
                    if (queued_ >= active_max_queued_) return;
                }
                const auto begin=Clock::now();
                const int result=avcodec_receive_frame(vctx,vframe);
                decode_ms+=std::chrono::duration<double,std::milli>(Clock::now()-begin).count();
                if(result!=0)return;
                if (vframe->flags & AV_FRAME_FLAG_DISCARD) continue;
                const char* pix_name = av_get_pix_fmt_name(static_cast<AVPixelFormat>(vframe->format));
                YuvFrame yf;
                const int64_t fallback_pts = has_last_video_pts ? (last_video_pts_ms + last_step_ms) : position_ms_.load();
                yf.pts_ms = relative_pts(vframe, vtb, fallback_pts);
                if (yf.pts_ms < discard_before) continue;
                if (has_last_video_pts && yf.pts_ms <= last_video_pts_ms) {
                    yf.pts_ms = last_video_pts_ms + 1;
                }
                if (vframe->duration > 0) {
                    const auto dur_ms = av_rescale_q(vframe->duration, vtb, {1, 1000});
                    if (dur_ms >= 4 && dur_ms <= 250) last_step_ms = dur_ms;
                }
                last_video_pts_ms = yf.pts_ms;
                has_last_video_pts = true;
                const int transfer=take_yuv_frame(vframe,yf,sws,*vpar);
                if(transfer<0){
                    set_error("video frame",AVUNERROR(transfer));
                    closing_=true;
                    return;
                }
                {
                    const auto max_q = max_queued_frames_for(yf.width, yf.height, yf.bit_depth);
                    const auto preroll_need = std::min<std::size_t>(
                        max_q,
                        std::max<std::size_t>(2, 1 + static_cast<std::size_t>(std::max(0, vctx->has_b_frames))));
                    if (!got_first_pts) {
                        got_first_pts = true;
                        wall_epoch_ms = yf.pts_ms;
                        preroll_started_ms = yf.pts_ms;
                        if(!audio_anchored)audio_base_pts_ms_.store(yf.pts_ms);
                        start_clock = std::chrono::steady_clock::now();
                        paused_offset_ms = 0;
                    }
                    std::lock_guard<std::mutex> lock(mutex_);
                    const bool stale_seek = (seek_generation_.load(std::memory_order_acquire) != active_seek_gen);
                    if (stale_seek) continue;
                    active_max_queued_ = max_q;
                    diag_.decode.sample(decode_ms);
                    decode_ms=0;
                    diag_.decoded_video_frames++;
                    diag_.has_b_frames = vctx->has_b_frames;
                    diag_.width = yf.width;
                    diag_.height = yf.height;
                    diag_.bit_depth = yf.bit_depth;
                    diag_.colorspace = yf.colorspace;
                    diag_.transfer = yf.transfer;
                    if (pix_name) diag_.pix_fmt = pix_name;
                    const auto now=position_ms_.load();
                    const int64_t lag_ms = now - yf.pts_ms;
                    const bool past_startup = video_ready_ && (yf.pts_ms - preroll_started_ms >= 1000);
                    if (past_startup) {
                        if (is_uhd) {
                            skip_nonref_active = skip_nonref(yf.pts_ms, now);
                            skip_loop_active = false;
                        } else {
                            // For H.264, relax non-ref deblocking before ever dropping B-frames
                            // so frame cadence stays smooth under transient CPU load.
                            if (is_h264) {
                                if (lag_ms > 120) {
                                    if (++late_loop_frames >= 4) skip_loop_active = true;
                                } else {
                                    late_loop_frames = 0;
                                    if (lag_ms <= 60) skip_loop_active = false;
                                }
                            }
                            if (lag_ms > 500) {
                                if (++late_video_frames >= 6) skip_nonref_active = true;
                            } else {
                                late_video_frames = 0;
                                if (lag_ms <= 120) skip_nonref_active = false;
                            }
                        }
                    } else {
                        late_video_frames = 0;
                        late_loop_frames = 0;
                        skip_nonref_active = false;
                        skip_loop_active = false;
                    }
                    vctx->skip_loop_filter = skip_loop_active ? AVDISCARD_NONREF : AVDISCARD_DEFAULT;
                    vctx->skip_frame = skip_nonref_active ? AVDISCARD_NONREF : AVDISCARD_DEFAULT;
                    if (video_ready_ && presentation(yf.pts_ms,now)==Presentation::Drop) {
                        ++diag_.dropped_frames;
                        continue;
                    }
                    if(queued_>=kMaxQueuedFrames) {
                        ++diag_.dropped_frames;
                        pop_frame();
                    }
                    frame_at(queued_++)=std::move(yf);
                    if (!video_ready_ && queued_ >= preroll_need) {
                        video_ready_ = true;
                        waiting_post_seek = false;
                        seeking_ = false;
                        const auto anchor = frame_at(0).pts_ms;
                        if (!audio_anchored) {
                            wall_epoch_ms = anchor;
                            audio_base_pts_ms_.store(anchor);
                            start_clock = std::chrono::steady_clock::now();
                            paused_offset_ms = 0;
                        }
                        position_ms_.store(anchor, std::memory_order_release);
                    }
                    if(queued_>=active_max_queued_)return;
                }
            }
        };

        auto enqueue_pending_video = [&](AVPacket* src) -> bool {
            AVPacket* copy = av_packet_alloc();
            if (!copy) return false;
            av_packet_move_ref(copy, src);
            pending_video_bytes += static_cast<std::size_t>(std::max(0, copy->size));
            pending_video_pkts.push_back(copy);
            return true;
        };

        auto feed_pending_video = [&] {
            while (!closing_ && !pending_video_pkts.empty()) {
                drain_video();
                {
                    std::lock_guard<std::mutex> lock(mutex_);
                    if (queued_ >= active_max_queued_) return;
                }
                AVPacket* pending = pending_video_pkts.front();
                const int sr = send_video(pending);
                if (sr == AVERROR(EAGAIN)) {
                    drain_video();
                    bool can_send = false;
                    {
                        std::lock_guard<std::mutex> lock(mutex_);
                        can_send = (queued_ < active_max_queued_);
                    }
                    if (!can_send) return;
                    if (send_video(pending) == AVERROR(EAGAIN)) return;
                }
                pending_video_bytes -= static_cast<std::size_t>(std::max(0, pending->size));
                pending_video_pkts.pop_front();
                av_packet_free(&pending);
                drain_video();
            }
        };

        auto drain_audio = [&] {
            if (!actx || !swr) return;
            while (avcodec_receive_frame(actx, aframe) == 0 && !closing_.load()) {
                if (aframe->flags & AV_FRAME_FLAG_DISCARD) continue;
                const auto pts=relative_pts(aframe,atb,position_ms_.load());
                if (pts<discard_before) continue;
                if (!audio_anchored) {
                    std::lock_guard<std::mutex> lock(mutex_);
                    if (seek_generation_.load(std::memory_order_acquire) != active_seek_gen) continue;
                    audio_anchored=true;
                    audio_base_pts_ms_.store(pts);
                    if (audio_active_ && !seeking_) position_ms_.store(pts, std::memory_order_release);
                }
                const int out_samples = swr_get_out_samples(swr, aframe->nb_samples);
                if (out_samples > 0) {
                    const int need=av_samples_get_buffer_size(nullptr,2,out_samples,AV_SAMPLE_FMT_S16,1);
                    if(need>0)av_fast_malloc(&resample_buf,&resample_capacity,need);
                    if(need<=0||!resample_buf){
                        set_audio_error(AudioStage::Resample, need<=0?EINVAL:ENOMEM);
                        has_audio=false;
                        release_audio();
                        return;
                    }
                    uint8_t* out_ptr = reinterpret_cast<uint8_t*>(resample_buf);
                    const int converted = swr_convert(swr, &out_ptr, out_samples,
                        const_cast<const uint8_t**>(aframe->data), aframe->nb_samples);
                    if (converted > 0) {
                        {
                            std::lock_guard<std::mutex> lock(mutex_);
                            if (seek_generation_.load(std::memory_order_acquire) != active_seek_gen) continue;
                            diag_.decoded_audio_samples += converted;
                        }
                        push_audio(resample_buf, static_cast<std::size_t>(converted) * 2);
                    }
                }
            }
        };

        while (!closing_.load()) {
            int64_t request = -1;
            uint64_t req_gen = active_seek_gen;
            if (timeline.base_ms != AV_NOPTS_VALUE) {
                std::lock_guard<std::mutex> lock(mutex_);
                request = seek_request_ms_.exchange(-1);
                if (request >= 0) req_gen = seek_generation_.load(std::memory_order_acquire);
            }
            if (request >= 0) {
                const auto seek_ms=clip_time(request,duration_ms_.load());
                const auto target_ts=av_rescale(timeline.target(request,duration_ms_.load()),AV_TIME_BASE,1000);
                if (av_seek_frame(fmt, -1, target_ts, AVSEEK_FLAG_BACKWARD)<0) {
                    std::lock_guard lock(mutex_);
                    if (seek_generation_.load(std::memory_order_acquire) == req_gen && seek_request_ms_.load() < 0) {
                        seeking_ = false;
                        waiting_post_seek = false;
                    }
                    continue;
                }
                active_seek_gen = req_gen;
                waiting_post_seek = true;
                decode_ms=0;
                av_packet_unref(pkt);
                av_frame_unref(vframe);
                av_frame_unref(aframe);
                vctx->skip_loop_filter=AVDISCARD_DEFAULT;
                vctx->skip_frame=AVDISCARD_DEFAULT;
                skip_nonref_active = false;
                skip_loop_active = false;
                late_video_frames = 0;
                late_loop_frames = 0;
                has_last_video_pts = false;
                last_video_pts_ms = seek_ms;
                last_step_ms = default_step_ms;
                preroll_started_ms = seek_ms;
                avcodec_flush_buffers(vctx);
                if (actx) avcodec_flush_buffers(actx);
                if (swr) {
                    swr_close(swr);
                    const int src_rc = swr_init(swr);
                    if (src_rc<0) {
                        set_audio_error(AudioStage::Resample, AVUNERROR(src_rc));
                        has_audio=false;
                        release_audio();
                    }
                }
                clear_pending_video();
                clear_queues_for_seek(active_seek_gen);
                eof = false;
                video_flushed = false;
                discard_before=seek_ms;
                wall_epoch_ms = seek_ms;
                audio_anchored=false;
                audio_base_pts_ms_.store(seek_ms);
                audio_played_samples_.store(0);
                {
                    std::lock_guard<std::mutex> lock(mutex_);
                    if (seek_generation_.load(std::memory_order_acquire) == active_seek_gen) {
                        position_ms_.store(seek_ms, std::memory_order_release);
                    }
                }
                start_clock = std::chrono::steady_clock::now();
                paused_offset_ms = 0;
                pause_begin = start_clock;
                got_first_pts = false;
            }

            const bool is_paused = paused_.load();
            if (is_paused != was_paused) {
                if (is_paused) pause_begin = std::chrono::steady_clock::now();
                else paused_offset_ms += std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - pause_begin).count();
                was_paused = is_paused;
            }

            if (is_paused) {
                std::unique_lock<std::mutex> lock(mutex_);
                queue_cv_.wait_for(lock, std::chrono::milliseconds(10), [&] {
                    return closing_.load() || !paused_.load() || seek_request_ms_.load() >= 0;
                });
                continue;
            }

#ifndef TROFY_HOST_VIDEO_TEST
            if (audio_started_ && (!audio_active_ || (eof && audio_empty_))) {
                release_audio();
                wall_epoch_ms=position_ms_.load();
                start_clock=std::chrono::steady_clock::now();
                paused_offset_ms=0;
                has_audio=false;
            }
#endif
            // Always update playback clock even when the video queue is full or at EOF.
            update_clock();

            // First drain any ready frames from FFmpeg and feed deferred video packets
            // strictly in decode order without evicting on-time frames from frame_queue_.
            feed_pending_video();

            if (eof) {
                if (pending_video_pkts.empty() && !video_flushed) {
                    (void)send_video(nullptr);
                    video_flushed = true;
                }
                drain_video();
                if (!audio_active_) {
                    std::lock_guard<std::mutex> lock(mutex_);
                    if (!queued_ && pending_video_pkts.empty()) break;
                }
                std::unique_lock<std::mutex> lock(mutex_);
                queue_cv_.wait_for(lock, std::chrono::milliseconds(8), [&] {
                    return closing_.load() || seek_request_ms_.load() >= 0 || queued_ < active_max_queued_;
                });
                continue;
            }

            bool wait_for_video = false;
            const bool pending_full = (pending_video_pkts.size() >= kMaxPendingVideoPackets ||
                                       pending_video_bytes >= kMaxPendingVideoBytes);
            {
                std::lock_guard<std::mutex> lock(mutex_);
                wait_for_video = (queued_ >= active_max_queued_) || !pending_video_pkts.empty();
#ifndef TROFY_HOST_VIDEO_TEST
                // Demux ahead to the next audio chunk before the audio ring runs dry,
                // buffering intervening video packets losslessly instead of evicting frames.
                const bool need_audio = audio_active_ && (audio_empty_ || audio_count_ < kAudioLowSamples);
                if (need_audio && !pending_full) wait_for_video = false;
#endif
            }
            if (wait_for_video) {
                std::unique_lock<std::mutex> lock(mutex_);
                queue_cv_.wait_for(lock, std::chrono::milliseconds(2), [&] {
                    if (closing_.load() || seek_request_ms_.load() >= 0 || paused_.load()) return true;
                    if (queued_ < active_max_queued_ && pending_video_pkts.empty()) return true;
#ifndef TROFY_HOST_VIDEO_TEST
                    if (audio_active_ && (audio_empty_ || audio_count_ < kAudioLowSamples) && !pending_full) return true;
#endif
                    return false;
                });
                continue;
            }

            rc=av_read_frame(fmt, pkt);
            if (rc < 0) {
                eof = true;
                if (pending_video_pkts.empty() && !video_flushed) {
                    (void)send_video(nullptr);
                    video_flushed = true;
                    drain_video();
                }
                {
                    std::lock_guard<std::mutex> lock(mutex_);
                    if (seek_generation_.load(std::memory_order_acquire) == active_seek_gen) {
                        if (queued_) {
                            video_ready_ = true;
                            position_ms_.store(frame_at(0).pts_ms, std::memory_order_release);
                        }
                        if (waiting_post_seek && (queued_ || pending_video_pkts.empty())) {
                            waiting_post_seek = false;
                            seeking_ = false;
                        }
                    }
                }
                if (has_audio && actx && swr) {
                    (void)avcodec_send_packet(actx, nullptr);
                    drain_audio();
                }
                if(!got_first_pts && discard_before && pending_video_pkts.empty())release_audio();
                // Seeking exactly to the end can legitimately drain no frames.
                if(!closing_ && (rc!=AVERROR_EOF || (!got_first_pts && !discard_before && pending_video_pkts.empty()))){
                    if(rc==AVERROR_EOF)set_error("decode: no video frames",EINVAL);
                    else set_error(ff_err_str("av_read_frame",rc),AVUNERROR(rc));
                    break;
                }
                continue;
            }

            if (pkt->stream_index == vidx) {
                bool defer = !pending_video_pkts.empty();
                if (!defer) {
                    std::lock_guard<std::mutex> lock(mutex_);
                    defer = (queued_ >= active_max_queued_);
                }
                if (defer) {
                    if (!enqueue_pending_video(pkt)) {
                        set_error("Video packet OOM", ENOMEM);
                        closing_ = true;
                        av_packet_unref(pkt);
                        break;
                    }
                } else {
                    int sr = send_video(pkt);
                    drain_video();
                    if (sr == AVERROR(EAGAIN)) {
                        bool can_send = false;
                        {
                            std::lock_guard<std::mutex> lock(mutex_);
                            can_send = (queued_ < active_max_queued_);
                        }
                        if (can_send && send_video(pkt) != AVERROR(EAGAIN)) {
                            drain_video();
                        } else if (!enqueue_pending_video(pkt)) {
                            set_error("Video packet OOM", ENOMEM);
                            closing_ = true;
                            av_packet_unref(pkt);
                            break;
                        }
                    }
                }
            } else if (has_audio && pkt->stream_index == aidx && actx && swr) {
                int sr = avcodec_send_packet(actx, pkt);
                drain_audio();
                if (sr == AVERROR(EAGAIN)) {
                    (void)avcodec_send_packet(actx, pkt);
                    drain_audio();
                }
            }
            av_packet_unref(pkt);
        }

        release_audio();
        av_free(resample_buf);
        audio_ring_.reset();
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
        key_=key;
        use_custom_io_ = false;
        if (!valid_video_stream_key(key.data(), key.size())) {
            set_error("Unsupported clip path or format",EINVAL);
            return false;
        }
        profile_ = profile;
        // CRITICAL: Clear closing_ BEFORE stream_.open(), because shutdown() sets closing_=true!
        closing_.store(false);
        paused_.store(false);
        seek_request_ms_.store(-1);
        seek_generation_.store(0, std::memory_order_release);
        position_ms_.store(0);
        duration_ms_.store(0);
        audio_played_samples_.store(0);
        audio_base_pts_ms_.store(0);
        reset_diagnostics();
        set_error("");

        return start_worker();
#endif
    }

    bool open_custom(CustomVideoIO io) {
        shutdown();
#ifndef TROFY_HAVE_FFMPEG
        (void)io;
        set_error("Native video decoder not linked");
        return false;
#else
        if (!io.read) { set_error("Missing custom video IO callback"); return false; }
        custom_io_ = io;
        use_custom_io_ = true;
        closing_.store(false);
        paused_.store(false);
        seek_request_ms_.store(-1);
        seek_generation_.store(0, std::memory_order_release);
        position_ms_.store(0);
        duration_ms_.store(0);
        audio_played_samples_.store(0);
        audio_base_pts_ms_.store(0);
        reset_diagnostics();
        set_error("");
        return start_worker();
#endif
    }

    bool running() const { return running_.load(); }
    bool paused() const { return paused_.load(); }

    bool next_frame(YuvFrame& out) {
        if (paused_.load()) return false;
        std::unique_lock lock(mutex_,std::try_to_lock);
        if (!lock || !queued_ || seeking_) return false;
        const auto now=std::chrono::steady_clock::now();
        auto clock_ms=position_ms_.load();
        if(audio_active_ && audio_tick_.time_since_epoch().count())
            clock_ms=audio_clock(clock_ms,std::chrono::duration_cast<std::chrono::microseconds>(now-audio_tick_).count());
        // Drain the backlog in one swap, keeping a small midpoint
        // deadband so jitter does not turn into alternating drops/repeats.
        bool freed = false;
        while(queued_>1 && prefer_next(frame_at(0).pts_ms,frame_at(1).pts_ms,clock_ms)){
            ++diag_.dropped_frames;
            pop_frame();
            freed = true;
        }
        while(queued_ && presentation(frame_at(0).pts_ms,clock_ms)==Presentation::Drop){
            ++diag_.dropped_frames;
            pop_frame();
            freed = true;
        }
        if(!queued_ || frame_at(0).pts_ms>clock_ms+8){
            if (freed) {
                lock.unlock();
                queue_cv_.notify_one();
            }
            return false;
        }
        diag_.sync_ms=frame_at(0).pts_ms-clock_ms;
        if (!presented_) fps_epoch_=now;
        ++presented_;
        auto elapsed=std::chrono::duration_cast<std::chrono::milliseconds>(now-fps_epoch_).count();
        if(elapsed>=1000){
            diag_.actual_fps=static_cast<int>((presented_-1)*1000LL/elapsed);
            fps_epoch_=now;
            presented_=1;
        }
        out = std::move(frame_at(0));
        pop_frame();
        lock.unlock();
        queue_cv_.notify_one();
        return true;
    }

    void seek_delta_ms(int64_t delta_ms) {
        std::lock_guard lock(mutex_);
        if(!running_)return;
        const int64_t dur = duration_ms_.load();
        const int64_t base = seeking_ ? pending_seek_ms_ : clip_time(position_ms_.load(), dur);
        const int64_t clamped = clip_time(base + delta_ms, dur);
        seek_generation_.fetch_add(1, std::memory_order_acq_rel);
        seeking_ = true;
        pending_seek_ms_ = clamped;
        audio_tick_ = {};
        video_ready_ = false;
#ifndef TROFY_HOST_VIDEO_TEST
        ++audio_generation_;
#endif
        seek_request_ms_.store(clamped, std::memory_order_release);
        position_ms_.store(clamped, std::memory_order_release);
        queue_cv_.notify_all();
    }

    void command(const std::string& action) {
        if (action == "stop") { shutdown(); return; }
        if (!running_.load()) return;
        if (action == "pause") paused_.store(true);
        else if (action == "resume") {
            paused_.store(false);
            queue_cv_.notify_all();
        }
        else if (action == "rewind") seek_delta_ms(-10000);
        else if (action == "forward") seek_delta_ms(10000);
    }

    void seek_ms(int64_t target_ms) {
        std::lock_guard lock(mutex_);
        if(!running_)return;
        const int64_t clamped = clip_time(target_ms, duration_ms_.load());
        seek_generation_.fetch_add(1, std::memory_order_acq_rel);
        seeking_ = true;
        pending_seek_ms_ = clamped;
        audio_tick_ = {};
        video_ready_ = false;
#ifndef TROFY_HOST_VIDEO_TEST
        ++audio_generation_;
#endif
        seek_request_ms_.store(clamped, std::memory_order_release);
        position_ms_.store(clamped, std::memory_order_release);
        queue_cv_.notify_all();
    }

    VideoProgress progress() const {
        VideoProgress p;
        p.duration_ms = duration_ms_.load();
        p.paused = paused_.load();
        p.playing = running_.load();
        std::lock_guard<std::mutex> lock(mutex_);
        p.seeking = seeking_;
        p.position_ms = seeking_ ? clip_time(pending_seek_ms_, p.duration_ms)
                                 : clip_time(position_ms_.load(), p.duration_ms);
        p.error = error_;
        return p;
    }

    VideoDiagnostics diagnostics() const {
        std::lock_guard<std::mutex> lock(mutex_);
        auto result=diag_;
        const int error = audio_error_.load(std::memory_order_acquire);
        const auto stage = audio_stage_.load(std::memory_order_relaxed);
        result.audio_status = format_audio_status(stage, error, submitted_.load(std::memory_order_relaxed));
        return result;
    }

    void shutdown() {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            closing_.store(true);
        }
        queue_cv_.notify_all();
        if (thread_started_) {
            pthread_join(thread_, nullptr);
            thread_started_ = false;
        }
        stream_.close();
        release_audio();
        clear_queues();
        active_max_queued_ = 3;
        running_.store(false);
        paused_.store(false);
    }

    ~NativeVideoPlayer() { shutdown(); }
};

} // namespace trofy
