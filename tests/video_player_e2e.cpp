// End-to-end host verification for NativeVideoPlayer, VideoStreamClient, key validation,
// 8-bit VP9+Opus WebM, 10-bit VP9 Profile 2 BT.2020 PQ+Opus WebM, H.264+AAC MP4, and HEVC+AAC MP4.
// Uses POSIX open/fstat/lseek/read (64-bit off_t) behind the exact same TFV1 VideoStreamClient API.
#define TROFY_LOCAL_READER 1

#include "../native/video_player.hpp"
#include "../native/reader_broker.hpp"

#include <atomic>
#include <cassert>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <map>
#include <string>
#include <sys/stat.h>
#include <thread>
#include <unistd.h>
#include <vector>

static_assert(sizeof(off_t) >= 8, "64-bit off_t required");

// --- Mock PS5 loopback loader (TFV1) backed by real POSIX 64-bit file I/O ---
namespace {
std::string g_media_root;
thread_local int g_fake_errno = 0;
std::atomic<int> uploading{0}, resets{0}, attempts{0};
int g_next_sock = 100;
std::atomic<int> g_open_sockets{0};
std::atomic<int> g_open_pools{0};
std::atomic<int> g_net_refs{0};

struct MockConn {
    int fd = -1;
    std::uint64_t fsize = 0;
    std::string tx_buf;
    std::string rx_buf;
    std::size_t rx_off = 0;
    bool sending = false;
    bool interrupted=false;
    bool got_elf = false;
    bool got_frame = false;
    bool stream_open = false;
    trofy::ReaderFrame frame{};
    void reset_file() {
        if (fd >= 0) { ::close(fd); fd = -1; }
        fsize = 0;
        stream_open = false;
    }
};

std::mutex g_mock_mu;
std::map<int, MockConn> g_conns;
} // namespace

// Exercise the production AudioOut worker with a blocking, grain-paced device.
static std::atomic<bool> hold_audio{false},in_output{false},audio_owned{false},saw_drain{false};
static const auto render_thread=std::this_thread::get_id();
void trofy_clip_audio(bool active){ assert(audio_owned.exchange(active)!=active); }
static std::atomic<int> nonzero_grains{0},init_error{0},open_error{0},open_busy_retries{0},open_calls{0},vol_error{0},out_error{0};
static bool volume_set=false;
extern "C" {
int sceAudioOutInit(void){
    assert(audio_owned);
    return init_error.load();
}
int sceAudioOutOpen(int user,int type,int index,unsigned grain,unsigned rate,unsigned format){
    assert(audio_owned && user==255 && !type && !index && format==1 && grain==1024 && rate==48000);
    volume_set=false;
    saw_drain=false;
    ++open_calls;
    if(int left=open_busy_retries.load(); left>0){
        open_busy_retries=left-1;
        return static_cast<int>(left%2?0x80260002u:0x80260005u);
    }
    return open_error ? open_error.load() : 0; // handle zero is valid
}
int sceAudioOutSetVolume(int port,int mask,const int* levels){
    assert(!port && mask==3 && levels[0]==32768 && levels[1]==32768);
    if(vol_error)return vol_error.load();
    volume_set=true;
    return 0;
}
int sceAudioOutOutput(int port,const void* data){
    assert(!port && volume_set);
    if(!data){
        saw_drain=true;
        return 0;
    }
    assert(std::this_thread::get_id()!=render_thread);
    if(out_error)return out_error.load();
    auto pcm=static_cast<const int16_t*>(data);
    if(std::any_of(pcm,pcm+2048,[](int16_t v){return v!=0;}))++nonzero_grains;
    in_output=true;
    const auto limit=std::chrono::steady_clock::now()+std::chrono::seconds(4);
    while(hold_audio){
        assert(std::chrono::steady_clock::now()<limit);
        ::usleep(1000);
    }
    // A device drains samples at a fixed rate. Sleeping for a whole
    // grain on every call would accumulate scheduler delay as clock drift.
    using namespace std::chrono;
    thread_local auto deadline=steady_clock::now();
    if(steady_clock::now()-deadline>milliseconds(21))deadline=steady_clock::now();
    deadline+=nanoseconds(1024LL*1000000000/48000);
    std::this_thread::sleep_until(deadline);
    in_output=false;
    return 0;
}
int sceAudioOutClose(int){assert(!in_output);return 0;}
extern const unsigned char trofy_reader_elf[64] = {0x7f, 'E', 'L', 'F'};
extern const unsigned long trofy_reader_elf_size = 64;

int sceKernelUsleep(unsigned usec) { return ::usleep(usec); }
int sceNetInit(void) { g_net_refs++; return 0; }
int sceNetTerm(void) { g_net_refs--; return 0; }
int sceNetPoolCreate(const char*, int, int) { g_open_pools++; return 1; }
int sceNetPoolDestroy(int) { g_open_pools--; return 0; }
int sceNetSocket(const char*, int family, int type, int proto) {
    assert(family == 2 && type == 1 && proto == 6);
    std::lock_guard<std::mutex> lock(g_mock_mu);
    const int s = g_next_sock++;
    g_conns[s] = MockConn{};
    g_open_sockets++;
    return s;
}
int sceNetShutdown(int s,int how){
    std::lock_guard lock(g_mock_mu);
    assert(how==2);
    g_conns.at(s).interrupted=true;
    g_conns.at(s).reset_file();
    return 0;
}
int sceNetSocketClose(int s) {
    std::lock_guard<std::mutex> lock(g_mock_mu);
    auto it = g_conns.find(s);
    if (it != g_conns.end()) {
        if(it->second.sending)--uploading;
        it->second.reset_file();
        g_conns.erase(it);
        g_open_sockets--;
    }
    return 0;
}
int sceNetSetsockopt(int, int, int, const void*, std::uint32_t) { return 0; }
int* sceNetErrnoLoc(void) { return &g_fake_errno; }
static std::atomic<bool> saw_video_thread{false};
int sceNetConnect(int s, const void* addr, std::uint32_t sz) {
    char name[16]{};
    if(!pthread_getname_np(pthread_self(),name,sizeof name)&&!strcmp(name,"playhub_video")){
        pthread_attr_t attr;
        size_t size=0;
        assert(!pthread_getattr_np(pthread_self(),&attr));
        assert(!pthread_attr_getstacksize(&attr,&size)&&size>=2*1024*1024);
        pthread_attr_destroy(&attr);
        saw_video_thread=true;
    }
    assert(++uploading==1);
    ++attempts;
    std::this_thread::sleep_for(std::chrono::milliseconds(3));
    std::lock_guard<std::mutex> lock(g_mock_mu);
    g_conns.at(s).sending=true;
    const auto* p = static_cast<const unsigned char*>(addr);
    assert(sz == 16 && p[0] == 16 && p[1] == 2 && p[4] == 127 && p[5] == 0 && p[6] == 0 && p[7] == 1);
    return 0;
}
int sceNetSend(int s, const void* data, std::size_t size, int flags) {
    assert(flags & 0x20000);
    std::lock_guard<std::mutex> lock(g_mock_mu);
    auto it = g_conns.find(s);
    if (it == g_conns.end()) return -1;
    auto& c = it->second;
    if(c.interrupted){g_fake_errno=EPIPE;return -1;}
    if(!c.got_elf && resets>0){
        const int errors[]={EAGAIN,EPIPE,54};
        g_fake_errno=errors[--resets];
        return -1;
    }
    c.tx_buf.append(static_cast<const char*>(data), size);

    if (!c.got_elf && c.tx_buf.size() >= trofy_reader_elf_size) {
        c.tx_buf.erase(0, trofy_reader_elf_size);
        c.got_elf = true;
        c.rx_buf.append(trofy::reader_ready, 4);
    } else if (c.got_elf && !c.got_frame && c.tx_buf.size() >= sizeof(trofy::ReaderFrame)) {
        std::memcpy(&c.frame, c.tx_buf.data(), sizeof(trofy::ReaderFrame));
        c.tx_buf.erase(0, sizeof(trofy::ReaderFrame));
        c.got_frame = true;
        c.sending=false;
        --uploading;
    }
    auto reply=[&](const char* magic,unsigned bytes){
        auto f=c.frame;std::memcpy(f.magic,magic,4);f.amount=bytes;f.reserved=0;
        c.rx_buf.append(reinterpret_cast<const char*>(&f),sizeof f);
    };
    if(c.got_frame&&!std::memcmp(c.frame.magic,"TFW1",4)){
        if(c.tx_buf.empty()){reply("TFR2",11);c.rx_buf+="WEB:STANDBYA";}
        else{
            assert(c.tx_buf.starts_with("GET /clip HTTP/1.1")&&c.tx_buf.find("Range: bytes=0-")!=std::string::npos);
            c.rx_buf+="HTTP/1.1 206 Partial Content\r\nContent-Range: bytes 0-3/4\r\nContent-Length: 4\r\n\r\ntest";
            c.tx_buf.clear();
        }
        return static_cast<int>(size);
    }
    if(c.got_frame&&!std::memcmp(c.frame.magic,"TFA3",4)){
        if(c.tx_buf.size()==c.frame.amount){
            trofy::ArtWireBatch batch{};
            assert(c.tx_buf.size()<=sizeof batch);
            std::memcpy(&batch,c.tx_buf.data(),c.tx_buf.size());
            for(unsigned i=0;i<batch.count;++i){
                trofy::ArtWireImage img{0,1,1,i};
                reply("TFI3",sizeof img+4);
                c.rx_buf.append(reinterpret_cast<const char*>(&img),sizeof img);
                c.rx_buf.append(4,'x');
            }
        }
        return static_cast<int>(size);
    }
    if (c.got_frame && !c.stream_open && c.tx_buf.size() >= sizeof(trofy::VideoStreamOpen)) {
        trofy::VideoStreamOpen req{};
        std::memcpy(&req, c.tx_buf.data(), sizeof(req));
        c.tx_buf.erase(0, sizeof(req));
        std::string key(req.key);
        trofy::VideoStreamHeader hdr{};
        if (!trofy::valid_video_stream_key(key.data(), key.size())) {
            hdr = {0, 1u, static_cast<std::uint32_t>(key.size())};
        } else {
            const std::string full = g_media_root + "/" + key;
            errno = 0;
            int fd = ::open(full.c_str(), O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
            if (fd < 0) {
                hdr = {0, 2u, static_cast<std::uint32_t>(errno)};
            } else {
                struct stat st{};
                errno = 0;
                if (::fstat(fd, &st) != 0 || !S_ISREG(st.st_mode)) {
                    hdr = {0, 3u, static_cast<std::uint32_t>(errno)};
                    ::close(fd);
                } else if (st.st_size <= 0) {
                    hdr = {0, 4u, 0u};
                    ::close(fd);
                } else {
                    c.fd = fd;
                    c.fsize = static_cast<std::uint64_t>(st.st_size);
                    c.stream_open = true;
                    hdr = {c.fsize, 0u, 0u};
                }
            }
        }
        c.rx_buf.append(reinterpret_cast<const char*>(&hdr), sizeof(hdr));
    }
    while (c.stream_open && c.tx_buf.size() >= sizeof(trofy::VideoStreamRead)) {
        trofy::VideoStreamRead cmd{};
        std::memcpy(&cmd, c.tx_buf.data(), sizeof(cmd));
        c.tx_buf.erase(0, sizeof(cmd));
        if (cmd.op == 0) {
            c.reset_file();
            break;
        }
        if (cmd.op != 1 || cmd.offset >= c.fsize) {
            trofy::VideoStreamHeader eof{c.fsize, 1u, 0u};
            c.rx_buf.append(reinterpret_cast<const char*>(&eof), sizeof(eof));
            continue;
        }
        const std::size_t want = static_cast<std::size_t>(std::min<std::uint64_t>(std::min<std::uint32_t>(cmd.length, 512 * 1024), c.fsize - cmd.offset));
        if (::lseek(c.fd, static_cast<off_t>(cmd.offset), SEEK_SET) < 0) {
            trofy::VideoStreamHeader err{c.fsize, 2u, static_cast<std::uint32_t>(errno)};
            c.rx_buf.append(reinterpret_cast<const char*>(&err), sizeof(err));
            continue;
        }
        std::vector<unsigned char> chunk(want);
        std::size_t got = 0;
        while (got < want) {
            const ssize_t n = ::read(c.fd, chunk.data() + got, want - got);
            if (n <= 0) break;
            got += static_cast<std::size_t>(n);
        }
        trofy::VideoStreamHeader hdr{c.fsize, got ? 0u : 1u, static_cast<std::uint32_t>(got)};
        c.rx_buf.append(reinterpret_cast<const char*>(&hdr), sizeof(hdr));
        if (got) c.rx_buf.append(reinterpret_cast<const char*>(chunk.data()), got);
    }
    return static_cast<int>(size);
}
int sceNetRecv(int s, void* out, std::size_t size, int) {
    std::lock_guard<std::mutex> lock(g_mock_mu);
    auto it = g_conns.find(s);
    if (it == g_conns.end()) return -1;
    auto& c = it->second;
    if (c.rx_off >= c.rx_buf.size()) {
        g_fake_errno = EAGAIN;
        return -1;
    }
    const std::size_t avail = c.rx_buf.size() - c.rx_off;
    const std::size_t n = std::min(size, avail);
    std::memcpy(out, c.rx_buf.data() + c.rx_off, n);
    c.rx_off += n;
    if (c.rx_off == c.rx_buf.size()) {
        c.rx_buf.clear();
        c.rx_off = 0;
    }
    return static_cast<int>(n);
}
} // extern "C"

static void test_key_validation() {
    auto ok = [](const char* s) { return trofy::valid_video_stream_key(s, std::strlen(s)); };
    assert(ok("video/NPXS40087/PPSA01234/000/20261229_120000_00000001.webm"));
    assert(ok("video/_QkVidEdt/Cyberpunk 2077 (PS5)/My Clip (HDR).webm"));
    assert(ok("video/_ContExpt/Gran Turismo 7/Replay_01.MP4"));
    // Verify long key (>160, <=240) succeeds.
    std::string long_key = "video/_QkVidEdt/" + std::string(100, 'a') + "/" + std::string(100, 'b') + ".webm";
    assert(long_key.size() == 222);
    assert(trofy::valid_video_stream_key(long_key.data(), long_key.size()));
    // Reject traversal, wrong root, bad extensions, control chars, >240 bytes.
    assert(!ok("video/../secret.mp4"));
    assert(!ok("video//a/b.webm"));
    assert(!ok("video/a/.hidden.mp4"));
    assert(!ok("photo/a/b.png"));
    assert(!ok("video/a/b.txt"));
    assert(!ok("video/a\\b.webm"));
    std::string too_long = "video/_QkVidEdt/" + std::string(115, 'a') + "/" + std::string(115, 'b') + ".webm";
    assert(too_long.size() > 240);
    assert(!trofy::valid_video_stream_key(too_long.data(), too_long.size()));
    std::puts("PASS: valid_video_stream_key accepts _QkVidEdt, _ContExpt, spaces, long keys, and rejects traversal");
}

static void test_clip(const std::string& label, const std::string& key, int expected_bits, int expected_cs, int expected_trc, bool expect_audio) {
    trofy::NativeVideoPlayer player;
    // Call shutdown() first to reproduce the original closing_=true regression!
    player.shutdown();
    const int initial=nonzero_grains;
    const bool opened = player.open(1, key);
    if (!opened) {
        std::fprintf(stderr, "FAIL [%s]: open() failed: %s\n", label.c_str(), player.progress().error.c_str());
        std::abort();
    }
    assert(player.progress().error.empty());

    // Wait for real decoded video frames + audio samples.
    bool got_frame = false;
    trofy::YuvFrame first_frame;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(8);
    while (std::chrono::steady_clock::now() < deadline) {
        auto diag = player.diagnostics();
        auto prog = player.progress();
        if (!prog.error.empty()) {
            std::fprintf(stderr, "FAIL [%s]: decode error: %s\n", label.c_str(), prog.error.c_str());
            std::abort();
        }
        if (!got_frame && player.next_frame(first_frame)) {
            got_frame = true;
        }
        if (got_frame && diag.decoded_video_frames >= 2 && (!expect_audio || (diag.audio_status=="aud:ok" && nonzero_grains>initial))) break;
        if (!prog.playing) break;
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }

    auto diag = player.diagnostics();
    auto prog = player.progress();
    if (!got_frame || diag.decoded_video_frames < 1) {
        std::fprintf(stderr, "FAIL [%s]: decoded_video_frames=%lld error=%s\n",
                     label.c_str(), static_cast<long long>(diag.decoded_video_frames), prog.error.c_str());
        std::abort();
    }
    if (expect_audio && diag.decoded_audio_samples <= 0) {
        std::fprintf(stderr, "FAIL [%s]: decoded_audio_samples=%lld audio_codec=%s\n",
                     label.c_str(), static_cast<long long>(diag.decoded_audio_samples), diag.audio_codec.c_str());
        std::abort();
    }
    assert(!expect_audio || (diag.audio_status=="aud:ok" && nonzero_grains>initial));
    assert(diag.decode.initialized && diag.decode.ms>=0);
    assert(first_frame.pts_ms>=0 && first_frame.pts_ms<500 && prog.position_ms<1000);
    assert(first_frame.width > 0 && first_frame.height > 0);
    assert(first_frame.bit_depth == expected_bits);
    if(label=="VP9-8bit-Opus-WebM"){
        assert(first_frame.coded_height==1088 && first_frame.height==1080 && first_frame.width==1920);
        assert(diag.height==1080);
    }
    if(expected_bits==10)assert(first_frame.width==3840&&first_frame.height==2160);
    const std::size_t bpp = expected_bits > 8 ? 2u : 1u;
    assert(first_frame.owner && first_frame.owner->buf[0]);
    assert(first_frame.y.data()==first_frame.owner->data[0] && first_frame.u.data()==first_frame.owner->data[1]
           && first_frame.v.data()==first_frame.owner->data[2]);
    assert(first_frame.stride_y>=first_frame.width && first_frame.stride_uv>=first_frame.width/2);
    assert(first_frame.y.size()==((first_frame.height-1)*first_frame.stride_y+first_frame.width)*bpp);
    assert(first_frame.u.size()==((first_frame.height/2-1)*first_frame.stride_uv+first_frame.width/2)*bpp);
    assert(first_frame.v.size()==first_frame.u.size());
    if (expected_cs >= 0) assert(first_frame.colorspace == expected_cs);
    if (expected_trc >= 0) assert(first_frame.transfer == expected_trc);

    // Ensure non-empty luminance pixels.
    bool non_zero = false;
    for (unsigned char b : first_frame.y) { if (b != 0) { non_zero = true; break; } }
    assert(non_zero);

    // Verify pause / resume / seek cleanly without crashing or erroring.
    if (player.running()) {
        player.command("pause");
        assert(player.paused());
        player.command("resume");
        assert(!player.paused());
        for(int i=0;i<12;++i){
            player.command("forward");
            player.command("rewind");
        }
        player.seek_ms(1000);
        const auto seek_deadline = std::chrono::steady_clock::now() + std::chrono::seconds(4);
        bool post_seek = false;
        while (std::chrono::steady_clock::now() < seek_deadline && player.running()) {
            trofy::YuvFrame sf;
            if (player.next_frame(sf)) {
                assert(sf.pts_ms>=1000 && sf.pts_ms<1400);
                post_seek = true;
                break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        assert(post_seek);
        const int submitted=nonzero_grains;
        while(nonzero_grains==submitted && std::chrono::steady_clock::now()<seek_deadline)::usleep(1000);
        assert(nonzero_grains>submitted);
        if (label=="VP9-8bit-Opus-WebM") {
            player.command("rewind");
            bool restarted=false;
            const auto until=std::chrono::steady_clock::now()+std::chrono::seconds(4);
            while (player.running() && std::chrono::steady_clock::now()<until) {
                trofy::YuvFrame sf;
                if (player.next_frame(sf) && sf.pts_ms<500 && player.progress().position_ms<500) {
                    restarted=true;
                    break;
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
            }
            assert(restarted);
        }
    }
    assert(player.progress().error.empty());

    // Deterministic stop & zero leaks.
    player.command("stop");
    assert(!player.running());

    // Verify extract_video_keyframe_io produces a real non-empty thumbnail too.
    trofy::VideoStreamClient sc;
    std::atomic<bool> cancel{false};
    std::string sc_err;
    assert(sc.open(1, key, cancel, &sc_err));
    struct Ctx { trofy::VideoStreamClient* c; std::atomic<bool>* cancel; } ctx{&sc, &cancel};
    trofy::CustomVideoIO io{
        &ctx,
        [](void* op, unsigned char* buf, int sz) {
            auto* p = static_cast<Ctx*>(op);
            return p->c->read(buf, sz, *p->cancel);
        },
        [](void* op, int64_t off, int whence) {
            auto* p = static_cast<Ctx*>(op);
            return p->c->seek(off, whence);
        }
    };
    trofy::OriginalImage thumb;
    assert(trofy::extract_video_keyframe_io(io, thumb, 640, 360));
    assert(thumb.width > 0 && thumb.height > 0 && !thumb.argb.empty());
    sc.close();

    std::printf("PASS [%s]: %dx%d %dbit cs=%d trc=%d vcodec=%s acodec=%s vframes=%lld asamples=%lld thumb=%ux%u\n",
                label.c_str(), first_frame.width, first_frame.height, first_frame.bit_depth,
                first_frame.colorspace, first_frame.transfer,
                diag.video_codec.c_str(), diag.audio_codec.c_str(),
                static_cast<long long>(diag.decoded_video_frames),
                static_cast<long long>(diag.decoded_audio_samples),
                thumb.width, thumb.height);
}

int main(int argc, char** argv) {
    if (argc < 5) {
        std::fprintf(stderr, "Usage: %s <media_root> <vp9_8bit_key> <vp9_10bit_hdr_key> <h264_aac_key> [hevc_aac_key]\n", argv[0]);
        return 2;
    }
    g_media_root = argv[1];
    {
        std::atomic<bool> cancel{false};
        assert(trofy::read_through_loader(1,cancel,3000,{"","web",""})=="WEB:STANDBY");
        trofy::receive_web_events();
        assert(trofy::avatar_change.exchange(0)==1);
        resets=3;
        auto art=[&](std::vector<trofy::ArtRequest> batch){
            auto out=trofy::read_original_batch(1,cancel,3000,batch,4096);
            for(auto& item:out)assert(item.error.empty()&&item.image.argb.size()==1);
        };
        std::thread covers([&]{art({{"cover","PPSA00001"},{"cover","PPSA00002"}});});
        std::thread gallery([&]{art({{"mediaThumb","photo/Test Game/shot.png"},{"mediaThumb",argv[2]}});});
        std::thread avatar([&]{art({{"avatar","profile"}});});
        std::atomic<bool> stop{false};
        trofy::VideoStreamClient stream;
        unsigned char buf[16]{};
        assert(stream.open(1,argv[2],stop)&&stream.seek(100,SEEK_SET)==100&&stream.read(buf,16,stop)==16);
        covers.join();gallery.join();avatar.join();
        trofy::VideoStreamClient ranged;
        assert(ranged.open(1,"video/test/missing.mp4",cancel)&&ranged.read(buf,16,cancel)==4&&!std::memcmp(buf,"test",4));
        ranged.close();
        trofy::interrupt_reader_sessions();
        assert(stream.read(buf,16,stop)==16&&stream.seek(0,SEEK_CUR)==132);
        stop=true;stream.close();
        assert(!resets&&attempts==9&&!uploading);
        stream.close();trofy::close_web_session();
        assert(!g_open_sockets&&!g_open_pools&&!g_net_refs);
        std::puts("PASS: serialized concurrent uploads, reset/pipe/again retries, avatar event, seek/cancel, private Range fallback");
    }
    test_key_validation();

    // Missing file must return a specific errno diagnostic with resolved path tail.
    {
        trofy::NativeVideoPlayer missing;
        assert(missing.open(1, "video/NPXS40087/PPSA00001/000/does_not_exist.webm"));
        for(int i=0;i<400&&missing.running();++i)std::this_thread::sleep_for(std::chrono::milliseconds(10));
        const std::string err = missing.progress().error;
        assert(err.find("errno=")!=err.npos&&err.find("ELF=64")!=err.npos);
        assert(err.find("open=") != std::string::npos);
        assert(err.find("path=") != std::string::npos);
        assert(err.find("does_not_exist.webm") != std::string::npos);
        std::printf("PASS [missing-diagnostic]: %s\n", err.c_str());
    }

    // HttpRangeStream fallback: 64-bit Content-Range parsing, buffered reads, and seek/AVSEEK_SIZE.
    {
        std::uint64_t total = 0;
        assert(trofy::HttpRangeStream::parse_content_range_total("bytes 0-99/5000000000", total) && total == 5000000000ULL);
        assert(!trofy::HttpRangeStream::parse_content_range_total("bytes */*", total));
        static std::string synthetic(600000, '\0');
        for (std::size_t i = 0; i < synthetic.size(); ++i) synthetic[i] = static_cast<char>((i * 31u + 7u) & 0xffu);
        auto fetch = [](void* ctx, std::uint64_t start, std::uint64_t end, std::uint64_t& out_total, int& out_status, std::string& out_body) -> bool {
            const auto& src = *static_cast<const std::string*>(ctx);
            if (start >= src.size()) { out_status = 416; return false; }
            const std::uint64_t clamped_end = std::min<std::uint64_t>(end, src.size() - 1);
            out_total = src.size();
            out_status = 206;
            out_body = src.substr(static_cast<std::size_t>(start), static_cast<std::size_t>(clamped_end - start + 1));
            return true;
        };
        trofy::HttpRangeStream http;
        int status = 0;
        assert(http.open(&synthetic, fetch, &status) && status == 206);
        assert(http.seek(0, 0x10000 /* AVSEEK_SIZE */) == static_cast<std::int64_t>(synthetic.size()));
        assert(http.seek(400000, SEEK_SET) == 400000);
        unsigned char buf[1024]{};
        assert(http.read(buf, sizeof buf) == static_cast<int>(sizeof buf));
        assert(std::memcmp(buf, synthetic.data() + 400000, sizeof buf) == 0);
        assert(http.seek(-1024, SEEK_END) == static_cast<std::int64_t>(synthetic.size() - 1024));
        assert(http.read(buf, sizeof buf) == static_cast<int>(sizeof buf));
        assert(std::memcmp(buf, synthetic.data() + synthetic.size() - 1024, sizeof buf) == 0);
        assert(http.read(buf, 16) == 0); // EOF
        std::puts("PASS [http-range-fallback]: 64-bit Content-Range, seek, and buffered read");
    }

    test_clip("VP9-8bit-Opus-WebM", argv[2], 8, -1, 0, true);
    test_clip("VP9-10bit-PQ-Opus-WebM", argv[3], 10, 2, 1, true);
    test_clip("H264-AAC-MP4", argv[4], 8, -1, 0, true);
    if (argc >= 6 && argv[5][0]) {
        test_clip("HEVC-AAC-MP4", argv[5], 8, -1, 0, true);
    }
    auto verify_h264_high = [&](const char* name, const char* key, int min_fps, int max_fps, const char* expected_pix_fmt) {
        trofy::NativeVideoPlayer hp;
        const int initial = nonzero_grains;
        assert(hp.open(1, key));
        int64_t prev_pts = -1;
        int frames_seen = 0;
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
        while (std::chrono::steady_clock::now() < deadline && hp.running()) {
            trofy::YuvFrame f;
            if (hp.next_frame(f)) {
                assert(f.width == 1920 && f.height == 1080);
                if (frames_seen == 0) assert(f.pts_ms >= 0 && f.pts_ms < 500);
                if (expected_pix_fmt && std::strcmp(expected_pix_fmt, "yuvj420p") == 0) {
                    assert(f.full_range);
                }
                assert(f.pts_ms > prev_pts);
                prev_pts = f.pts_ms;
                ++frames_seen;
            }
            const auto d = hp.diagnostics();
            if (frames_seen >= 8 && d.audio_status == "aud:ok" && nonzero_grains > initial) break;
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        const auto d = hp.diagnostics();
        assert(frames_seen >= 8);
        assert((d.active_thread_type & FF_THREAD_FRAME) != 0);
        assert(d.thread_count == 4);
        assert(d.has_b_frames > 0);
        assert(d.target_fps >= min_fps && d.target_fps <= max_fps);
        assert(d.audio_status == "aud:ok");
        assert(!d.pix_fmt.empty());
        if (expected_pix_fmt) assert(d.pix_fmt == expected_pix_fmt);
        assert(hp.progress().error.empty());
        // Verify instant coalesced +/-10s seeks never snap back to pre-seek frames.
        const auto before_seek = hp.progress();
        const int64_t dur = before_seek.duration_ms;
        if (dur >= 35000) {
            hp.command("forward");
            hp.command("forward");
            hp.command("forward");
            const auto after_3 = hp.progress();
            assert(after_3.seeking);
            assert(after_3.position_ms == trofy::clip_time(before_seek.position_ms + 30000, dur));
            hp.command("rewind");
            const auto after_rev = hp.progress();
            assert(after_rev.seeking);
            assert(after_rev.position_ms == trofy::clip_time(after_3.position_ms - 10000, dur));
        } else {
            hp.seek_ms(1200);
            const auto after_s = hp.progress();
            assert(after_s.seeking && after_s.position_ms == trofy::clip_time(1200, dur));
        }
        hp.shutdown();
        std::printf("PASS [%s]: frames=%d target_fps=%d bframes=%d thr=%d/%d sk=%llu drp=%llu fmt=%s aud=%s\n",
                    name, frames_seen, d.target_fps, d.has_b_frames,
                    d.active_thread_type, d.thread_count,
                    static_cast<unsigned long long>(d.avio_seeks),
                    static_cast<unsigned long long>(d.dropped_frames),
                    d.pix_fmt.c_str(), d.audio_status.c_str());
    };
    if (argc >= 7 && argv[6][0]) {
        verify_h264_high("H264-1080p60-High-BFrames-MP4", argv[6], 59, 60, "yuv420p");
    }
    if (argc >= 8 && argv[7][0]) {
        verify_h264_high("H264-1080p30-High-BFrames-YUVJ420P-MP4", argv[7], 29, 31, "yuvj420p");
    }
    if (argc >= 9 && argv[8][0]) {
        // Reproduces PS5 drp explosion: 1-second video chunk followed by 1-second audio chunk.
        // Before the fix, audio_empty_ bypassed queue backpressure and send_video(EAGAIN) called
        // drain_video(true), evicting on-time frames from frame_queue_ and collapsing fps to ~10-20/60.
        trofy::NativeVideoPlayer cp;
        const int initial = nonzero_grains;
        assert(cp.open(1, argv[8]));
        int64_t prev_pts = -1;
        int shown = 0;
        bool started = false;
        auto start = std::chrono::steady_clock::now();
        const auto wait_first = start + std::chrono::seconds(5);
        while (!started && std::chrono::steady_clock::now() < wait_first && cp.running()) {
            trofy::YuvFrame f;
            if (cp.next_frame(f)) {
                started = true;
                prev_pts = f.pts_ms;
                ++shown;
                start = std::chrono::steady_clock::now();
                break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        assert(started);
        while (std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count() < 2600 && cp.running()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
            trofy::YuvFrame f;
            if (cp.next_frame(f)) {
                assert(f.width == 1920 && f.height == 1080);
                assert(f.pts_ms > prev_pts);
                prev_pts = f.pts_ms;
                ++shown;
            }
        }
        const auto d = cp.diagnostics();
        cp.shutdown();
        assert(d.target_fps >= 59 && d.target_fps <= 60);
        assert(d.audio_status == "aud:ok" && nonzero_grains > initial);
        assert(d.dropped_frames == 0);
        assert(shown >= 145 && d.actual_fps >= 55 && d.actual_fps <= 62);
        std::printf("PASS [H264-1080p60-Chunked-1s-MP4]: shown=%d fps=%d/%d bframes=%d drp=%llu sk=%llu fmt=%s aud=%s\n",
                    shown, d.actual_fps, d.target_fps, d.has_b_frames,
                    static_cast<unsigned long long>(d.dropped_frames),
                    static_cast<unsigned long long>(d.avio_seeks),
                    d.pix_fmt.c_str(), d.audio_status.c_str());
    }

    {
        auto expect_audio_err=[&](const char* expected, bool released_before_status){
            trofy::NativeVideoPlayer player;
            assert(player.open(1,argv[4]));
            for(int i=0;i<3000 && player.diagnostics().audio_status=="aud:none";++i)::usleep(1000);
            const auto status=player.diagnostics().audio_status;
            assert(status==expected && (!released_before_status || !audio_owned));
            player.shutdown();
            assert(!audio_owned);
        };
        init_error=static_cast<int>(0x80260001u);
        expect_audio_err("aud:err:init:0x80260001", true);
        init_error=0;

        open_error=static_cast<int>(0x80020002u);
        expect_audio_err("aud:err:open:0x80020002", true);
        open_error=0;

        vol_error=static_cast<int>(0x80260009u);
        expect_audio_err("aud:err:vol:0x80260009", true);
        vol_error=0;

        out_error=static_cast<int>(0x80260003u);
        expect_audio_err("aud:err:out:0x80260003", false);
        out_error=0;

        // Transient PORT_FULL / BUSY collisions during UI mixer handoff must retry and succeed.
        open_calls=0;
        open_busy_retries=2;
        trofy::NativeVideoPlayer player;
        assert(player.open(1,argv[4]));
        for(int i=0;i<3000 && player.diagnostics().audio_status=="aud:none";++i)::usleep(1000);
        assert(player.diagnostics().audio_status=="aud:ok" && open_calls==3);
        player.shutdown();
        assert(saw_drain && !audio_owned);
        std::puts("PASS: stage-tagged AudioOut errors, busy/port-full retry, drain, and UI handoff");
    }
    // Block AudioOut while the decoder fills the frame ring. Neither
    // presentation nor seek invalidation may wait on the device write.
    {
        trofy::NativeVideoPlayer player;
        hold_audio=true;
        assert(player.open(1,argv[4]));
        auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(4);
        while(!in_output || player.diagnostics().decoded_video_frames<3){
            assert(std::chrono::steady_clock::now()<deadline);
            ::usleep(1000);
        }
        const auto max_q=static_cast<int64_t>(trofy::max_queued_frames_for(320,180,8));
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        const auto filled=player.diagnostics().decoded_video_frames;
        assert(filled>=3 && filled<=max_q);
        trofy::YuvFrame frame;
        assert(player.next_frame(frame));
        player.command("pause");
        player.seek_ms(1000);
        assert(player.progress().position_ms == 1000 && player.progress().seeking);
        assert(!player.next_frame(frame));
        hold_audio=false;
        player.shutdown();
        assert(!in_output && !audio_owned);
    }
    assert(saw_video_thread);
    // Rapid switching stress test across all clips.
    {
        trofy::NativeVideoPlayer rapid;
        for (int round = 0; round < 3; ++round) {
            assert(rapid.open(1, argv[2]));
            std::this_thread::sleep_for(std::chrono::milliseconds(25));
            assert(rapid.open(1, argv[3]));
            std::this_thread::sleep_for(std::chrono::milliseconds(25));
            assert(rapid.open(1, argv[4]));
            std::this_thread::sleep_for(std::chrono::milliseconds(25));
            rapid.command("forward");
            rapid.command("rewind");
            rapid.shutdown();
            assert(!rapid.running());
        }
        std::puts("PASS: rapid clip switching teardown cleanly");
    }

    assert(g_open_sockets.load() == 0);
    assert(g_open_pools.load() == 0);
    assert(g_net_refs.load() == 0);
    std::puts("PASS: zero socket/pool/net leaks");
    return 0;
}
