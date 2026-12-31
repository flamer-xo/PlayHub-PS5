// Host regression for presentation, GLES byte packing and seek invalidation.
#define TROFY_HOST_VIDEO_TEST 1
#include "../native/video_player.hpp"
#include <cassert>
#include "../native/ui_viewport.hpp"
#include <fstream>
#include <iterator>

// Mock the GL boundary, including pixel-store state left by the software UI.
using GLenum = unsigned;
enum : GLenum { GL_UNPACK_ROW_LENGTH, GL_UNPACK_SKIP_ROWS, GL_UNPACK_SKIP_PIXELS,
    GL_UNPACK_IMAGE_HEIGHT, GL_UNPACK_ALIGNMENT, GL_TEXTURE_2D, GL_RGBA, GL_RED,
    GL_RG, GL_RGBA8, GL_R8, GL_RG8, GL_UNSIGNED_BYTE };
static int unpack[5];
static int width, height, covered, allocations, updates;
static GLenum layout;
static void dirty() {
    unpack[0]=1600; unpack[1]=9; unpack[2]=7; unpack[3]=900; unpack[4]=8;
}
static void glPixelStorei(GLenum key,int value) { unpack[key]=value; }
static void check_rows(int y,int w,int h,GLenum format,const void* data) {
    assert(!unpack[0]&&!unpack[1]&&!unpack[2]&&!unpack[3]);
    assert(unpack[4]==(format==GL_RGBA?4:1));
    assert(w==width&&y==covered&&y+h<=height&&format==layout);
    if (!data) return;
    const int bpp=format==GL_RGBA?4:format==GL_RG?2:1;
    const auto* bytes=static_cast<const unsigned char*>(data);
    for(int row=0;row<h;++row){
        const auto* line=bytes+row*w*bpp;
        if(format==GL_RGBA){
            assert(line[2]==123&&line[1]==45&&line[0]==(y+row)%251&&line[3]==255);
            assert(line[(w-1)*4]==(y+row+w-1)%251);
        }else{
            assert(line[0]==(y+row)%251&&line[w*bpp-1]==207);
        }
    }
    covered+=h;
}
static void glTexImage2D(GLenum,int,GLenum storage,int w,int h,int,GLenum format,GLenum,const void* data) {
    ++allocations;
    assert(storage==(format==GL_RGBA?GL_RGBA8:format==GL_RG?GL_RG8:GL_R8));
    width=w; height=h; layout=format; covered=0;
    check_rows(0,w,h,format,data);
}
static void glTexSubImage2D(GLenum,int,int,int y,int w,int h,GLenum format,GLenum,const void* data) {
    ++updates;
    check_rows(y,w,h,format,data);
}
#include "../native/media_upload.hpp"

static void test_uploads(int w,int h) {
    using namespace trofy;
    std::vector<std::uint32_t> image(w*h);
    for(int y=0;y<h;++y)for(int x=0;x<w;++x)image[y*w+x]=0xff7b2d00u | ((x+y)%251);
    dirty();
    upload_photo(image.data(),w,h);
    assert(covered==h&&unpack[0]==0&&unpack[4]==4);
    std::vector<unsigned char> scratch;
    for(int bpp:{1,2})for(int plane:{0,1,2}){
        const int pw=plane?w/2:w, ph=plane?h/2:h, stride=pw+64;
        std::vector<unsigned char> data(((ph-1)*stride+pw)*bpp);
        for(int y=0;y<ph;++y){
            data[y*stride*bpp]=y%251;
            data[(y*stride+pw)*bpp-1]=207;
        }
        const auto* packed=pack_plane(scratch,data,pw,ph,stride,bpp);
        for(bool allocate:{true,false}){
            dirty();
            covered=0;
            upload_rows(pw,ph,bpp==1?GL_RED:GL_RG,packed,allocate?(bpp==1?GL_R8:GL_RG8):0u);
            assert(covered==ph&&unpack[0]==0&&unpack[4]==4);
        }
    }
}

static void mapped_frame(int width,int coded,int depth){
    using namespace trofy;
    YuvFrame f;
    f.width=width; f.height=visible_height(width,coded,true); f.bit_depth=depth;
    assert(f.height==(width==1920?1080:2160));
    f.stride_y=width+64; f.stride_uv=width/2+32;
    VideoLayout layout(f);
    std::vector<unsigned char> data[3];
    for(int i=0;i<3;++i){
        int stride=i?f.stride_uv:f.stride_y;
        data[i].resize(stride*(i?coded/2:coded)*layout.bytes,255);
        for(int y=0;y<(i?f.height/2:f.height);++y)for(int x=0;x<(i?width/2:width);++x){
            uint16_t sample=(x+7*y+31*i)&((1<<depth)-1);
            std::memcpy(data[i].data()+(y*stride+x)*layout.bytes,&sample,layout.bytes);
        }
    }
    f.y=data[0];f.u=data[1];f.v=data[2];
    assert(layout.size==width*f.height*3*layout.bytes/2);
    std::vector<uint32_t> words(layout.size/4);
    layout.write(words.data(),f);
    const int lanes=4/layout.bytes;
    for(int i=0;i<3;++i)for(int y=0;y<(i?f.height/2:f.height);++y)for(int x=0;x<(i?width/2:width);++x){
        auto word=words[(i==2?layout.vOffset:i?layout.uOffset:0)+y*(i?layout.uvPitch:layout.yPitch)+x/lanes];
        assert(((word>>(x%lanes*layout.bytes*8))&((1u<<depth)-1))==((x+7*y+31*i)&((1u<<depth)-1)));
    }
}

static void test_playback() {
    using namespace trofy;
    HudRefresh hud;
    for(int i=0;i<180;i++)assert(!hud.due(false,i==5,i*16667));
    assert(hud.due(true,false,3000000));
    for(int i=1;i<60;i++)assert(!hud.due(true,false,3000000+i*16666));
    assert(hud.due(true,false,4000000));
    assert(hud.due(true,true,4000001));
    assert(!hud.due(false,true,4000002));
    assert(hud.due(true,false,4000003));
    // AudioOut's blocking writes must not quantize video to 46.875 Hz.
    for(int i=0;i<600;i++){
        const int64_t us=i*1000000LL/60;
        const auto samples=us*48000/1000000/1024*1024;
        const auto ms=audio_clock(samples*1000/48000,us-samples*1000000/48000);
        assert(std::abs(ms-us/1000)<=1);
    }
    assert(audio_clock(100,500000)==121);
    assert(prefer_next(0,17,39) && prefer_next(17,33,39));
    assert(!prefer_next(33,50,39));
    // Repeatedly cross the midpoint without losing any of the 60 pictures.
    for(int i=0;i<60;++i){
        const int pts=(i*1000+30)/60;
        const int next=((i+1)*1000+30)/60;
        assert(!prefer_next(pts,next,pts+7+i%4));
    }

    allocations=updates=0;
    unsigned names[3][3]{};
    PlaneRotation rotation;
    auto frame=[&](int w,int bits,int64_t pts){
        if(!rotation.matches(w,4,bits))std::memset(names,0,sizeof(names));
        if(!rotation.advance(w,4,bits,pts))return;
        for(int i=0;i<3;i++){
            width=i?w/2:w;
            height=i?2:4;
            layout=bits==8?GL_RED:GL_RG;
            covered=0;
            dirty();
            std::vector<unsigned char> bytes(width*height*(bits==8?1:2),207);
            for(int row=0;row<height;++row)bytes[row*width*(bits==8?1:2)]=row;
            upload_plane(names[rotation.slot][i],[](unsigned& tex){tex=1;},
                         width,height,layout,bits==8?GL_R8:GL_RG8,bytes.data());
            assert(covered==height&&unpack[4]==4);
        }
    };
    for(int i=0;i<120;i++){
        frame(1920,8,i);
        frame(1920,8,i);
        assert(rotation.slot==unsigned(i%3));
    }
    assert(allocations==9 && updates==351);
    frame(1280,8,119);
    frame(1280,10,119);
    assert(allocations==15);
    assert(rotation.advance(3840,2160,10,0));
    assert(rotation.advance(3840,2160,10,17)&&rotation.slot==1);
}

struct Reader {
    int64_t pos=0;
    std::atomic<int> read_calls{0};
    std::atomic<int> seek_calls{0};
    int64_t size() const { return 6*1024*1024; }
    int64_t seek(int64_t n,int) { seek_calls.fetch_add(1); return pos=n; }
    int read(unsigned char* dst,int n,const std::atomic<bool>&) {
        read_calls.fetch_add(1);
        n=std::min<int64_t>(size()-pos,n);
        for(int i=0;i<n;i++)dst[i]=(pos+i)%251;
        pos+=n;
        return n;
    }
};

int main(){
    test_playback();
    for(int bits:{8,10}){mapped_frame(1920,1088,bits);mapped_frame(3840,2176,bits);}
    using namespace trofy;
    constexpr UiViewport uhd{3840,2160}, hd{1920,1080};
    static_assert(uhd.x(960)==1920 && uhd.y(540)==1080);
    static_assert(uhd.x(1920)==3840 && uhd.y(1080)==2160);
    static_assert(hd.x(1920)==1920 && hd.y(1080)==1080);
    static_assert(UiViewport::design_y(900)==1080);
    for(int64_t samples=0;samples<480000; samples+=480){
        auto ms=samples*1000/48000;
        assert(presentation(ms+1,ms)==Presentation::Wait);
        assert(presentation(ms-40,ms)==Presentation::Show);
        assert(presentation(ms-41,ms)==Presentation::Drop);
        assert(skip_nonref(ms-151,ms)&&!skip_nonref(ms-150,ms));
    }
    std::vector<unsigned char> scratch;
    const unsigned char y8[]={16,235,0,128,64};
    const unsigned char y10[]={64,0,172,3,0,0,0,2,255,3};
    assert(pack_plane(scratch,y8,2,2,3,1)[2]==128);
    auto p=pack_plane(scratch,y10,2,2,3,2);
    assert(p[2]+256*p[3]==940&&p[4]+256*p[5]==512&&p[6]+256*p[7]==1023);
    assert(pack_plane(scratch,y8,2,1,2,1)==y8);
    test_uploads(1920,1080);
    test_uploads(3840,2160);
    std::ifstream file("native/media_display.hpp");
    std::string gl{std::istreambuf_iterator<char>(file),{}};
    assert(gl.find("GL_SHADER_STORAGE_BUFFER")!=gl.npos && gl.find("GL_MAP_UNSYNCHRONIZED_BIT")!=gl.npos);
    assert(gl.find("GL_RG8")==gl.npos && gl.find("GL_R8")==gl.npos);
    assert(gl.find("GL_R16")==gl.npos&&gl.find("GL_TEXTURE_MAX_LEVEL, 0")!=gl.npos);
    assert(gl.find("photo(p).bgr")!=gl.npos);
    assert(gl.find("catmullRomWeights")!=gl.npos && gl.find("lumaAt")!=gl.npos);
    assert(gl.find("clamp(sum,lo,hi)")!=gl.npos && gl.find("chromaLeft")!=gl.npos);
    assert(gl.find("vec2(-0.25,-0.5)")!=gl.npos && gl.find("toneMapFilmic")!=gl.npos);
    assert(gl.find("pow(ys,0.2)")!=gl.npos && gl.find("gamutCompressNegatives")!=gl.npos);
    const auto pq_pos=gl.find("if(transfer==1)");
    assert(pq_pos!=gl.npos);
    assert(gl.find("bt2020ToBt709(lin)",pq_pos)<gl.find("toneMapFilmic(lin)",pq_pos));
    assert(gl.find("\"seeking\"")!=gl.npos);
    assert(gl.find("thr:%d/%d d:%.1f io:%.1f sk:%llu drp:%llu fmt:%s")!=gl.npos);

    std::ifstream player_file("native/video_player.hpp");
    std::string player_src{std::istreambuf_iterator<char>(player_file),{}};
    assert(player_src.find("sceKernelLoadStartModule")==player_src.npos);
    assert(player_src.find("sceAudioOutOpen(")!=player_src.npos);
    assert(player_src.find("sceAudioOutSetVolume(")!=player_src.npos);
    assert(player_src.find("force_evict")==player_src.npos);
    assert(player_src.find("pending_video_pkts")!=player_src.npos);
    assert(player_src.find("queue_cv_")!=player_src.npos);

    // Stage-tagged hex audio telemetry.
    assert(format_audio_status(AudioStage::None,0,false)=="aud:none");
    assert(format_audio_status(AudioStage::None,0,true)=="aud:ok");
    assert(format_audio_status(AudioStage::Open,static_cast<int>(0x80020002u),false)=="aud:err:open:0x80020002");
    assert(format_audio_status(AudioStage::Vol,static_cast<int>(0x80260009u),false)=="aud:err:vol:0x80260009");
    assert(format_audio_status(AudioStage::Out,static_cast<int>(0x80260003u),true)=="aud:err:out:0x80260003");
    assert(format_audio_status(AudioStage::Init,static_cast<int>(0x80260001u),false)=="aud:err:init:0x80260001");

    // Catmull-Rom upscale weights: partition of unity and sharper step transition than bilinear.
    for(float f:{0.0f,0.25f,0.5f,0.75f,1.0f}){
        const auto w=catmull_rom_weights(f);
        assert(std::fabs((w[0]+w[1]+w[2]+w[3])-1.0f)<1e-5f);
    }
    const auto w25=catmull_rom_weights(0.25f);
    const float cr_step=w25[2]+w25[3]; // step {0,0,1,1} evaluated at f=0.25
    assert(cr_step<0.25f && cr_step>0.1f); // steeper edge than linear 0.25, no blowup

    // Limited vs full range and BT.709 / BT.601 / BT.2020 color accuracy.
    float r=0,g=0,b=0;
    yuv_to_rgb_unit(16.0f/255.0f,128.0f/255.0f,128.0f/255.0f,8,false,1,r,g,b);
    assert(std::fabs(r)<1e-4f && std::fabs(g)<1e-4f && std::fabs(b)<1e-4f); // TV black
    yuv_to_rgb_unit(235.0f/255.0f,128.0f/255.0f,128.0f/255.0f,8,false,1,r,g,b);
    assert(std::fabs(r-1.0f)<1e-4f && std::fabs(g-1.0f)<1e-4f && std::fabs(b-1.0f)<1e-4f); // TV white
    yuv_to_rgb_unit(16.0f/255.0f,128.0f/255.0f,128.0f/255.0f,8,true,1,r,g,b);
    assert(std::fabs(r-16.0f/255.0f)<1e-4f); // PC range keeps 16/255 above black
    yuv_to_rgb_unit(64.0f/1023.0f,512.0f/1023.0f,512.0f/1023.0f,10,false,2,r,g,b);
    assert(std::fabs(r)<1e-4f && std::fabs(g)<1e-4f && std::fabs(b)<1e-4f);
    float r601=0,g601=0,b601=0,r709=0,g709=0,b709=0;
    yuv_to_rgb_unit(0.5f,0.5f,0.8f,8,true,0,r601,g601,b601);
    yuv_to_rgb_unit(0.5f,0.5f,0.8f,8,true,1,r709,g709,b709);
    assert(r709>r601 && g709>g601); // BT.709 red/green weights differ from BT.601

    // BT.2020 PQ/HLG HDR-to-SDR: true black, monotonic highlights up to 4000 nits, gamut safe.
    auto map_nit=[&](float nits){
        float rr=nits/203.0f, gg=nits/203.0f, bb=nits/203.0f;
        tone_map_hdr_filmic(rr,gg,bb);
        return srgb_oetf(rr);
    };
    assert(map_nit(0.0f)==0.0f);
    const float t100=map_nit(100.0f), t203=map_nit(203.0f), t1000=map_nit(1000.0f), t4000=map_nit(4000.0f);
    assert(t100>0.55f && t100<t203 && t203>0.75f && t203<t1000 && t1000<t4000 && t4000<=1.0f);
    float fr=8.0f, fg=2.5f, fb=0.1f; // intense BT.2020 flame
    bt2020_to_bt709(fr,fg,fb);
    assert(fb<0.0f); // confirms out-of-gamut input exercises compression
    tone_map_hdr_filmic(fr,fg,fb);
    assert(fr>=0.0f && fg>=0.0f && fb>=0.0f && fr<=1.0f && fg<=1.0f && fb<=1.0f && fr>fg && fg>fb);

    assert(visible_height(1920,1088,true)==1080);
    assert(visible_height(1920,1088,false)==1088);
    assert(visible_height(3840,2160,true)==2160);
    assert(max_queued_frames_for(1920,1080,8)==8u);
    assert(max_queued_frames_for(1920,1088,8)==8u);
    assert(max_queued_frames_for(1920,1080,10)==3u);
    assert(max_queued_frames_for(3840,2160,8)==3u);
    assert(max_queued_frames_for(3840,2160,10)==3u);
    for(int64_t base:{3163000,5297000}){
        const ClipTimeline clip{base};
        assert(clip.relative(base)==0 && clip.relative(base+5000)==5000);
        assert(clip.target(5000-10000,299000)==base);
        assert(clip.target(295000+10000,299000)==base+299000);
        assert(clip.target(12000+10000,299000)==base+22000);
    }
    Reader reader;
    std::atomic<bool> cancel=false;
    VideoReadAhead<Reader> ahead(reader,cancel);
    assert(ahead.start());
    std::vector<unsigned char> buf(64003);
    int64_t pos=0;
    while(pos<5*1024*1024){
        int n=ahead.read(buf.data(),buf.size());
        assert(n>0);
        for(int i=0;i<n;i++)assert(buf[i]==(pos+i)%251);
        pos+=n;
    }
    assert(ahead.seek(13,0)==13);
    assert(ahead.read(buf.data(),9)==9&&buf[0]==13);
    // Forward seek within the already-buffered read-ahead window hits memory directly.
    assert(ahead.seek(100,1)==122);
    assert(ahead.read(buf.data(),4)==4&&buf[0]==122&&buf[3]==125);
    assert(ahead.seek(-2,1)==124);
    assert(ahead.read(buf.data(),2)==2&&buf[1]==125);
    assert(ahead.seek(-1,2)==reader.size()-1);
    assert(ahead.read(buf.data(),2)==1&&ahead.read(buf.data(),2)==0);
    // Simulate non-interleaved MP4 video/audio chunk ping-pong between 256 KiB and 4.5 MiB.
    const int64_t off_a = 256 * 1024;
    const int64_t off_b = 4 * 1024 * 1024 + 512 * 1024;
    assert(ahead.seek(off_a, 0) == off_a && ahead.read(buf.data(), 1024) == 1024 && buf[0] == (off_a % 251));
    assert(ahead.seek(off_b, 0) == off_b && ahead.read(buf.data(), 1024) == 1024 && buf[0] == (off_b % 251));
    const int reads_after_warm = reader.read_calls.load();
    const int seeks_after_warm = reader.seek_calls.load();
    for (int i = 0; i < 20; ++i) {
        const int64_t target = (i % 2 == 0) ? off_a : off_b;
        assert(ahead.seek(target, 0) == target);
        assert(ahead.read(buf.data(), 4096) == 4096);
        assert(buf[0] == (target % 251) && buf[4095] == ((target + 4095) % 251));
    }
    assert(reader.read_calls.load() == reads_after_warm);
    assert(reader.seek_calls.load() == seeks_after_warm);
    assert(ahead.cache_hits() > 0);
    ahead.stop();
}
