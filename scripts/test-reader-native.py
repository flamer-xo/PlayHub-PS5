"""Compile and test the one-shot reader on Linux, never on the console."""
from pathlib import Path
import hashlib, shutil, os
import tempfile
import subprocess
import sys
root = Path(__file__).resolve().parents[1]
out = root / "output/reader-tests"; out.mkdir(exist_ok=True)
llvm = Path("/usr/lib/llvm-18/bin")
if not (llvm/"clang++").exists(): llvm=Path(shutil.which("clang++")).parent
def run(args):
    result = subprocess.run([str(arg) for arg in args])
    if result.returncode: sys.exit(result.returncode)
run([sys.executable,root/"scripts/prepare-image-codecs.py"])
run([llvm/"clang++","-std=c++20","-include","initializer_list",root/"tests/system_language.cpp","-o",out/"system-language-host"])
run([out/"system-language-host"])
run([llvm/"clang++","-std=c++20","-O2","-Wall","-Wextra","-Werror",root/"tests/media_player.cpp","-pthread","-o",out/"media-host"])
run([llvm/"clang++","-std=c++20","-O2","-Wall","-Wextra","-Werror",root/"tests/video_pipeline.cpp","-pthread","-o",out/"video-pipeline-host"])
run([out/"video-pipeline-host"])
run([out/"media-host"])
run([llvm/"clang++","-std=c++20","-O2","-Wall","-Wextra","-Werror",root/"tests/trigger_repeat.cpp","-o",out/"trigger-repeat-host"])
run([out/"trigger-repeat-host"])
run([llvm/"clang++","-std=c++20","-O2","-Wall","-Wextra","-Werror",root/"tests/square_press.cpp","-o",out/"square-press-host"])
run([out/"square-press-host"])
run([llvm/"clang++","-std=c++20","-O2","-Wall","-Wextra","-Werror",root/"tests/photo_blup.cpp","-o",out/"photo-blup-host"])
run([out/"photo-blup-host"])
run([llvm/"clang++","-std=c++20","-O2","-Wall","-Wextra","-Werror",root/"tests/feedback_pulse.cpp","-o",out/"feedback-pulse-host"])
run([out/"feedback-pulse-host"])
run([llvm/"clang++","-std=c++20","-O2","-Wall","-Wextra","-Werror",root/"tests/arena_budget.cpp","-o",out/"arena-budget-host"])
run([out/"arena-budget-host"])
if shutil.which("ffmpeg") and (os.environ.get("FFMPEG_INCLUDE_DIR") or Path("/usr/include/x86_64-linux-gnu/libavformat/avformat.h").exists() or Path("/usr/include/libavformat/avformat.h").exists()):
    run([llvm/"clang++","-std=c++20","-O2","-Wall","-Wextra","-Werror","-DTROFY_HAVE_FFMPEG=1",
         *(["-I",os.environ["FFMPEG_INCLUDE_DIR"]] if os.environ.get("FFMPEG_INCLUDE_DIR") else []),
         root/"native/reader_broker.cpp",root/"tests/video_player_e2e.cpp","-lavformat","-lavcodec","-lswresample","-lswscale","-lavutil","-lpthread","-lm",
         "-o",out/"video-player-e2e-host"])
    with tempfile.TemporaryDirectory() as vdir:
        vroot=Path(vdir)
        vp9_8_key="video/NPXS40087/PPSA01234/000/20261229_120000_00000001.webm"
        vp9_10_key="video/_QkVidEdt/Cyberpunk 2077 (PS5)/HDR Clip (PQ).webm"
        h264_key="video/_ContExpt/Gran Turismo 7/Replay Clip.mp4"
        hevc_key="video/_QkVidEdt/Alan Wake 2/HEVC Clip.mp4"
        h264_trophy_key="video/NPXS40087/PPSA01234/000/TrophyClip60.MP4"
        h264_30_key="video/NPXS40087/PPSA01234/000/RegularClip30.mp4"
        h264_frag_key="video/NPXS40087/PPSA01234/000/ChunkedH264_60.mp4"
        for k in (vp9_8_key,vp9_10_key,h264_key,hevc_key,h264_trophy_key,h264_30_key,h264_frag_key):
            (vroot/k).parent.mkdir(parents=True,exist_ok=True)
        ff_base=["ffmpeg","-hide_banner","-loglevel","error","-y",
                 "-f","lavfi","-i","testsrc=size=320x180:rate=30:duration=2",
                 "-f","lavfi","-i","sine=frequency=440:sample_rate=48000:duration=2"]
        padded=[arg.replace("testsrc=size=320x180:rate=30","color=c=navy:size=1920x1088:rate=5") for arg in ff_base]
        run([*padded,"-c:v","libvpx-vp9","-pix_fmt","yuv420p","-b:v","300k","-deadline","realtime","-cpu-used","8",
             "-c:a","libopus","-b:a","64k","-output_ts_offset","3163",vroot/vp9_8_key])
        # Exercise the console-sized 10-bit planes without a long 4K encode.
        hdr=[arg.replace("testsrc=size=320x180:rate=30","color=c=navy:size=3840x2160:rate=4") for arg in ff_base]
        run([*hdr,"-c:v","libvpx-vp9","-profile:v","2","-pix_fmt","yuv420p10le",
             "-color_primaries","bt2020","-color_trc","smpte2084","-colorspace","bt2020nc",
             "-b:v","400k","-deadline","realtime","-cpu-used","8",
             "-c:a","libopus","-b:a","64k",vroot/"pq-source.webm"])
        # Some libvpx builds discard transfer metadata while encoding. Set it on the WebM track.
        run(["ffmpeg","-hide_banner","-loglevel","error","-y","-i",vroot/"pq-source.webm","-c","copy",
             "-color_primaries","bt2020","-color_trc","smpte2084","-colorspace","bt2020nc","-output_ts_offset","5297",vroot/vp9_10_key])
        run([*ff_base,"-c:v","libx264","-pix_fmt","yuv420p","-preset","ultrafast","-tune","zerolatency",
             "-c:a","aac","-b:a","64k","-movflags","+faststart",vroot/h264_key])
        run([*ff_base,"-c:v","libx265","-pix_fmt","yuv420p","-preset","ultrafast","-x265-params","log-level=error",
             "-c:a","aac","-b:a","64k","-movflags","+faststart",vroot/hevc_key])
        h264_60=[arg.replace("testsrc=size=320x180:rate=30","color=c=steelblue:size=1920x1080:rate=60") for arg in ff_base]
        run([*h264_60,"-c:v","libx264","-profile:v","high","-level:v","4.2","-bf","3","-x264-params","slices=1","-pix_fmt","yuv420p","-preset","veryfast",
             "-c:a","aac","-b:a","64k","-output_ts_offset","2.5","-movflags","+faststart",vroot/h264_trophy_key])
        h264_30=[arg.replace("testsrc=size=320x180:rate=30","color=c=darkgreen:size=1920x1080:rate=30") for arg in ff_base]
        run([*h264_30,"-c:v","libx264","-profile:v","high","-level:v","4.0","-bf","3","-x264-params","slices=1","-pix_fmt","yuvj420p","-preset","veryfast",
             "-c:a","aac","-b:a","64k","-max_interleave_delta","0",vroot/h264_30_key])
        # 1-second chunk-interleaved 1080p60 High-profile B-frame MP4 reproducing PS5 drp explosion.
        run(["ffmpeg","-hide_banner","-loglevel","error","-y",
             "-f","lavfi","-i","color=c=teal:size=1920x1080:rate=60:duration=4",
             "-f","lavfi","-i","sine=frequency=440:sample_rate=48000:duration=4",
             "-c:v","libx264","-profile:v","high","-level:v","4.2","-bf","3","-x264-params","slices=1",
             "-pix_fmt","yuv420p","-preset","ultrafast",
             "-c:a","aac","-b:a","64k",
             "-frag_duration","1000000","-movflags","+frag_keyframe+empty_moov",vroot/h264_frag_key])
        run([out/"video-player-e2e-host",vroot,vp9_8_key,vp9_10_key,h264_key,hevc_key,h264_trophy_key,h264_30_key,h264_frag_key])
else:
    print("SKIP: video_player_e2e (install ffmpeg libavformat-dev libavcodec-dev libswresample-dev libswscale-dev libavutil-dev)")
jxr=root/"vendor/trofy-jxrlib";jxr_out=out/"jxr";jxr_out.mkdir(exist_ok=True)
jxr_sources=[*('image/sys/'+n+'.c' for n in ('adapthuff','image','strcodec','strPredQuant','strTransform','perfTimerANSI')),
    *('image/decode/'+n+'.c' for n in ('decode','postprocess','segdec','strdec','strInvTransform','strPredQuantDec','JXRTranscode')),
    *('jxrgluelib/'+n+'.c' for n in ('JXRGlue','JXRGlueJxr','JXRGluePFC','JXRMeta'))]
jxr_objects=[]
for relative in jxr_sources:
    source=jxr/relative;obj=jxr_out/(source.stem+'.o');jxr_objects.append(obj)
    command=[llvm/"clang","-std=c11","-O2","-w","-D__ANSI__","-DNDEBUG","-DDISABLE_PERF_MEASUREMENT","-ffunction-sections","-fdata-sections",
      "-Dmalloc=trofy_codec_malloc","-Dcalloc=trofy_codec_calloc","-Drealloc=trofy_codec_realloc","-Dfree=trofy_codec_free",
      "-include",root/"native/jxr_compat.h","-I",jxr/"common/include","-I",jxr/"image/sys","-I",jxr/"jxrgluelib","-c",source,"-o",obj]
    digest=hashlib.sha256((str(command)+hashlib.sha256(source.read_bytes()).hexdigest()+hashlib.sha256((root/"native/jxr_compat.h").read_bytes()).hexdigest()).encode()).hexdigest()
    stamp=obj.with_suffix('.sha256')
    if not obj.exists() or not stamp.exists() or stamp.read_text()!=digest:
        run(command);stamp.write_text(digest)
review = root/"vendor/trofy-sdk-review"
if hashlib.sha256((review/"patch.c").read_bytes()).hexdigest() != "a9cf1814874f3c2c4b337a23270a80ff159b2e6247f9781018bbe1def1845deb":
    raise RuntimeError("SDK startup test source differs from reviewed upstream source")
run([llvm/"clang", "-std=c11", "-Wall", "-Wextra", "-Werror", "-I", review,
     root/"tests/sdk_startup.c",review/"patch.c","-o",out/"sdk-startup-host"])
run([out/"sdk-startup-host"])
run([llvm/"clang", "-std=c11", "-D_POSIX_C_SOURCE=200809L", "-Wall", "-Wextra", "-Werror",
     "-c", root/"native/payload_barriers.c", "-o", out/"barriers.o"])
wraps = ["openat","mkdirat","fstatat","unlinkat","renameat","open", "fopen", "freopen", "fdopen", "unlink", "remove", "rename", "mkdir", "rmdir", "chmod",
         "fchmod", "chown", "fchown", "truncate", "ftruncate", "pwrite", "write", "system", "getenv", "fork", "execve"]
run([llvm/"clang","-std=c11","-Wall","-Wextra","-Werror",root/"tests/payload_barriers.c",out/"barriers.o",
     *["-Wl,--wrap="+w for w in wraps],"-o",out/"barriers-host"])
with tempfile.TemporaryDirectory() as temporary:
    sentinel=Path(temporary)/"must-stay-unchanged";sentinel.write_bytes(b"read-only")
    run([out/"barriers-host",sentinel])
    assert sentinel.read_bytes()==b"read-only" and list(Path(temporary).iterdir())==[sentinel]
run([llvm/"clang++","-std=c++20","-O2","-Wall","-Wextra","-Werror","-I",root/"vendor/trofy-reader",
     root/"native/artwork.cpp",root/"tests/artwork.cpp","-o",out/"artwork-host"])
sys.path.insert(0,str(root/"tests"))
from check_reader_payload import png_fixture
with tempfile.TemporaryDirectory() as temporary:
    directory=Path(temporary)
    stripes=(b'\0'+(b'\0\0\0\xff'+b'\xff\xff\xff\xff')*256)*512
    fixtures=[png_fixture(),png_fixture(512,512,body=stripes),png_fixture(width=1025),png_fixture(body=b"\0"*(16*1024*1024)),b"\x89PNG\r\n\x1a\ntruncated"]
    paths=[]
    for i,data in enumerate(fixtures):
        path=directory/str(i);path.write_bytes(data);paths.append(path)
    run([out/"artwork-host",*paths])
print("PASS: area-filtered thin lines, 128/256/512 resolution, PNG/inflation bounds and pixel round-trip")
run([llvm/"clang++", "-std=c++20", "-O2", "-Wall", "-Wextra", "-Werror", "-fno-exceptions", "-fno-rtti",
     "-DTROFY_READER_TEST=1", "-DTROFY_READER_PAYLOAD=1", "-DJSON_NOEXCEPTION=1", "-I", root/"vendor/trofy-reader",
     root/"native/collector.cpp", root/"native/reader_payload.cpp", root/"native/artwork.cpp",root/"native/dds_image.cpp",root/"native/jxr_image.cpp",root/"native/codec_memory.cpp",
     "-D__ANSI__","-DNDEBUG","-Wno-ignored-qualifiers","-I",root/"vendor/trofy-jxrlib/common/include","-I",root/"vendor/trofy-jxrlib/image/sys","-I",root/"vendor/trofy-jxrlib/jxrgluelib",
     *jxr_objects,"-Wl,--gc-sections",
     root/"tests/payload_user.cpp", out/"barriers.o",
     root/"output/reader-sqlite-host.o", root/"output/reader-sha-host.o", *["-Wl,--wrap="+w for w in wraps],
     "-lpthread", "-lm", "-o", out/"payload-host"])
run([sys.executable,root/"tests/check_reader_payload.py",out/"payload-host"])
run([llvm/"clang++", "-std=c++20", "-O2", "-Wall", "-Wextra", "-Werror", root/"native/reader_broker.cpp",
     root/"tests/reader_broker.cpp", "-o", out/"broker-host"])
run([out/"broker-host"])

run([llvm/"clang++","-std=c++20","-O2","-Wall","-Wextra","-Werror","-ffunction-sections","-fdata-sections",
     "-DTROFY_LOCAL_READER=1","-I",root/"vendor/ps5-react/.deps/embeddedReact/engine/include","-I",root/"vendor/ps5-react/.deps/quickjsSource",
     root/"tests/demand_artwork.cpp","-Wl,--gc-sections","-lpthread","-o",out/"demand-artwork-host"])
run([out/"demand-artwork-host"])

run([llvm/"clang++","-std=c++20","-O2","-Wall","-Wextra","-Werror","-I",root/"vendor/trofy-reader",
     root/"native/dds_image.cpp",root/"tests/dds_image.cpp","-o",out/"dds-host"])
run([out/"dds-host"])

run([llvm/"clang++", "-std=c++20", "-O2", "-Wall", "-Wextra", "-Werror", "-fno-exceptions", "-fno-rtti",
     "-DTROFY_DISK_HELPER=1","-DTROFY_STORE_TEST=1","-DTROFY_STORE_TEST_WRAPPED=1","-DTROFY_READER_TEST=1", "-DTROFY_READER_PAYLOAD=1", "-DJSON_NOEXCEPTION=1", "-I", root/"vendor/trofy-reader",
     root/"native/persistent_store.cpp",root/"native/collector.cpp", root/"native/reader_payload.cpp", root/"native/artwork.cpp",root/"native/dds_image.cpp",root/"native/jxr_image.cpp",root/"native/codec_memory.cpp",
     "-D__ANSI__","-DNDEBUG","-Wno-ignored-qualifiers","-I",root/"vendor/trofy-jxrlib/common/include","-I",root/"vendor/trofy-jxrlib/image/sys","-I",root/"vendor/trofy-jxrlib/jxrgluelib",
     *jxr_objects,"-Wl,--gc-sections",
     root/"tests/payload_user.cpp", out/"barriers.o",
     root/"output/reader-sqlite-host.o", root/"output/reader-sha-host.o", *["-Wl,--wrap="+w for w in wraps],
     "-lpthread", "-lm", "-o", out/"payload-owned-host"])
run([sys.executable,root/"tests/check_owned_store_payload.py",out/"payload-owned-host"])
print('{"passed":true}')
