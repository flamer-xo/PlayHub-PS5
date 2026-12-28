// GPL-3.0-or-later. Render-thread overlays share EGL with the software UI.
// All textures are in GL memory. QuickJS only receives controls and IDs.
#pragma once
#include "clip_player.hpp"
#include "boot_timing.hpp"
#include "demand_artwork.hpp"
#include "platform/ps5/system.hpp"
#include <GL/glcorearb.h>

extern "C" {
extern const unsigned char launch_png[];
extern const unsigned long launch_png_size;
}
namespace trofy {
class MediaDisplay {
    static constexpr const char* vertex=R"(#version 410 core
out vec2 uv;
void main(){
    vec2 p=vec2(float((gl_VertexID<<1)&2),float(gl_VertexID&2));
    gl_Position=vec4(p*2.-1.,0.,1.);
    uv=vec2(p.x,1.-p.y);
})";
    static constexpr const char* fragment=R"(#version 410 core
in vec2 uv;
out vec4 color;
uniform sampler2D imagePlane, chroma;
uniform int mode;
uniform float seconds,alpha;
uniform vec2 fit,surface;
uniform bool hud,fullRange;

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
// Four Lanczos-2 taps per axis.
// At 1:1 the sampler hits the original texel centre exactly.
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
    if(mode==1){color=vec4(texture(imagePlane,uv).bgr,alpha);return;}
    if(mode==4){color=vec4(texture(imagePlane,vec2(uv.x,1.-uv.y)).rgb,alpha);return;}
    if(hud&&(uv.y<.1||uv.y>790./900.))discard;
    vec2 p=(uv-.5)/fit+.5;
    if(any(lessThan(p,vec2(0.)))||any(greaterThan(p,vec2(1.)))){color=vec4(0.,0.,0.,1.);return;}
    if(mode==2){color=vec4(photo(p),1.);return;}
    float y=texture(imagePlane,p).r;
    vec2 c=texture(chroma,p).rg-vec2(128./255.);
    if(!fullRange){y=(y-16./255.)*(255./219.);c*=255./224.;}
    color=vec4(y+1.5748*c.y,y-.187324*c.x-.468124*c.y,y+1.8556*c.x,1.);
})";
    GLuint program=0,vao=0,launch=0,previous=0,photo=0,luma=0,chroma=0;
    int width=0,height=0;
    unsigned mediaW=0,mediaH=0;
    bool hud=true,fullRange=false,slide=false;
    std::int64_t transitionStart=0;
    int duration=0;
    std::string photoKey;
    ClipPlayer player;
    BootTiming boot;
    static inline MediaDisplay* instance=nullptr;
    static auto now(){return hui::sys::monotonic_us();}
    static void drop(GLuint& texture){
        if(texture)glDeleteTextures(1,&texture);
        texture=0;
    }
    static void bind(GLuint& texture){
        if(texture){glBindTexture(GL_TEXTURE_2D,texture);return;}
        glGenTextures(1,&texture);
        glBindTexture(GL_TEXTURE_2D,texture);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
    }
    static void upload(GLuint& texture,const void* data,int w,int h,GLenum format=GL_RGBA,GLenum storage=GL_RGBA8){
        bind(texture);
        // The UI presenter leaves its damage rectangle stride in unpack state.
        if(format==GL_RGBA)glPixelStorei(GL_UNPACK_ROW_LENGTH,0);
        glTexImage2D(GL_TEXTURE_2D,0,storage,w,h,0,format,GL_UNSIGNED_BYTE,data);
    }
    GLint uniform(const char* name){return glGetUniformLocation(program,name);}
    void paint(GLuint texture,int mode,float opacity,float seconds=0){
        if(!texture||!program)return;
        glViewport(0,0,width,height);
        glDisable(GL_DEPTH_TEST);glDisable(GL_SCISSOR_TEST);
        glEnable(GL_BLEND);glBlendFunc(GL_SRC_ALPHA,GL_ONE_MINUS_SRC_ALPHA);
        glUseProgram(program);glBindVertexArray(vao);
        glUniform1i(uniform("imagePlane"),0);glUniform1i(uniform("chroma"),1);
        glUniform1i(uniform("mode"),mode);glUniform1f(uniform("alpha"),opacity);
        glUniform1f(uniform("seconds"),seconds);
        glUniform1i(uniform("hud"),hud);glUniform1i(uniform("fullRange"),fullRange);
        float ratio=mediaH?float(mediaW)*height/(float(mediaH)*width):1;
        glUniform2f(uniform("surface"),width,height);
        glUniform2f(uniform("fit"),std::min(1.f,ratio),std::min(1.f,1.f/ratio));
        glActiveTexture(GL_TEXTURE1);glBindTexture(GL_TEXTURE_2D,chroma);
        glActiveTexture(GL_TEXTURE0);glBindTexture(GL_TEXTURE_2D,texture);
        glDrawArrays(GL_TRIANGLES,0,3);
        glDisable(GL_BLEND);
    }
    void paintScreen(){
        GLuint ui=0;
        upload(ui,er_software_framebuffer(),PS5_REACT_WIDTH,PS5_REACT_HEIGHT);
        paint(ui,1,1);
        drop(ui);
    }
    void snapshot(int ms){
        if(launch||!program)return;
        slide=ms>220&&photo;
        glActiveTexture(GL_TEXTURE0);
        if(slide){
            paintScreen();
            // Repaint into the current back buffer, then keep only the
            // composited frame. The viewer may release its original now.
            paint(photo,2,1);
            bind(previous);
            glCopyTexImage2D(GL_TEXTURE_2D,0,GL_RGBA8,0,0,width,height,0);
        }else upload(previous,er_software_framebuffer(),PS5_REACT_WIDTH,PS5_REACT_HEIGHT);
        transitionStart=now();duration=std::clamp(ms,100,400)*1000;
    }
    void showPhoto(const std::string& key,bool showHud){
        hud=showHud;
        if(key==photoKey)return;
        drop(photo);photoKey.clear();
        if(key.empty())return;
        auto image=trofy_active_photo(key);
        if(!image)return;
        photoKey=key;mediaW=image->width;mediaH=image->height;
        glActiveTexture(GL_TEXTURE0);
        upload(photo,image->argb.data(),mediaW,mediaH);
        if(slide)transitionStart=now();
    }
    void videoFrame(std::int64_t clock){
        ClipPlayer::VideoFrame frame{};
        if(!player.next(frame,clock))return;
        if(mediaW!=frame.width||mediaH!=frame.height){drop(luma);drop(chroma);}
        fullRange=frame.fullRange;mediaW=frame.width;mediaH=frame.height;
        glActiveTexture(GL_TEXTURE0);
        glPixelStorei(GL_UNPACK_ALIGNMENT,1);
        glPixelStorei(GL_UNPACK_ROW_LENGTH,frame.pitch);
        if(!luma)upload(luma,frame.data,mediaW,mediaH,GL_RED,GL_R8);
        else{bind(luma);glTexSubImage2D(GL_TEXTURE_2D,0,0,0,mediaW,mediaH,GL_RED,GL_UNSIGNED_BYTE,frame.data);}
        glPixelStorei(GL_UNPACK_ROW_LENGTH,frame.pitch/2);
        auto uv=frame.data+frame.pitch*frame.height;
        if(!chroma)upload(chroma,uv,mediaW/2,mediaH/2,GL_RG,GL_RG8);
        else{bind(chroma);glTexSubImage2D(GL_TEXTURE_2D,0,0,0,mediaW/2,mediaH/2,GL_RG,GL_UNSIGNED_BYTE,uv);}
        glPixelStorei(GL_UNPACK_ROW_LENGTH,0);glPixelStorei(GL_UNPACK_ALIGNMENT,4);
    }
    void stopVideo(){player.shutdown();drop(luma);drop(chroma);}
    static std::string argument(JSContext* ctx,JSValueConst value){
        std::size_t size=0;
        auto str=JS_ToCStringLen(ctx,&size,value);
        std::string result=str&&size<160?std::string(str,size):"";
        JS_FreeCString(ctx,str);return result;
    }
    static JSValue call(JSContext* ctx,JSValueConst,int argc,JSValueConst* argv,int action){
        if(!instance)return JS_UNDEFINED;
        auto& self=*instance;
        if(action==4)return JS_NewBool(ctx,self.player.running());
        if(argc<1)return JS_UNDEFINED;
        if(action==0){
            int ms=0;
            if(!JS_ToInt32(ctx,&ms,argv[0]))self.snapshot(ms);
        }else{
            auto value=argument(ctx,argv[0]);
            if(action==1&&argc==2){
                self.showPhoto(value,JS_ToBool(ctx,argv[1]));
            }
            if(action==2){self.stopVideo();return JS_NewBool(ctx,self.player.open(value,now()));}
            if(action==3){
                if(value=="dismiss"){
                    self.stopVideo();self.showPhoto("",false);drop(self.previous);self.slide=false;
                }else if(value=="stop")self.stopVideo();
                else self.player.command(value,now());
            }
        }
        return JS_UNDEFINED;
    }
public:
    bool init(int w,int h){
        width=w;height=h;instance=this;
        program=glCreateProgram();
        for(bool isVertex:{true,false}){
            GLuint shader=glCreateShader(isVertex?GL_VERTEX_SHADER:GL_FRAGMENT_SHADER);
            const char* code=isVertex?vertex:fragment;
            glShaderSource(shader,1,&code,nullptr);glCompileShader(shader);
            glAttachShader(program,shader);glDeleteShader(shader);
        }
        glLinkProgram(program);
        GLint linked=0;glGetProgramiv(program,GL_LINK_STATUS,&linked);
        if(!linked)return false;
        glGenVertexArrays(1,&vao);
        OriginalImage image;
        if(!original_raster({launch_png,launch_png+launch_png_size},image))return false;
        glActiveTexture(GL_TEXTURE0);
        upload(launch,image.argb.data(),image.width,image.height);
        boot.start=now();
        paint(launch,0,1,0);
        return glGetError()==GL_NO_ERROR;
    }
    static void install(JSContext* ctx){
        auto global=JS_GetGlobalObject(ctx);
        auto api=JS_NewObject(ctx);
        const char* names[]={"transition","photo","video","control","playing"};
        for(int i=0;i<5;i++)JS_SetPropertyStr(ctx,api,names[i],JS_NewCFunctionMagic(ctx,call,names[i],i==1?2:i==4?0:1,JS_CFUNC_generic_magic,i));
        JS_SetPropertyStr(ctx,global,"__trofyDisplay",api);JS_FreeValue(ctx,global);
    }
    void animateBoot(){
        paint(launch,0,1,float(now()-boot.start)/1000000);
    }
    void draw(bool ready){
        auto clock=now();
        if(launch){
            auto opacity=boot.opacity(clock,ready);
            if(opacity>0)paint(launch,0,opacity,float(clock-boot.start)/1000000);
            else drop(launch);
            return;
        }
        if(player.running())videoFrame(clock);
        if(player.running()&&luma)paint(luma,3,1);
        else if(photo)paint(photo,2,1);
        if(previous){
            auto elapsed=clock-transitionStart;
            float t=slide&&!photo&&elapsed<1200000?0:std::clamp(float(elapsed)/duration,0.f,1.f);
            if(t<1)paint(previous,slide?4:1,1-t*t*(3-2*t));
            else{drop(previous);slide=false;}
        }
    }
    void release(){
        stopVideo();drop(photo);drop(previous);drop(launch);
        if(program)glDeleteProgram(program);
        if(vao)glDeleteVertexArrays(1,&vao);
        instance=nullptr;
    }
};
}
