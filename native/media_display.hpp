// GPL-3.0-or-later. Render-thread overlays share EGL with the software UI.
// All textures live strictly in GL memory. QuickJS only receives controls and IDs.
#pragma once
#include "boot_timing.hpp"
#include "demand_artwork.hpp"
#include "platform/ps5/system.hpp"
#include "video_player.hpp"
#include <GL/glcorearb.h>
#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

extern "C" {
extern const unsigned char launch_png[];
extern const unsigned long launch_png_size;
int sceUserServiceGetForegroundUser(int*);
}

namespace trofy {
class MediaDisplay {
    static constexpr const char* vertex = R"(#version 410 core
out vec2 uv;
void main(){
    vec2 p=vec2(float((gl_VertexID<<1)&2),float(gl_VertexID&2));
    gl_Position=vec4(p*2.-1.,0.,1.);
    uv=vec2(p.x,1.-p.y);
})";
    static constexpr const char* fragment = R"(#version 410 core
in vec2 uv;
out vec4 color;
uniform sampler2D imagePlane, uPlane, vPlane;
uniform int mode;
uniform float seconds, alpha;
uniform vec2 fit, surface;
uniform bool hud, fullRange, bt709;

vec3 launch(vec3 base){
    vec2 d=(uv-0.5)*vec2(1.77778,1.);
    float pulse=.65+.35*sin(seconds*2.6);
    float aura=exp(-dot(d,d)*14.)*pulse;
    float x=d.x+.36*d.y;
    float phase=fract(seconds*.42);
    float shine=1.-smoothstep(0.,.085,abs(x-mix(-.55,.55,phase)));
    float mask=smoothstep(.34,.76,base.r)*(1.-smoothstep(.17,.36,length(d)));
    vec3 lit=base+vec3(.015,.11,.16)*aura+vec3(.36,.32,.26)*shine*mask;
    vec2 bar=vec2(d.x,uv.y-.89);
    float edge=length(vec2(max(0.,abs(bar.x)-.156),bar.y));
    float gleam=1.-smoothstep(.0,.09,abs(bar.x-.25*sin(seconds*2.4-1.57)));
    lit+=vec3(.08,.47,.85)*exp(-edge*85.)*(.12+.3*gleam);
    lit=mix(lit,vec3(.86,.96,1.),(1.-smoothstep(.002,.0034,edge))*(.24+.76*gleam));
    return mix(base,lit,smoothstep(0.,.14,seconds));
}
vec4 kernel(float f){
    vec4 x=vec4(1.+f,f,1.-f,2.-f)*3.14159265;
    x=max(x,vec4(.00001));
    vec4 w=2.*sin(x)*sin(x*.5)/(x*x);
    return w/dot(w,vec4(1.));
}
vec3 photo(vec2 p){
    vec2 size=vec2(textureSize(imagePlane,0));
    if(all(equal(size,surface*fit)))return texture(imagePlane,p).bgr;
    vec2 at=p*size-.5;
    vec4 a=kernel(fract(at.x)),b=kernel(fract(at.y));
    vec2 origin=floor(at)-.5;
    vec3 rgb=vec3(0.);
    for(int j=0;j<4;j++)for(int i=0;i<4;i++)
        rgb+=texture(imagePlane,(origin+vec2(i,j))/size).bgr*a[i]*b[j];
    return rgb;
}
void main(){
    if(mode==0){color=vec4(launch(texture(imagePlane,uv).bgr),alpha);return;}
    // Leave exact logical HUD safe bars (top 92px, bottom 116px on 1600x900) visible over media.
    if(hud&&(uv.y<92./900.||uv.y>784./900.))discard;
    vec2 p=(uv-.5)/fit+.5;
    if(any(lessThan(p,vec2(0.)))||any(greaterThan(p,vec2(1.)))){color=vec4(0.,0.,0.,1.);return;}
    if(mode==2){color=vec4(photo(p),1.);return;}
    // mode==5: 3-plane YUV420P GPU conversion (zero CPU scaling bottleneck).
    float y=texture(imagePlane,p).r;
    float u=texture(uPlane,p).r-128./255.;
    float v=texture(vPlane,p).r-128./255.;
    if(!fullRange){y=(y-16./255.)*(255./219.);u*=255./224.;v*=255./224.;}
    if(bt709){
        color=vec4(y+1.5748*v, y-0.187324*u-0.468124*v, y+1.8556*u, 1.);
    }else{
        color=vec4(y+1.402*v, y-0.344136*u-0.714136*v, y+1.772*u, 1.);
    }
})";

    struct CachedTexture {
        std::string key;
        GLuint texture = 0;
        unsigned width = 0;
        unsigned height = 0;
        std::uint64_t touched = 0;
    };
    static constexpr std::size_t kMaxCachedPhotos = 4;

    GLuint program_ = 0, vao_ = 0, launch_ = 0;
    GLuint y_tex_ = 0, u_tex_ = 0, v_tex_ = 0;
    std::vector<CachedTexture> photo_cache_;
    std::uint64_t cache_tick_ = 0;

    int width_ = 0, height_ = 0;
    unsigned mediaW_ = 0, mediaH_ = 0;
    bool hud_ = true, fullRange_ = false, bt709_ = true;
    std::string activePhotoKey_;
    GLuint activePhotoTex_ = 0;

    NativeVideoPlayer player_;
    BootTiming boot_;
    static inline MediaDisplay* instance_ = nullptr;

    static auto now() { return hui::sys::monotonic_us(); }
    static void drop(GLuint& texture) {
        if (texture) glDeleteTextures(1, &texture);
        texture = 0;
    }
    static void bind(GLuint& texture) {
        if (texture) { glBindTexture(GL_TEXTURE_2D, texture); return; }
        glGenTextures(1, &texture);
        glBindTexture(GL_TEXTURE_2D, texture);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    }
    static void upload(GLuint& texture, const void* data, int w, int h, GLenum format = GL_RGBA, GLenum storage = GL_RGBA8) {
        bind(texture);
        if (format == GL_RGBA) glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
        glTexImage2D(GL_TEXTURE_2D, 0, storage, w, h, 0, format, GL_UNSIGNED_BYTE, data);
    }

    CachedTexture* findCached(const std::string& key) {
        for (auto& entry : photo_cache_) {
            if (entry.key == key && entry.texture) {
                entry.touched = ++cache_tick_;
                return &entry;
            }
        }
        return nullptr;
    }

    CachedTexture* uploadToPhotoCache(const std::string& key, const trofy::OriginalImage& image) {
        if (key.empty() || image.argb.empty() || !image.width || !image.height) return nullptr;
        if (auto* existing = findCached(key)) return existing;
        while (photo_cache_.size() >= kMaxCachedPhotos) {
            auto oldest = std::min_element(photo_cache_.begin(), photo_cache_.end(),
                [](const CachedTexture& a, const CachedTexture& b) { return a.touched < b.touched; });
            if (oldest == photo_cache_.end()) break;
            if (activePhotoTex_ == oldest->texture) { activePhotoTex_ = 0; activePhotoKey_.clear(); }
            drop(oldest->texture);
            photo_cache_.erase(oldest);
        }
        CachedTexture entry;
        entry.key = key;
        entry.width = image.width;
        entry.height = image.height;
        entry.touched = ++cache_tick_;
        glActiveTexture(GL_TEXTURE0);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
        glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
        upload(entry.texture, image.argb.data(), static_cast<int>(image.width), static_cast<int>(image.height));
        photo_cache_.push_back(std::move(entry));
        return &photo_cache_.back();
    }

    void preuploadReadyPhotos() {
        auto keys = trofy_take_ready_photos();
        for (const auto& key : keys) {
            if (findCached(key)) continue;
            if (const auto* img = trofy_cached_photo(key)) {
                (void)uploadToPhotoCache(key, *img);
            }
        }
    }

    void clearPhotoCache() {
        for (auto& entry : photo_cache_) drop(entry.texture);
        photo_cache_.clear();
        activePhotoTex_ = 0;
        activePhotoKey_.clear();
    }

    GLint uniform(const char* name) { return glGetUniformLocation(program_, name); }

    void paint(GLuint texture, int mode, float opacity, float seconds = 0) {
        if (!texture || !program_) return;
        glViewport(0, 0, width_, height_);
        glDisable(GL_DEPTH_TEST);
        glDisable(GL_SCISSOR_TEST);
        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        glUseProgram(program_);
        glBindVertexArray(vao_);
        glUniform1i(uniform("imagePlane"), 0);
        glUniform1i(uniform("uPlane"), 1);
        glUniform1i(uniform("vPlane"), 2);
        glUniform1i(uniform("mode"), mode);
        glUniform1f(uniform("alpha"), opacity);
        glUniform1f(uniform("seconds"), seconds);
        glUniform1i(uniform("hud"), hud_);
        glUniform1i(uniform("fullRange"), fullRange_);
        glUniform1i(uniform("bt709"), bt709_);
        const float ratio = mediaH_ ? float(mediaW_) * height_ / (float(mediaH_) * width_) : 1.f;
        glUniform2f(uniform("surface"), float(width_), float(height_));
        glUniform2f(uniform("fit"), std::min(1.f, ratio), std::min(1.f, 1.f / ratio));
        glActiveTexture(GL_TEXTURE2); glBindTexture(GL_TEXTURE_2D, v_tex_);
        glActiveTexture(GL_TEXTURE1); glBindTexture(GL_TEXTURE_2D, u_tex_);
        glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, texture);
        glDrawArrays(GL_TRIANGLES, 0, 3);
        glDisable(GL_BLEND);
    }

    void showPhoto(const std::string& key, bool showHud) {
        hud_ = showHud;
        if (key.empty()) {
            activePhotoKey_.clear();
            activePhotoTex_ = 0;
            return;
        }
        if (key == activePhotoKey_ && activePhotoTex_) return;
        // Frame-1 instant 4K hit from bounded GL texture LRU cache.
        if (auto* cached = findCached(key)) {
            activePhotoKey_ = cached->key;
            activePhotoTex_ = cached->texture;
            mediaW_ = cached->width;
            mediaH_ = cached->height;
            return;
        }
        const auto* img = trofy_cached_photo(key);
        if (!img) img = trofy_active_photo(key);
        if (!img) return;
        if (auto* uploaded = uploadToPhotoCache(key, *img)) {
            activePhotoKey_ = uploaded->key;
            activePhotoTex_ = uploaded->texture;
            mediaW_ = uploaded->width;
            mediaH_ = uploaded->height;
        }
    }

    void videoFrame() {
        YuvFrame frame;
        if (!player_.next_frame(frame)) return;
        const int cw = frame.width / 2, ch = frame.height / 2;
        if (static_cast<int>(mediaW_) != frame.width || static_cast<int>(mediaH_) != frame.height) {
            drop(y_tex_); drop(u_tex_); drop(v_tex_);
        }
        fullRange_ = frame.full_range;
        bt709_ = frame.bt709;
        mediaW_ = static_cast<unsigned>(frame.width);
        mediaH_ = static_cast<unsigned>(frame.height);

        glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
        glActiveTexture(GL_TEXTURE0);
        glPixelStorei(GL_UNPACK_ROW_LENGTH, frame.stride_y);
        if (!y_tex_) upload(y_tex_, frame.y.data(), frame.width, frame.height, GL_RED, GL_R8);
        else { bind(y_tex_); glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, frame.width, frame.height, GL_RED, GL_UNSIGNED_BYTE, frame.y.data()); }

        glActiveTexture(GL_TEXTURE1);
        glPixelStorei(GL_UNPACK_ROW_LENGTH, frame.stride_uv);
        if (!u_tex_) upload(u_tex_, frame.u.data(), cw, ch, GL_RED, GL_R8);
        else { bind(u_tex_); glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, cw, ch, GL_RED, GL_UNSIGNED_BYTE, frame.u.data()); }

        glActiveTexture(GL_TEXTURE2);
        if (!v_tex_) upload(v_tex_, frame.v.data(), cw, ch, GL_RED, GL_R8);
        else { bind(v_tex_); glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, cw, ch, GL_RED, GL_UNSIGNED_BYTE, frame.v.data()); }

        glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    }

    void stopVideo() {
        player_.shutdown();
        drop(y_tex_); drop(u_tex_); drop(v_tex_);
    }

    static std::string argument(JSContext* ctx, JSValueConst value) {
        std::size_t size = 0;
        auto str = JS_ToCStringLen(ctx, &size, value);
        std::string result = str && size < 160 ? std::string(str, size) : "";
        JS_FreeCString(ctx, str);
        return result;
    }

    static JSValue call(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv, int action) {
        if (!instance_) return JS_UNDEFINED;
        auto& self = *instance_;
        if (action == 4) return JS_NewBool(ctx, self.player_.running());
        if (action == 7) {
            auto info = self.player_.progress();
            auto obj = JS_NewObject(ctx);
            JS_SetPropertyStr(ctx, obj, "positionMs", JS_NewInt64(ctx, info.position_ms));
            JS_SetPropertyStr(ctx, obj, "durationMs", JS_NewInt64(ctx, info.duration_ms));
            JS_SetPropertyStr(ctx, obj, "paused", JS_NewBool(ctx, info.paused));
            JS_SetPropertyStr(ctx, obj, "playing", JS_NewBool(ctx, info.playing));
            if (!info.error.empty()) JS_SetPropertyStr(ctx, obj, "error", JS_NewString(ctx, info.error.c_str()));
            return obj;
        }
        if (argc < 1) return JS_UNDEFINED;
        // Post-boot transition() is intentionally a deterministic no-op (zero mid-shift fade).
        if (action == 0) return JS_UNDEFINED;
        auto value = argument(ctx, argv[0]);
        if (action == 1 && argc == 2) {
            self.showPhoto(value, JS_ToBool(ctx, argv[1]));
            return JS_UNDEFINED;
        }
        if (action == 2) {
            self.stopVideo();
            self.activePhotoKey_.clear();
            self.activePhotoTex_ = 0;
            int user = -1;
            const unsigned profile = (!sceUserServiceGetForegroundUser(&user) && user >= 0) ? static_cast<unsigned>(user) : 0u;
            return JS_NewBool(ctx, self.player_.open(profile, value));
        }
        if (action == 3) {
            if (value == "dismiss") {
                self.stopVideo();
                self.showPhoto("", false);
            } else if (value == "stop") {
                self.stopVideo();
            } else {
                self.player_.command(value);
            }
            return JS_UNDEFINED;
        }
        if (action == 5) {
            return JS_NewBool(ctx, self.findCached(value) != nullptr);
        }
        if (action == 6) {
            if (!self.findCached(value)) {
                if (const auto* img = trofy_cached_photo(value)) {
                    (void)self.uploadToPhotoCache(value, *img);
                }
            }
            return JS_UNDEFINED;
        }
        return JS_UNDEFINED;
    }

public:
    bool init(int w, int h) {
        width_ = w;
        height_ = h;
        instance_ = this;
        program_ = glCreateProgram();
        for (bool isVertex : {true, false}) {
            GLuint shader = glCreateShader(isVertex ? GL_VERTEX_SHADER : GL_FRAGMENT_SHADER);
            const char* code = isVertex ? vertex : fragment;
            glShaderSource(shader, 1, &code, nullptr);
            glCompileShader(shader);
            glAttachShader(program_, shader);
            glDeleteShader(shader);
        }
        glLinkProgram(program_);
        GLint linked = 0;
        glGetProgramiv(program_, GL_LINK_STATUS, &linked);
        if (!linked) return false;
        glGenVertexArrays(1, &vao_);
        OriginalImage image;
        if (!original_raster({launch_png, launch_png + launch_png_size}, image)) return false;
        glActiveTexture(GL_TEXTURE0);
        upload(launch_, image.argb.data(), static_cast<int>(image.width), static_cast<int>(image.height));
        boot_.start = now();
        paint(launch_, 0, 1, 0);
        return glGetError() == GL_NO_ERROR;
    }

    static void install(JSContext* ctx) {
        auto global = JS_GetGlobalObject(ctx);
        auto api = JS_NewObject(ctx);
        const char* names[] = {"transition", "photo", "video", "control", "playing", "hasPhoto", "prefetchPhoto", "progress"};
        const int arities[] = {1, 2, 1, 1, 0, 1, 1, 0};
        for (int i = 0; i < 8; i++)
            JS_SetPropertyStr(ctx, api, names[i], JS_NewCFunctionMagic(ctx, call, names[i], arities[i], JS_CFUNC_generic_magic, i));
        JS_SetPropertyStr(ctx, global, "__trofyDisplay", api);
        JS_FreeValue(ctx, global);
    }

    void animateBoot() {
        paint(launch_, 0, 1, float(now() - boot_.start) / 1000000.f);
    }

    void draw(bool ready) {
        const auto clock = now();
        if (launch_) {
            const auto opacity = boot_.opacity(clock, ready);
            if (opacity > 0) paint(launch_, 0, opacity, float(clock - boot_.start) / 1000000.f);
            else drop(launch_);
            return;
        }
        preuploadReadyPhotos();
        if (player_.running()) videoFrame();
        if (player_.running() && y_tex_) paint(y_tex_, 5, 1);
        else if (activePhotoTex_) paint(activePhotoTex_, 2, 1);
    }

    void release() {
        stopVideo();
        clearPhotoCache();
        drop(launch_);
        if (program_) glDeleteProgram(program_);
        if (vao_) glDeleteVertexArrays(1, &vao_);
        program_ = 0;
        vao_ = 0;
        instance_ = nullptr;
    }
};
}
