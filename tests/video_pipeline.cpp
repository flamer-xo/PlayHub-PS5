// Host regression for presentation, GLES byte packing and seek invalidation.
#define TROFY_HOST_VIDEO_TEST 1
#include "../native/video_player.hpp"
#include <cassert>
#include <fstream>
#include <iterator>

struct Reader {
    int64_t pos=0;
    int64_t size() const { return 6*1024*1024; }
    int64_t seek(int64_t n,int) { return pos=n; }
    int read(unsigned char* dst,int n,const std::atomic<bool>&) {
        n=std::min<int64_t>(size()-pos,n);
        for(int i=0;i<n;i++)dst[i]=(pos+i)%251;
        pos+=n;
        return n;
    }
};

int main(){
    using namespace trofy;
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
    std::ifstream file("native/media_display.hpp");
    std::string gl{std::istreambuf_iterator<char>(file),{}};
    assert(gl.find("GL_RG8 : GL_R8")!=gl.npos&&gl.find("255.,65280.")!=gl.npos);
    assert(gl.find("GL_R16")==gl.npos&&gl.find("GL_UNPACK_ROW_LENGTH")==gl.npos);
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
    assert(ahead.seek(-2,1)==20);
    assert(ahead.read(buf.data(),2)==2&&buf[1]==21);
    assert(ahead.seek(-1,2)==reader.size()-1);
    assert(ahead.read(buf.data(),2)==1&&ahead.read(buf.data(),2)==0);
    ahead.stop();
}
