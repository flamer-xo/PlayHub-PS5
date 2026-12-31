// GPL-3.0-or-later. Render-thread overlays share EGL with the software UI.
// All textures live strictly in GL memory. QuickJS only receives controls and IDs.
#pragma once
#include "boot_timing.hpp"
#include "display_mode.hpp"
#include "ui_viewport.hpp"
#include "demand_artwork.hpp"
#include "platform/ps5/system.hpp"
#include "video_player.hpp"
#include <GL/glcorearb.h>
#include "media_upload.hpp"
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

extern "C" {
extern const unsigned char launch_png[];
extern const unsigned long launch_png_size;
int sceUserServiceGetForegroundUser(int*);
}

namespace trofy {
class MediaDisplay {
    static constexpr const char* vertex = R"(#version 430 core
out vec2 uv;
void main(){
    vec2 p=vec2(float((gl_VertexID<<1)&2),float(gl_VertexID&2));
    gl_Position=vec4(p*2.-1.,0.,1.);
    uv=vec2(p.x,1.-p.y);
})";
    static constexpr const char* fragment = R"(#version 430 core
in vec2 uv;
out vec4 color;
uniform sampler2D imagePlane, hudPlane;
layout(std430,binding=0) readonly buffer Video { uint words[]; };
uniform ivec2 visible;
uniform ivec4 planes; // Y/UV row pitches and U/V offsets, in words

float sampleAt(ivec2 xy,int offset,int pitch,int bits){
    int shift=bits==8 ? 2 : 1;
    uint word=words[offset+xy.y*pitch+(xy.x>>shift)];
    int lane=bits==8 ? (xy.x&3)*8 : (xy.x&1)*16;
    uint mask=(1u<<bits)-1u;
    return float((word>>lane)&mask)/float(mask);
}
float planeAt(vec2 p,ivec2 extent,int offset,int pitch,int bits,vec2 shift){
    vec2 pos=clamp(p*vec2(extent)+shift,vec2(0.),vec2(extent-1));
    ivec2 lo=ivec2(pos),hi=min(lo+1,extent-1);
    vec2 t=fract(pos);
    return mix(mix(sampleAt(lo,offset,pitch,bits),sampleAt(ivec2(hi.x,lo.y),offset,pitch,bits),t.x),
               mix(sampleAt(ivec2(lo.x,hi.y),offset,pitch,bits),sampleAt(hi,offset,pitch,bits),t.x),t.y);
}
vec4 catmullRomWeights(float f){
    float f2=f*f, f3=f2*f;
    return vec4(
        -0.5*f + f2 - 0.5*f3,
        1.0 - 2.5*f2 + 1.5*f3,
        0.5*f + 2.0*f2 - 1.5*f3,
        -0.5*f2 + 0.5*f3
    );
}
uniform int mode, bitDepth, colorSpace, transfer;
uniform float seconds, alpha;
uniform vec2 fit, surface, hudBounds;
uniform bool hud, fullRange, bt709, chromaLeft;

float lumaAt(vec2 p,ivec2 extent,int offset,int pitch,int bits){
    vec2 outSize=surface*fit;
    if(outSize.x<=float(extent.x)+0.5 && outSize.y<=float(extent.y)+0.5)
        return planeAt(p,extent,offset,pitch,bits,vec2(-0.5));
    vec2 pos=p*vec2(extent)-0.5;
    ivec2 base=ivec2(floor(pos));
    vec2 f=fract(pos);
    vec4 wx=catmullRomWeights(f.x);
    vec4 wy=catmullRomWeights(f.y);
    float sum=0.0;
    float lo=1.0, hi=0.0;
    for(int j=-1;j<=2;j++){
        int yy=clamp(base.y+j,0,extent.y-1);
        float row=0.0;
        for(int i=-1;i<=2;i++){
            int xx=clamp(base.x+i,0,extent.x-1);
            float s=sampleAt(ivec2(xx,yy),offset,pitch,bits);
            if(i>=0&&i<=1&&j>=0&&j<=1){lo=min(lo,s);hi=max(hi,s);}
            row+=s*wx[i+1];
        }
        sum+=row*wy[j+1];
    }
    return clamp(sum,lo,hi);
}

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
    if(all(equal(size,surface*fit)))return texture(imagePlane,p).rgb;
    vec2 at=p*size-.5;
    vec4 a=kernel(fract(at.x)),b=kernel(fract(at.y));
    vec2 origin=floor(at)-.5;
    vec3 rgb=vec3(0.);
    for(int j=0;j<4;j++)for(int i=0;i<4;i++)
        rgb+=texture(imagePlane,(origin+vec2(i,j))/size).rgb*a[i]*b[j];
    return rgb;
}
vec3 pqEotf(vec3 v){
    const float m1=2610./16384., m2=(2523./4096.)*128.;
    const float c1=3424./4096., c2=(2413./4096.)*32., c3=(2392./4096.)*32.;
    vec3 p=pow(max(clamp(v,0.,1.),vec3(1e-6)),vec3(1./m2));
    vec3 num=max(p-vec3(c1),vec3(0.));
    vec3 den=max(vec3(c2)-vec3(c3)*p,vec3(1e-6));
    return pow(max(num/den,vec3(1e-6)),vec3(1./m1))*10000.*step(vec3(1e-6),num);
}
vec3 hlgInvOetf(vec3 e){
    e=clamp(e,0.,1.);
    const float a=.17883277, b=1.-4.*a, c=.55991073;
    vec3 lo=(e*e)/3.;
    vec3 hi=(exp((e-vec3(c))/a)+vec3(b))/12.;
    return mix(lo,hi,step(vec3(.5),e));
}
vec3 srgbOetf(vec3 lin){
    lin=clamp(lin,0.,1.);
    return mix(lin*12.92,1.055*pow(max(lin,vec3(1e-6)),vec3(1./2.4))-0.055,step(vec3(.0031308),lin));
}
vec3 bt2020ToBt709(vec3 c){
    return vec3(
        1.6605*c.r-0.5876*c.g-0.0728*c.b,
        -0.1246*c.r+1.1329*c.g-0.0083*c.b,
        -0.0182*c.r-0.1006*c.g+1.1187*c.b
    );
}
vec3 gamutCompressNegatives(vec3 c){
    const vec3 lumaW=vec3(0.2126,0.7152,0.0722);
    float luma=max(dot(c,lumaW),0.0);
    float minC=min(min(c.r,c.g),c.b);
    if(minC<0.0 && luma>minC)c=mix(vec3(luma),c,luma/(luma-minC));
    return max(c,vec3(0.0));
}
vec3 toneMapFilmic(vec3 c){
    const vec3 lumaW=vec3(0.2126,0.7152,0.0722);
    c=gamutCompressNegatives(c);
    // Monotonic soft-knee filmic rolloff calibrated for 203-nit SDR white and 4000-nit HDR peak.
    float lum=max(dot(c,lumaW),1e-6);
    float x=lum*0.70;
    const float knee=0.45, peak=14.0;
    float tm=x;
    if(x>knee){
        float t=x-knee;
        const float k=1.0-knee;
        const float p=peak-knee;
        const float coeff=(p-k)/(k*p);
        tm=min(knee+t/(1.0+t*coeff),1.0);
    }
    vec3 mapped=c*(tm/lum);
    float maxC=max(max(mapped.r,mapped.g),mapped.b);
    if(maxC>1.0){
        float sat=tm<1.0 ? clamp((1.0-tm)/max(maxC-tm,1e-6),0.0,1.0) : 0.0;
        mapped=mix(vec3(tm),mapped,sat);
    }
    return clamp(mapped,0.0,1.0);
}
void main(){
    if(mode==0){color=vec4(launch(texture(imagePlane,uv).bgr),alpha);return;}
    // Leave exact logical HUD safe bars (top 92px, bottom 116px on 1600x900) visible over media.
    if(hud&&(uv.y<hudBounds.x||uv.y>hudBounds.y)){
        if(mode==2)discard;
        // The two opaque software bars share a compact texture. Composite
        // them in the video draw, skipping YUV conversion underneath.
        float row=uv.y*900.;
        row=row<92. ? clamp(row,.5,91.5) : clamp(row-692.,92.5,207.5);
        color=vec4(texture(hudPlane,vec2(uv.x,row/208.)).bgr,1.);
        return;
    }
    vec2 p=(uv-.5)/fit+.5;
    if(any(lessThan(p,vec2(0.)))||any(greaterThan(p,vec2(1.)))){color=vec4(0.,0.,0.,1.);return;}
    if(mode==2){color=vec4(photo(p).bgr,1.);return;}
    // mode==5: 3-plane YUV420P 8/10/12-bit GPU conversion + BT.601/709/2020 + PQ/HLG HDR tone-mapping.
    float y=lumaAt(p,visible,0,planes.x,bitDepth);
    vec2 chromaShift=chromaLeft ? vec2(-0.25,-0.5) : vec2(-0.5,-0.5);
    float u=planeAt(p,visible/2,planes.z,planes.y,bitDepth,chromaShift);
    float v=planeAt(p,visible/2,planes.w,planes.y,bitDepth,chromaShift);
    if(bitDepth==10){
        if(!fullRange){y=(y-64./1023.)*(1023./876.);u=(u-512./1023.)*(1023./896.);v=(v-512./1023.)*(1023./896.);}
        else{u-=512./1023.;v-=512./1023.;}
    }else if(bitDepth==12){
        if(!fullRange){y=(y-256./4095.)*(4095./3504.);u=(u-2048./4095.)*(4095./3584.);v=(v-2048./4095.)*(4095./3584.);}
        else{u-=2048./4095.;v-=2048./4095.;}
    }else{
        if(!fullRange){y=(y-16./255.)*(255./219.);u=(u-128./255.)*(255./224.);v=(v-128./255.)*(255./224.);}
        else{u-=128./255.;v-=128./255.;}
    }
    vec3 rgb;
    if(colorSpace==2){
        rgb=vec3(y+1.4746*v, y-0.164553*u-0.571353*v, y+1.8814*u);
    }else if(colorSpace==1||bt709){
        rgb=vec3(y+1.5748*v, y-0.187324*u-0.468124*v, y+1.8556*u);
    }else{
        rgb=vec3(y+1.402*v, y-0.344136*u-0.714136*v, y+1.772*u);
    }
    if(transfer==1){
        // BT.2020 PQ (ST 2084) -> linear nits / 203 -> BT.709 gamut -> filmic SDR tone-map -> sRGB.
        vec3 lin=pqEotf(rgb)/203.;
        if(colorSpace==2)lin=bt2020ToBt709(lin);
        rgb=srgbOetf(toneMapFilmic(lin));
    }else if(transfer==2){
        // HLG (ARIB STD-B67, 1000-nit ref OOTF gamma 1.2) -> BT.709 gamut -> filmic SDR tone-map -> sRGB.
        vec3 lin=hlgInvOetf(rgb);
        float ys=max(dot(lin,colorSpace==2?vec3(0.2627,0.6780,0.0593):vec3(0.2126,0.7152,0.0722)),1e-6);
        lin*=pow(ys,0.2)*(1000./203.);
        if(colorSpace==2)lin=bt2020ToBt709(lin);
        rgb=srgbOetf(toneMapFilmic(lin));
    }else if(colorSpace==2){
        vec3 lin=pow(max(clamp(rgb,0.,1.),vec3(1e-6)),vec3(2.2));
        rgb=srgbOetf(gamutCompressNegatives(bt2020ToBt709(lin)));
    }
    color=vec4(clamp(rgb,0.,1.),1.);
})";

    struct CachedTexture {
        std::string key;
        GLuint texture = 0;
        unsigned width = 0;
        unsigned height = 0;
        std::uint64_t touched = 0;
    };
    static constexpr std::size_t kMaxCachedPhotos = 1;

    GLuint program_ = 0, vao_ = 0, launch_ = 0;
    GLuint buffers_[3]{};
    PlaneRotation rotation_;
    GLuint hudTex_=0;
    HudRefresh refresh_;
    StageAverage upload_,ui_,loop_;
    void releasePlanes(){
        glDeleteBuffers(3,buffers_);
        for(auto& buffer:buffers_)buffer=0;
        rotation_={};
    }
    std::vector<CachedTexture> photo_cache_;
    std::uint64_t cache_tick_ = 0;

    int width_ = 0, height_ = 0;
    unsigned mediaW_ = 0, mediaH_ = 0;
    int bitDepth_ = 8, colorSpace_ = 1, transfer_ = 0;
    bool hud_ = true, fullRange_ = false, bt709_ = true, chromaLeft_ = true;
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
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, 0);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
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
        GLint limit = 0;
        glGetIntegerv(GL_MAX_TEXTURE_SIZE, &limit);
        if (limit <= 0 || image.width > static_cast<unsigned>(limit) || image.height > static_cast<unsigned>(limit)
            || image.argb.size() != std::size_t(image.width) * image.height) return nullptr;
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
        bind(entry.texture);
        upload_photo(image.argb.data(), static_cast<int>(image.width), static_cast<int>(image.height));
        if (!entry.texture || glGetError() != GL_NO_ERROR) {
            drop(entry.texture);
            return nullptr;
        }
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

    struct Locations {
        GLint mode,bitDepth,colorSpace,transfer,alpha,seconds,hud,hudBounds,fullRange,bt709,chromaLeft,fit,visible,planes;
    } locations_{};

    GLint uniform(const char* name) { return glGetUniformLocation(program_, name); }

    void paint(GLuint texture, int mode, float opacity, float seconds = 0) {
        if ((!texture && mode!=5) || !program_) return;
        glViewport(0, 0, width_, height_);
        glDisable(GL_DEPTH_TEST);
        glDisable(GL_SCISSOR_TEST);
        if(mode==5)glDisable(GL_BLEND);
        else glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        glUseProgram(program_);
        glBindVertexArray(vao_);
        glUniform1i(locations_.mode, mode);
        glUniform1i(locations_.bitDepth, bitDepth_);
        glUniform1i(locations_.colorSpace, colorSpace_);
        glUniform1i(locations_.transfer, transfer_);
        glUniform1f(locations_.alpha, opacity);
        glUniform1f(locations_.seconds, seconds);
        glUniform1i(locations_.hud, hud_ && (mode!=5 || hudTex_));
        glActiveTexture(GL_TEXTURE3); glBindTexture(GL_TEXTURE_2D,hudTex_);
        glUniform2f(locations_.hudBounds,UiViewport::design_y(92)/UiViewport::height,
                    UiViewport::design_y(784)/UiViewport::height);
        glUniform1i(locations_.fullRange, fullRange_);
        glUniform1i(locations_.bt709, bt709_);
        glUniform1i(locations_.chromaLeft, chromaLeft_);
        const float ratio = mediaH_ ? float(mediaW_) * height_ / (float(mediaH_) * width_) : 1.f;
        glUniform2f(locations_.fit, std::min(1.f, ratio), std::min(1.f, 1.f / ratio));
        if(mode==5)glBindBufferBase(GL_SHADER_STORAGE_BUFFER,0,buffers_[rotation_.slot]);
        glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, texture);
        glDrawArrays(GL_TRIANGLES, 0, 3);
        glDisable(GL_BLEND);
    }

    void showPhoto(const std::string& key, bool showHud) {
        hud_ = showHud;
        if (key.empty()) {
            clearPhotoCache();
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
        activePhotoKey_.clear();
        activePhotoTex_ = 0;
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

        if(!rotation_.matches(frame.width,frame.height,frame.bit_depth))releasePlanes();
        if(!rotation_.advance(frame.width,frame.height,frame.bit_depth,frame.pts_ms))return;
        auto& slot=buffers_[rotation_.slot];
        const auto start=now();
        fullRange_ = frame.full_range;
        bt709_ = frame.bt709;
        chromaLeft_ = frame.chroma_left;
        bitDepth_ = frame.bit_depth;
        colorSpace_ = frame.colorspace;
        transfer_ = frame.transfer;
        mediaW_ = static_cast<unsigned>(frame.width);
        mediaH_ = static_cast<unsigned>(frame.height);

        const VideoLayout layout(frame);
        if(!slot)glGenBuffers(1,&slot);
        glBindBuffer(GL_SHADER_STORAGE_BUFFER,slot);
        // Orphan before unsynchronized access, including after a seek or slow swap.
        glBufferData(GL_SHADER_STORAGE_BUFFER,layout.size,nullptr,GL_STREAM_DRAW);
        auto* dst=glMapBufferRange(GL_SHADER_STORAGE_BUFFER,0,layout.size,
            GL_MAP_WRITE_BIT|GL_MAP_INVALIDATE_BUFFER_BIT|GL_MAP_UNSYNCHRONIZED_BIT);
        if(!dst){releasePlanes();return;}
        layout.write(dst,frame);
        if(!glUnmapBuffer(GL_SHADER_STORAGE_BUFFER)){releasePlanes();return;}
        glUseProgram(program_);
        glUniform2i(locations_.visible,frame.width,frame.height);
        glUniform4i(locations_.planes,layout.yPitch,layout.uvPitch,layout.uOffset,layout.vOffset);
        upload_.sample((now()-start)/1000.0);
    }

    void stopVideo() {
        player_.shutdown();
        releasePlanes();
        drop(hudTex_);
        refresh_={};
        upload_={}; ui_={}; loop_={};
        bitDepth_ = 8;
        colorSpace_ = 1;
        transfer_ = 0;
        chromaLeft_ = true;
    }

    static std::string argument(JSContext* ctx, JSValueConst value) {
        std::size_t size = 0;
        auto str = JS_ToCStringLen(ctx, &size, value);
        std::string result = str && size < 248 ? std::string(str, size) : "";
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
            JS_SetPropertyStr(ctx, obj, "seeking", JS_NewBool(ctx, info.seeking));
            const auto d=self.player_.diagnostics();
            auto telemetry=d.video_codec+" · "+std::to_string(d.width)+"×"+std::to_string(d.height)
                +" · "+std::to_string(d.actual_fps)+"/"+std::to_string(d.target_fps)
                +" fps · "+std::to_string(d.sync_ms)+" ms";
            char stages[256]{};
            std::snprintf(stages,sizeof(stages),
                " · dec %.1fms · upl %.1fms · ui %.1fms · loop %.1fms",
                d.decode.ms,self.upload_.ms,self.ui_.ms,self.loop_.ms);
            telemetry+=stages;
            telemetry+=" · "+d.audio_status;
            char detail[192]{};
            std::snprintf(detail,sizeof(detail),
                " · thr:%d/%d d:%.1f io:%.1f sk:%llu drp:%llu fmt:%s",
                d.active_thread_type,d.thread_count,d.decode.ms,d.io_read.ms,
                static_cast<unsigned long long>(d.avio_seeks),
                static_cast<unsigned long long>(d.dropped_frames),
                d.pix_fmt.empty()?"?":d.pix_fmt.c_str());
            telemetry+=detail;
            JS_SetPropertyStr(ctx,obj,"telemetry",JS_NewString(ctx,telemetry.c_str()));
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
            self.clearPhotoCache();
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
                if(value=="rewind" || value=="forward")self.rotation_.pts=-1;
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
        glUseProgram(program_);
        glUniform1i(uniform("imagePlane"), 0);
        glUniform1i(uniform("hudPlane"),3);
        glUniform2f(uniform("surface"), float(width_), float(height_));
        locations_={
            uniform("mode"),uniform("bitDepth"),uniform("colorSpace"),uniform("transfer"),
            uniform("alpha"),uniform("seconds"),uniform("hud"),uniform("hudBounds"),
            uniform("fullRange"),uniform("bt709"),uniform("chromaLeft"),uniform("fit"),uniform("visible"),uniform("planes")
        };
        glGenVertexArrays(1, &vao_);
        OriginalImage image;
        if (!original_raster({launch_png, launch_png + launch_png_size}, image)) return false;
        glActiveTexture(GL_TEXTURE0);
        bind(launch_);
        upload_rows(static_cast<int>(image.width), static_cast<int>(image.height), GL_RGBA, image.argb.data(), GL_RGBA8);
        boot_.start = now();
        paint(launch_, 0, 1, 0);
        return glGetError() == GL_NO_ERROR;
    }

    static void install(JSContext* ctx) {
        auto global = JS_GetGlobalObject(ctx);
        auto api = JS_NewObject(ctx);
        const auto mode=std::to_string(active_mode.width)+"x"+std::to_string(active_mode.height)
            +" @ "+(active_mode.hz ? std::to_string(active_mode.hz)+" Hz" : "unknown Hz");
        JS_SetPropertyStr(ctx,api,"displayMode",JS_NewString(ctx,mode.c_str()));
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

    bool playingVideo() const { return !launch_ && player_.running(); }
    bool refreshHud(bool changed,int64_t time) {
        return refresh_.due(hud_,changed,time);
    }
    void cacheHud(const std::uint32_t* pixels) {
        glActiveTexture(GL_TEXTURE0);
        const bool allocate=!hudTex_;
        bind(hudTex_);
        if(allocate)upload_rows(1600,208,GL_RGBA,nullptr,GL_RGBA8);
        upload_rows(1600,92,GL_RGBA,pixels);
        upload_rows(1600,116,GL_RGBA,pixels+784*1600,0,92);
    }
    void drawVideo(double ui_ms) {
        // Report cost per HUD update. Idle frames would dilute it to
        // almost zero by the time the next one-second poll reads it.
        if(!hud_)ui_={};
        else if(ui_ms>0)ui_.sample(ui_ms);
        videoFrame();
        if(buffers_[rotation_.slot])paint(0,5,1);
        else {
            glDisable(GL_SCISSOR_TEST);
            glClearColor(0,0,0,1);
            glClear(GL_COLOR_BUFFER_BIT);
        }
    }
    void recordLoop(double ms){ loop_.sample(ms); }

    void draw(bool ready) {
        const auto clock = now();
        if (launch_) {
            const auto opacity = boot_.opacity(clock, ready);
            if (opacity > 0) paint(launch_, 0, opacity, float(clock - boot_.start) / 1000000.f);
            else drop(launch_);
            return;
        }
        preuploadReadyPhotos();
        if (activePhotoTex_) paint(activePhotoTex_, 2, 1);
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
