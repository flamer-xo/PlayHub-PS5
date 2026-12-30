"""Build Trofy with a minimal read-only host. Run under Linux/WSL.

The PS5 React checkout supplies pinned render/input/build dependencies only.
The checkout belongs to Trofy under vendor/. All outputs live in this project.
Only fixed loopback IPC to an existing reader loader; no external network,
installer, archive, elevation or browser-capture code is linked.
"""
import argparse, hashlib, io, json, os, re, shlex, shutil, subprocess, sys, tarfile, zipfile
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

ROOT=Path(__file__).resolve().parents[1]
parser=argparse.ArgumentParser()
parser.add_argument('--framework',type=Path,default=ROOT/'vendor/ps5-react')
parser.add_argument('--llvm',type=Path,default=Path('/usr/lib/llvm-18/bin'))
parser.add_argument('--incremental',action='store_true',help='Reuse pinned framework objects/tools; always rebuild Trofy and generated objects')
parser.add_argument('--web-diagnostics',action='store_true',help='Enable browser-only diagnostics by default in this test build')
parser.add_argument('--local-reader',action='store_true',help='Include reviewed one-shot local reader; hardware validation pending')
args=parser.parse_args()
framework=args.framework.resolve()
if not framework.is_relative_to(ROOT/'vendor'):
    raise RuntimeError('Use the independent framework checkout under Trofy/vendor')
sys.dont_write_bytecode=True
from framework_source import prepare_framework
prepare_framework(ROOT,framework)
from build_inputs import prepare_build_inputs
prepare_build_inputs(ROOT,framework)
sys.path.insert(0,str(framework/'tools'))
import common
from exfat_image import build_image
from payload_audit import verify_sdk, audit_reader, audit_updater
from json_native import prepare_native_json
from presentation_assets import presentation_files
subprocess.run([sys.executable,ROOT/'scripts/prepare-reader.py'],check=True)
subprocess.run([sys.executable,ROOT/'scripts/prepare-image-codecs.py'],check=True)
subprocess.run([sys.executable,ROOT/'scripts/prepare-updater.py'],check=True)
reader=ROOT/'vendor/trofy-reader'
reader_lock=json.loads((ROOT/'scripts/reader-dependencies.json').read_text())
updater_lock=json.loads((ROOT/'scripts/updater-dependencies.json').read_text())
version=json.loads((ROOT/'package.json').read_text())['version']
def source_inventory():
    inputs=[p for base in ('trofy','native','scripts') for p in sorted((ROOT/base).rglob('*'))
            if p.is_file() and p.suffix!='.pyc' and '__pycache__' not in p.parts]
    inputs += [ROOT/name for name in ('package.json','package-lock.json','web/controller.ts',
      'web/lab/trofy-web-paired.html','docs/images/trofy-logo.png','docs/QRCODE-MIT.txt','THIRD_PARTY_NOTICES.md')]
    inputs += sorted((ROOT/'web/lab/trofy-web').glob('*.ts*'))+sorted((ROOT/'web/lab/trofy-web').glob('*.css'))
    return {str(p.relative_to(ROOT)):common.digest(p) for p in inputs}
source_inputs=source_inventory()

build=ROOT/'output/native-build';build.mkdir(parents=True,exist_ok=True)
deps=framework/'.deps';er=deps/'embeddedReact';hui=deps/'platform';sdk=deps/'sdk/ps5-payload-sdk'
gl=deps/'ps5-opengl-sdk-1.0.0/sdk';llvm=args.llvm
config=json.loads((ROOT/'trofy/app.json').read_text(encoding='utf-8-sig'))
assert config['filesystemAccess']=='sandbox' and not config['networking']
env={**os.environ,'TROFY_WEB_DIAGNOSTICS':'1' if args.web_diagnostics else '0','LLVM_CONFIG':str(llvm/'llvm-config'),'PS5_CLANG':str(llvm/'clang'),'PS5_PAYLOAD_SDK':str(sdk),'USE_CCACHE':'0'}

def run(command,name,cwd=None):
    # All app-owned/generated objects are rebuilt even in incremental mode.
    # Unmodified, pinned dependencies may be reused after source/lock checks.
    reusable={'native-tool','libc-tool','libc','libc-self','renderer-config','renderer',
              *('compile-'+str(i) for i in (2,3,4,5,8,9,10,11,14,15,17,18))}
    if args.incremental and name in reusable:
        output=Path(command[-1]) if name not in ('renderer-config','renderer') else cross/'liber-software.a'
        if output.exists() and (build/(name+'.log')).exists():return
    print('Building:',name,flush=True)
    with (build/(name+'.log')).open('w') as out:
        result=subprocess.run([str(x) for x in command],env=env,cwd=cwd,stdout=out,stderr=subprocess.STDOUT)
    if result.returncode:
        print((build/(name+'.log')).read_text()[-8000:])
        raise RuntimeError(name+' failed')

generated=build/'generated';generated.mkdir(exist_ok=True)
native_json=build/'native-json'
native_json_receipt=prepare_native_json(ROOT,native_json)
common.generated_config(config,generated)
# All dependencies belong to the Trofy checkout, downloaded from pinned public sources.
if args.incremental and (framework/'.git').exists():
    subprocess.run(['git','-C',str(framework),'diff','--quiet','HEAD'],check=True)
    # The framework deliberately patches its pinned dependencies. Its
    # dependency() verifier below checks the exact approved patch stack;
    # comparing those patched trees directly to HEAD would reject them.
for name in ('embeddedReact','platform','quickjsSource'):
    common.dependency(name,deps/name)
    revision=subprocess.check_output(['git','-C',str(deps/name),'rev-parse','HEAD'],text=True).strip()
    if revision!=common.LOCK[name]['revision']:raise RuntimeError('Unexpected dependency revision: '+name)
if not (sdk/'bin/prospero-lld').exists():
    archive=common.fetch(common.LOCK['sdk']['url'],deps/'sdk.zip',common.LOCK['sdk']['sha256'])
    with zipfile.ZipFile(archive) as z:z.extractall(deps/'sdk')
    for executable in (sdk/'bin').iterdir():executable.chmod(executable.stat().st_mode|0o111)
if not gl.exists():
    archive=common.fetch('https://github.com/blackbearreloaded/ps5-opengl/releases/download/v1.0.0/ps5-opengl-sdk-1.0.0.tar.gz',deps/'opengl.tar.gz',common.LOCK['ps5OpenGL']['sha256'])
    with tarfile.open(archive) as z:z.extractall(deps,filter='data')
common.verify(gl/'manifest.sha256',common.LOCK['ps5OpenGL']['manifestSha256'])
for line in (gl/'manifest.sha256').read_text().splitlines():
    digest,name=line.split(maxsplit=1);common.verify(gl/name.lstrip('*'),digest)
if not (deps/'libclang_rt.builtins-x86_64.a').exists():
    name=common.LOCK['compilerRt']['package']
    archive=common.fetch('https://apt.llvm.org/jammy/pool/main/l/llvm-toolchain-18/'+name,deps/'compiler-rt.deb',common.LOCK['compilerRt']['sha256'])
    names=subprocess.check_output(['ar','t',str(archive)],text=True).splitlines()
    entry=next(n for n in names if n.startswith('data.tar'))
    raw=subprocess.check_output(['ar','p',str(archive),entry])
    if entry.endswith('.zst'):raw=subprocess.check_output(['zstd','-d','-q','-c'],input=raw)
    with tarfile.open(fileobj=io.BytesIO(raw)) as z:
        member=next(m for m in z.getmembers() if m.name.endswith('/libclang_rt.builtins-x86_64.a'))
        (deps/'libclang_rt.builtins-x86_64.a').write_bytes(z.extractfile(member).read())

# Isolated Node toolchain: never install packages into another app's checkout.
windows_node=bool(shutil.which('node.exe') and shutil.which('wslpath') and shutil.which('cmd.exe')) and not os.environ.get('TROFY_LINUX_NODE')
node_tools=build/('windows-tools' if windows_node else 'linux-tools');node_tools.mkdir(exist_ok=True)
js=er/'bridges/quickjs/js'
for name in ('package.json','package-lock.json'):shutil.copy2(js/name,node_tools/name)
node_path=lambda p:subprocess.check_output(['wslpath','-w',str(p)],text=True).strip() if windows_node else str(p)
if not (node_tools/'node_modules/esbuild').exists():
    run([*(['cmd.exe','/c','npm.cmd'] if windows_node else ['npm']),'ci','--prefix',node_path(node_tools),'--omit=dev','--no-audit','--no-fund'],'node-dependencies',ROOT)
from bundle_ui import prepare_bundler
prepare_bundler(framework,node_tools)
env.update(TROFY_NODE_TOOLS=node_path(node_tools),TROFY_FRAMEWORK=node_path(framework))
if windows_node:env['WSLENV']=env.get('WSLENV','')+':TROFY_NODE_TOOLS:TROFY_FRAMEWORK'
run(['node.exe' if windows_node else 'node',node_path(node_tools/'bundle.mjs'),node_path(er),node_path(ROOT/'trofy'),node_path(generated)],'bundle')

native=hui/'tooling/native'
tool=build/'native-tool'
run([llvm/'clang++','-std=c++20','-O2','-Wall','-Wextra','-Werror',*[native/(n+'.cpp') for n in ('native_app_builder','self_container','elf_object','sce_module_writer')],'-lz','-o',tool],'native-tool')
libc_tool=build/'libc-builder'
run([llvm/'clang++','-std=c++20','-O2','-Wall','-Wextra','-Werror',native/'libc_builder.cpp','-o',libc_tool],'libc-tool')
raw=build/'libc.raw.elf';runtime=build/'libc.prx'
run([libc_tool,native/'runtime/api-surface.txt',native/'runtime/imports.txt',raw],'libc')
common.verify(raw,'8ee6e124993e1af26420cb455890fd002f5d6c7e78883c860ce45734e7d002bb')
run([tool,'self','--sign','--in',raw,'--out',runtime],'libc-self')
common.verify(runtime,common.LOCK['runtimeShim']['sha256'])
cross=build/'renderer'
run([sdk/'bin/prospero-cmake','-S',framework/'native/ps5','-B',cross,'-DERUI_XFORM_W=672',f'-DER_ROOT={er}',f'-DFETCHCONTENT_SOURCE_DIR_QUICKJS={deps/"quickjsSource"}','-DCMAKE_BUILD_TYPE=Release'],'renderer-config')
run(['cmake','--build',cross,'--target','er-bridge-quickjs','er-software','-j','4'],'renderer')

# Keep the native arena boot-safe with tiered fallbacks independent of the QuickJS limit.
# Default PS5 flexible memory (~448 MiB) cannot guarantee a contiguous 384 MiB reservation.
heap=(hui/'src/runtime/app_heap.c').read_text()
heap,n=re.subn(r'static const size_t hui_heap_sizes\[\] = \{.*?\};','static const size_t hui_heap_sizes[] = {320 * HUI_MIB, 256 * HUI_MIB, 224 * HUI_MIB, 192 * HUI_MIB};',heap,flags=re.S)
if n!=1:raise RuntimeError('Heap source changed; review the budget before building')
if 'if (base == MAP_FAILED)' not in heap or 'continue;' not in heap:
    raise RuntimeError('Heap allocator is missing safe MAP_FAILED fallback')
(build/'app_heap.c').write_text(heap)
bundle=(generated/'app.bundle.js').read_bytes()
launch=(ROOT/'trofy/assets/trofy-launch.png').read_bytes()
if launch!=(ROOT/'trofy/sce_sys/pic0.png').read_bytes():raise RuntimeError("Native launch image must match pic0")
(build/'bundle.c').write_text('const char proof_bundle[] = {'+','.join(map(str,bundle))+',0};\nconst unsigned long proof_bundle_length = '+str(len(bundle))+';\n'
    +'const unsigned char launch_png[] = {'+','.join(map(str,launch))+'};\nconst unsigned long launch_png_size = '+str(len(launch))+';\n')
shared=framework/'native/shared'
# Integrate the mode request at the pinned HUI pre-initialize site. Leave
# the verified dependency checkout and its context/surface management intact.
egl=(hui/'src/platform/ps5/display_egl.cpp').read_text()
headers=egl.index('#include <ps5_opengl_display.h>')
namespace_start=egl.index('namespace hui::ps5',headers)
selection=egl.index('#ifdef PS5_OPENGL_DYNAMIC_DISPLAY',egl.index('bool Display::open('))
initialize=egl.index('    if (!eglInitialize(',selection)
(build/'display_egl.cpp').write_text(egl[:headers]+'#include "display_mode.hpp"\n'
    +egl[namespace_start:selection]+'    trofy::request_mode(display_, width, height);\n'+egl[initialize:])
sources=[ROOT/'native/trofy_host.cpp',ROOT/'native/read_only_api.cpp',framework/'native/ps5/time_compat.c',shared/'gl_presenter.cpp',shared/'js_heap.cpp',shared/'damage_tracker.cpp',generated/'assets.generated.c',build/'bundle.c',build/'display_egl.cpp',hui/'src/platform/ps5/pad.cpp',hui/'src/platform/ps5/system.cpp',hui/'src/core/input.cpp',build/'app_heap.c',ROOT/'native/runtime_shims.c',native/'app_crt.cpp',native/'app_cpp_runtime.cpp',ROOT/'native/collector.cpp',reader/'sqlite3.c',reader/'sha256.c']
includes=[ROOT/'native',reader,hui/'src',shared,framework/'native/ps5',generated,gl/'include',er/'engine/include',er/'bridges/quickjs',er/'backends/software',er/'engine/text',deps/'quickjsSource']
sources.extend([ROOT/'native/artwork.cpp',ROOT/'native/startup_artwork.cpp',ROOT/'native/demand_artwork.cpp'])
sources.extend([ROOT/'native/persistent_store.cpp',ROOT/'native/feedback.cpp',ROOT/'native/holiday_music_data.c',hui/'src/audio/mixer.cpp',hui/'src/platform/ps5/audio_out.cpp'])
sources.append(ROOT/'native/json_number.c')
# Checksum-pinned static FFmpeg 7.1.1 with VP9/VP8/H.264/HEVC + Opus/AAC/Vorbis + swresample + swscale.
ffmpeg_lock=json.loads((ROOT/'scripts/build-inputs-lock.json').read_text(encoding='utf-8'))['assets']['ffmpeg']
ffmpeg_cache=ROOT/'output/build-inputs'/ffmpeg_lock['filename']
ffmpeg_src=ROOT/'vendor/trofy-ffmpeg'
ffmpeg_build=ROOT/'output/ffmpeg-ps5-build'
ffmpeg_libs=[ffmpeg_build/p for p in ('libavformat/libavformat.a','libavcodec/libavcodec.a','libswresample/libswresample.a','libswscale/libswscale.a','libavutil/libavutil.a')]
if not ffmpeg_cache.exists():
    ffmpeg_cache.parent.mkdir(parents=True,exist_ok=True)
    common.fetch(ffmpeg_lock['upstream'],ffmpeg_cache,ffmpeg_lock['sha256'])
common.verify(ffmpeg_cache,ffmpeg_lock['sha256'])
if not (ffmpeg_src/'configure').is_file():
    if ffmpeg_src.exists():shutil.rmtree(ffmpeg_src)
    ffmpeg_src.mkdir(parents=True,exist_ok=True)
    with tarfile.open(ffmpeg_cache) as archive:
        for member in archive.getmembers():
            parts=Path(member.name).parts[1:]
            if not parts:continue
            rel=Path(*parts)
            if rel.is_absolute() or '..' in rel.parts:raise RuntimeError('Unexpected FFmpeg archive path')
            dest=ffmpeg_src/rel
            if member.isdir():dest.mkdir(parents=True,exist_ok=True)
            elif member.isfile():
                dest.parent.mkdir(parents=True,exist_ok=True)
                dest.write_bytes(archive.extractfile(member).read())
                if member.mode&0o111:dest.chmod(dest.stat().st_mode|0o111)
nasm_bin=shutil.which('nasm')
if not nasm_bin:raise RuntimeError('NASM required for Zen 2 FFmpeg')
ffmpeg_asm_flags=['--enable-x86asm','--enable-pic','--disable-inline-asm']
ps5_ff_cflags=f'-target x86_64-sie-ps5 -march=znver2 -msse4.2 -mavx -mavx2 -mfma -mno-avx512f -fvisibility-nodllstorageclass=default -isysroot {sdk} -isystem {sdk}/target/include -fno-stack-protector -fno-plt -femulated-tls -O2 -DPROSPERO=1 -ffunction-sections -fdata-sections'
ffmpeg_config=[
        ffmpeg_src/'configure',
        f'--prefix={ffmpeg_build}/install',
        '--enable-cross-compile','--arch=x86_64','--target-os=freebsd',
        f'--cc={llvm}/clang',f'--ld={sdk}/bin/prospero-clang',
        f'--ar={llvm}/llvm-ar',f'--ranlib={llvm}/llvm-ranlib',f'--nm={llvm}/llvm-nm',f'--strip={llvm}/llvm-strip',
        f'--extra-cflags={ps5_ff_cflags}',f'--extra-ldflags=-L{sdk}/target/lib',
        '--disable-everything',*ffmpeg_asm_flags,'--disable-avx512','--disable-avx512icl',
        '--disable-programs','--disable-doc','--disable-network','--disable-autodetect',
        '--disable-avdevice','--disable-avfilter','--disable-postproc',
        '--disable-zlib','--disable-bzlib','--disable-lzma','--disable-iconv',
        '--disable-debug','--disable-shared','--enable-static','--enable-pthreads',
        '--disable-symver','--disable-stripping',
        '--enable-protocol=file',
        '--enable-demuxer=matroska,mov',
        '--enable-decoder=vp9,vp8,h264,hevc,opus,aac,vorbis',
        '--enable-parser=vp9,vp8,h264,hevc,opus,aac,vorbis',
        '--enable-swresample','--enable-swscale',
]
ffmpeg_stamp=hashlib.sha256(json.dumps([ffmpeg_lock['sha256'],*map(str,ffmpeg_config)]).encode()).hexdigest()
ffmpeg_stamp_file=ffmpeg_build/'stamp.txt'
if not (ffmpeg_stamp_file.is_file() and ffmpeg_stamp_file.read_text()==ffmpeg_stamp and all(lib.is_file() for lib in ffmpeg_libs)):
    if ffmpeg_build.exists():shutil.rmtree(ffmpeg_build)
    ffmpeg_build.mkdir(parents=True)
    ff_env={**env,'PATH':str(llvm)+':'+os.environ.get('PATH',''),'LLVM_CONFIG':str(llvm/'llvm-config')}
    def run_ff(cmd,name):
        print('Building:',name,flush=True)
        with (build/(name+'.log')).open('w') as out:
            r=subprocess.run([str(x) for x in cmd],env=ff_env,cwd=ffmpeg_build,stdout=out,stderr=subprocess.STDOUT)
        if r.returncode:
            print((build/(name+'.log')).read_text()[-6000:])
            raise RuntimeError(name+' failed')
    run_ff(ffmpeg_config,'ffmpeg-config')
    run_ff(['make','-j',str(os.cpu_count() or 4)],'ffmpeg-build')
    ffmpeg_stamp_file.write_text(ffmpeg_stamp)

definitions=next(line.split('=',1)[1] for line in (cross/'bridge/engine/CMakeFiles/embedded-react.dir/flags.make').read_text().splitlines() if line.startswith('C_DEFINES ='))
objects=[]
for i,source in enumerate(sources):
    obj=build/f'{i}-{source.name}.o';cpp=source.suffix in ('.cpp','.cc')
    command=['sh',hui/'tooling/prospero-clang18','-march=x86-64','-mno-avx512f',*(['-std=c++20','-fno-exceptions','-fno-rtti'] if cpp else ['-std=c11']),'-O2','-Wall','-Wextra','-Werror','-DPROSPERO=1','-DGL_GLEXT_PROTOTYPES=1',*shlex.split(definitions),'-I',native_json,*[flag for p in includes for flag in ('-I',p)],'-c',source,'-o',obj]
    if source.name in ('collector.cpp','demand_artwork.cpp','persistent_store.cpp'):
        command.insert(3,'-DJSON_NOEXCEPTION=1')
        if args.local_reader:command.insert(3,'-DTROFY_LOCAL_READER=1')
    if source.name in ('trofy_host.cpp','demand_artwork.cpp'):
        command.insert(3,'-DTROFY_HAVE_FFMPEG=1')
        if args.local_reader and source.name=='trofy_host.cpp':command.insert(3,'-DTROFY_LOCAL_READER=1')
        command[3:3]=['-I',str(ffmpeg_src),'-I',str(ffmpeg_build)]
    if source.name=='persistent_store.cpp':
        command.insert(3,'-DTROFY_STORE_SESSION_ONLY=1')
        if args.local_reader:command.insert(3,'-DTROFY_REMOTE_STORE=1')
    if source.name=='read_only_api.cpp' and args.local_reader:command.insert(3,'-DTROFY_LOCAL_READER=1')
    if source.name=='sqlite3.c':
        command.remove('-Werror')
        command[3:3]=['-DSQLITE_THREADSAFE=1','-DSQLITE_TEMP_STORE=3','-DSQLITE_OMIT_WAL','-DSQLITE_OMIT_LOAD_EXTENSION','-DSQLITE_DEFAULT_MEMSTATUS=0']
    run(command,f'compile-{i}');objects.append(obj)
    if source.name in ('collector.cpp','persistent_store.cpp'):
        numeric_symbols=subprocess.check_output([llvm/'llvm-nm','--undefined-only',obj],text=True)
        if re.search(r'\bstrtod\s*$',numeric_symbols,re.M) or 'trofy_json_strtod' not in numeric_symbols:
            raise RuntimeError('Native JSON still depends on libc decimal conversion: '+source.name)

if args.local_reader:
    # Keep the SDK startup exception tied to the reviewed official bytes.
    sdk_evidence=verify_sdk(sdk,deps/'sdk.zip')
    payload_objects=[]
    web_assets=build/'web_assets.generated.cpp'
    run(['node.exe' if windows_node else 'node',node_path(ROOT/'scripts/build-web-assets.mjs'),
         node_path(build/'embedded-web'),node_path(web_assets),*(['--diagnostics'] if args.web_diagnostics else [])],'web-assets',ROOT)
    for source in (ROOT/'native/collector.cpp',ROOT/'native/reader_payload.cpp',ROOT/'native/payload_barriers.c',ROOT/'native/artwork.cpp',ROOT/'native/persistent_store.cpp',ROOT/'native/store_syscalls.c',ROOT/'native/web_service.cpp',web_assets):
        obj=build/('payload-'+source.name+'.o');cpp=source.suffix=='.cpp'
        run(['sh',hui/'tooling/prospero-clang18',*(['-std=c++20','-fno-exceptions','-fno-rtti'] if cpp else ['-std=c11']),
             '-O2','-ffunction-sections','-fdata-sections','-fstack-usage','-Wall','-Wextra','-Werror','-DTROFY_READER_PAYLOAD=1','-DTROFY_DISK_HELPER=1','-DTROFY_WEB_HELPER=1','-DJSON_NOEXCEPTION=1',
             '-I',reader,'-I',ROOT/'native','-c',source,'-o',obj],'payload-'+source.name)
        payload_objects.append(obj)
    image_lock=json.loads((ROOT/'scripts/image-dependencies.json').read_text())
    jxr=ROOT/'vendor/trofy-jxrlib'
    for relative,digest in image_lock['jxrlib']['files'].items():common.verify(jxr/relative,digest)
    common.verify(reader/'bcdec.h',image_lock['bcdec']['sha256'])
    jxr_sources=[*('image/sys/'+n+'.c' for n in ('adapthuff','image','strcodec','strPredQuant','strTransform','perfTimerANSI')),
      *('image/decode/'+n+'.c' for n in ('decode','postprocess','segdec','strdec','strInvTransform','strPredQuantDec','JXRTranscode')),
      *('jxrgluelib/'+n+'.c' for n in ('JXRGlue','JXRGlueJxr','JXRGluePFC','JXRMeta'))]
    jxr_includes=[jxr/'common/include',jxr/'image/sys',jxr/'jxrgluelib']
    for relative in jxr_sources:
        source=jxr/relative;obj=build/('jxr-'+source.stem+'.o')
        run(['sh',hui/'tooling/prospero-clang18','-std=c11','-O2','-w','-D__ANSI__','-DNDEBUG','-DDISABLE_PERF_MEASUREMENT',
          '-ffunction-sections','-fdata-sections','-Dmalloc=trofy_codec_malloc','-Dcalloc=trofy_codec_calloc','-Drealloc=trofy_codec_realloc','-Dfree=trofy_codec_free',
          '-include',ROOT/'native/jxr_compat.h',*[flag for p in jxr_includes for flag in ('-I',p)],'-c',source,'-o',obj],'jxr-'+source.stem)
        payload_objects.append(obj)
    for name in ('codec_memory','jxr_image','dds_image'):
        source=ROOT/'native'/(name+'.cpp');obj=build/('payload-'+name+'.o')
        run(['sh',hui/'tooling/prospero-clang18','-std=c++20','-fno-exceptions','-fno-rtti','-O2','-Wall','-Wextra','-Werror',
          '-Wno-ignored-qualifiers','-D__ANSI__','-DNDEBUG','-I',reader,*[flag for p in jxr_includes for flag in ('-I',p)],'-c',source,'-o',obj],'payload-'+name)
        payload_objects.append(obj)
    payload=build/'trofy-reader.elf' 
    payload_wraps=['openat','mkdirat','fstatat','unlinkat','renameat','open','fopen','freopen','fdopen','unlink','remove','rename','mkdir','rmdir','chmod',
                  'fchmod','chown','fchown','truncate','ftruncate','pwrite','write','system','getenv','fork','execve']
    run([sdk/'bin/prospero-clang++','-fno-exceptions','-fno-rtti','-Wl,--gc-sections',
         '-Wl,--undefined=__wrap_fork,--undefined=__wrap_execve','-o',payload,*payload_objects,
         objects[sources.index(reader/'sqlite3.c')],objects[sources.index(reader/'sha256.c')],
         '-lkernel_sys','-lSceUserService',deps/'libclang_rt.builtins-x86_64.a',
         *('-Wl,--wrap='+w for w in payload_wraps)],'payload-link')
    payload_review,payload_symbols=audit_reader(llvm/'llvm-nm',payload,payload_objects,sdk_evidence)
    payload_dynamic=subprocess.check_output([llvm/'llvm-readelf','--dynamic',payload],text=True)
    if 'sceSystemServiceParamGetInt' in payload_symbols or 'libSceSystemService' in payload_dynamic:
        raise RuntimeError('Language dependency escaped into the reader helper')
    (build/'payload-audit.log').write_text(payload_symbols)
    (build/'payload-review.json').write_text(json.dumps(payload_review,indent=2))
    # Audit full symbols first, then omit non-runtime symbol/string tables from every upload.
    run([llvm/'llvm-strip','--strip-all',payload],'payload-strip')
    raw_payload=payload.read_bytes()
    if len(raw_payload)>6*1024*1024:raise RuntimeError('Reader payload exceeds upload budget')
    embedded=build/'reader-embedded.c'
    embedded.write_text('const unsigned char trofy_reader_elf[]={'+','.join(map(str,raw_payload))+'};\nconst unsigned long trofy_reader_elf_size='+str(len(raw_payload))+';\n')
    for source in (ROOT/'native/reader_broker.cpp',embedded):
        obj=build/(source.name+'.o');cpp=source.suffix=='.cpp'
        run(['sh',hui/'tooling/prospero-clang18',*(['-std=c++20','-fno-exceptions','-fno-rtti'] if cpp else ['-std=c11']),
             '-O2','-Wall','-Wextra','-Werror','-c',source,'-o',obj],'compile-'+source.name)
        objects.append(obj)
    mbed=ROOT/'vendor/trofy-mbedtls'
    mbed_dir=build/'updater-mbedtls';mbed_dir.mkdir(exist_ok=True)
    mbed_stamp=common.digest(ROOT/'scripts/updater-dependencies.json')+':'+common.digest(ROOT/'native/trofy_mbedtls_config.h')
    mbed_stamp_file=mbed_dir/'stamp.txt'
    mbed_reuse=args.incremental and mbed_stamp_file.is_file() and mbed_stamp_file.read_text()==mbed_stamp
    mbed_sources=sorted((mbed/'library').glob('*.c'))
    mbed_objects=[mbed_dir/('mbedtls-'+s.name+'.o') for s in mbed_sources]
    if not (mbed_reuse and all(o.is_file() for o in mbed_objects)):
        print('Building: updater-mbedtls (',len(mbed_sources),'files)',flush=True)
        def compile_mbed(pair):
            s,o=pair
            res=subprocess.run(['sh',str(hui/'tooling/prospero-clang18'),'-std=c11','-O2','-ffunction-sections','-fdata-sections',
                '-DPROSPERO=1','-DMBEDTLS_USER_CONFIG_FILE="trofy_mbedtls_config.h"',
                '-I',str(ROOT/'native'),'-I',str(mbed/'include'),'-I',str(mbed/'library'),'-c',str(s),'-o',str(o)],
                env=env,capture_output=True,text=True)
            return s.name,res.returncode,res.stderr
        with ThreadPoolExecutor(max_workers=8) as pool:
            for name,rc,err in pool.map(compile_mbed,zip(mbed_sources,mbed_objects)):
                if rc:
                    print(err[-8000:])
                    raise RuntimeError('updater-mbedtls '+name+' failed')
        mbed_stamp_file.write_text(mbed_stamp)
    pem_lines=[];keep_pem=False
    for line in (ROOT/'vendor/trofy-updater/cacert.pem').read_text(encoding='utf-8').splitlines():
        if line=='-----BEGIN CERTIFICATE-----':keep_pem=True
        if keep_pem:pem_lines.append(line)
        if line=='-----END CERTIFICATE-----':keep_pem=False
    pem_bytes=('\n'.join(pem_lines)+'\n').encode('ascii')
    cacert_c=build/'updater-cacert.c'
    cacert_c.write_text('const unsigned char trofy_updater_ca_pem[]={'+','.join(map(str,pem_bytes))+',0};\nconst unsigned long trofy_updater_ca_pem_size='+str(len(pem_bytes)+1)+';\n')
    cacert_obj=build/'updater-cacert.c.o'
    run(['sh',hui/'tooling/prospero-clang18','-std=c11','-O2','-ffunction-sections','-fdata-sections','-c',cacert_c,'-o',cacert_obj],'updater-cacert')

    updater_objects=[]
    for source in (ROOT/'native/update_service.cpp',ROOT/'native/update_payload.cpp',ROOT/'native/update_http.c',ROOT/'native/payload_barriers.c',ROOT/'native/store_syscalls.c'):
        obj=build/('updater-'+source.name+'.o');cpp=source.suffix=='.cpp'
        cmd=['sh',hui/'tooling/prospero-clang18',*(['-std=c++20','-fno-exceptions','-fno-rtti'] if cpp else ['-std=c11']),
             '-O2','-Wall','-Wextra','-Werror','-ffunction-sections','-fdata-sections','-DPROSPERO=1','-DJSON_NOEXCEPTION=1',
             f'-DTROFY_APP_VERSION="{version}"','-I',reader,'-I',ROOT/'native']
        if source.name=='update_http.c':
            cmd.extend(['-DMBEDTLS_USER_CONFIG_FILE="trofy_mbedtls_config.h"','-I',mbed/'include'])
        cmd.extend(['-c',source,'-o',obj])
        run(cmd,'updater-'+source.name)
        updater_objects.append(obj)
    updater_payload=build/'trofy-updater.elf'
    run([sdk/'bin/prospero-clang++','-fno-exceptions','-fno-rtti','-Wl,--gc-sections',
         '-Wl,--undefined=__wrap_fork,--undefined=__wrap_execve','-o',updater_payload,*updater_objects,*mbed_objects,cacert_obj,
         objects[sources.index(reader/'sha256.c')],
         '-lkernel_sys','-lSceUserService','-lSceNet',
         deps/'libclang_rt.builtins-x86_64.a',
         *('-Wl,--wrap='+w for w in payload_wraps)],'updater-link')
    updater_review,updater_symbols=audit_updater(llvm/'llvm-nm',updater_payload,[*updater_objects,*mbed_objects,cacert_obj],sdk_evidence)
    updater_dynamic=subprocess.check_output([llvm/'llvm-readelf','--dynamic',updater_payload],text=True)
    if 'sceSystemServiceParamGetInt' in updater_symbols or 'libSceSystemService' in updater_dynamic:
        raise RuntimeError('Language dependency escaped into the updater helper')
    (build/'updater-audit.log').write_text(updater_symbols)
    (build/'updater-review.json').write_text(json.dumps(updater_review,indent=2))
    raw_updater=updater_payload.read_bytes()
    if len(raw_updater)>6*1024*1024:raise RuntimeError('Updater payload exceeds upload budget')
    updater_embedded=build/'updater-embedded.c'
    updater_embedded.write_text('const unsigned char trofy_updater_elf[]={'+','.join(map(str,raw_updater))+'};\nconst unsigned long trofy_updater_elf_size='+str(len(raw_updater))+';\n')
    for source in (ROOT/'native/update_broker.cpp',updater_embedded):
        obj=build/(source.name+'.o');cpp=source.suffix=='.cpp'
        run(['sh',hui/'tooling/prospero-clang18',*(['-std=c++20','-fno-exceptions','-fno-rtti'] if cpp else ['-std=c11']),
             '-O2','-Wall','-Wextra','-Werror','-I',ROOT/'native','-c',source,'-o',obj],'compile-'+source.name)
        objects.append(obj)
libs=sdk/'target/lib';agc=[gl/'lib/libSceAgc.so',gl/'lib/libSceAgcDriver.so']
pie=build/'trofy-pie.elf';elf=build/'eboot.elf'
wraps=['malloc','calloc','realloc','free','posix_memalign','malloc_usable_size','sceSystemServiceHideSplashScreen','sceKernelDebugOutText','open','fopen','freopen','unlink','remove','rename','mkdir','rmdir','chmod','truncate','ftruncate','getenv','system','fdopen','write','pwrite','fchmod','fchown','chown']
run([sdk/'bin/prospero-lld','-L',libs,'-T',native/'ps5-pie.ld','--eh-frame-hdr','--version-script',native/'app-symbols.map','-e','_start','-o',pie,*[f'--wrap={w}' for w in wraps],'--undefined=ps5_agc_gate2_run',*objects,'--start-group',cross/'liber-software.a',cross/'bridge/liber-bridge-quickjs.a',cross/'bridge/engine/libembedded-react.a',cross/'_deps/quickjs-build/libqjs.a',gl/'lib/libPS5OpenGL.a',*ffmpeg_libs,libs/'libunwind.a',libs/'libc++abi.a',libs/'libc++.a',deps/'libclang_rt.builtins-x86_64.a','--end-group','--as-needed',*agc,*sorted(libs.glob('*.so'))],'link')
run([tool,'link','--in',pie,'--out',elf,'--stub-dir',libs,*[flag for p in agc for flag in ('--stub',p)],'--module-sdk','0x02000009','--companion-sdk','0x08050001','--file-name','eboot.elf'],'sce-link')
package=ROOT/'dist/ps5'/config['titleId'];(package/'sce_sys').mkdir(parents=True,exist_ok=True);(package/'sce_module').mkdir(exist_ok=True)
run([tool,'self','--sign','--in',elf,'--out',package/'eboot.bin','--magic','0x1D3D154F'],'eboot-self')
shutil.copy2(runtime,package/'sce_module/libc.prx')
param=json.loads((hui/'sce_sys/param.json').read_text())
param.update(titleId=config['titleId'],conceptId=config['titleId'][4:],contentId=config['contentId'],contentVersion=config['version'])
param['localizedParameters']['en-US']['titleName']='Play Hub'
param['publisher']='flamer'
(package/'sce_sys/param.json').write_text(json.dumps(param,indent=2))
art_files=presentation_files(ROOT/'trofy/sce_sys')
# Remove omitted menu art and obsolete launch PNG from local staging only.
for obsolete in ('pic0.png','pic1.png'):
    staged=package/'sce_sys'/obsolete
    if staged.is_file():staged.unlink()
for art in art_files:shutil.copy2(art,package/'sce_sys'/art.name)
notices=package/'notices';notices.mkdir(exist_ok=True)
for name,source in {'Trofy-LICENSE':ROOT/'LICENSE','Trofy-AUTHORS':ROOT/'NOTICE','Trofy-NOTICES':ROOT/'THIRD_PARTY_NOTICES.md','PS5-React-LICENSE':framework/'LICENSE','PS5-React-ATTRIBUTION':framework/'LICENSE-ATTRIBUTION','Embedded-React-LICENSE':er/'LICENSE','Embedded-React-Engine-LICENSE':er/'engine/LICENSE','PS5-UI-LICENSE':hui/'LICENSE','QuickJS-LICENSE':deps/'quickjsSource/LICENSE','PS5-OpenGL-LICENSE':gl.parent/'LICENSE','PS5-OpenGL-NOTICES':gl.parent/'THIRD_PARTY_NOTICES.md','Inter-LICENSE':hui/'assets/fonts/Inter-LICENSE.txt','art-sources.json':ROOT/'trofy/assets/sources.json'}.items():shutil.copy2(source,notices/name)
if (gl.parent/'LICENSES').exists():shutil.copytree(gl.parent/'LICENSES',notices/'OpenGL',dirs_exist_ok=True)
shutil.copy2(reader/'JSON-LICENSE',notices/'JSON-LICENSE')
shutil.copy2(ROOT/'vendor/trofy-jxrlib/LICENSE',notices/'JXR-LICENSE')
shutil.copy2(reader/'bcdec.h',notices/'BCDEC-LICENSE-SOURCE')
shutil.copy2(reader/'README.md',notices/'SHA256-PUBLIC-DOMAIN')
shutil.copy2(ROOT/'docs/QRCODE-MIT.txt',notices/'QR-CODE-GENERATOR-LICENSE')
shutil.copy2(ROOT/'trofy/assets/Noto-CJK-OFL.txt',notices/'Noto-CJK-OFL')
shutil.copy2(ROOT/'trofy/assets/cjk-fonts.json',notices/'Noto-CJK-PROVENANCE.json')
shutil.copy2(ROOT/'vendor/trofy-mbedtls/LICENSE',notices/'MBEDTLS-LICENSE')
shutil.copy2(ffmpeg_src/'COPYING.LGPLv2.1',notices/'FFmpeg-LICENSE')
(notices/'MOZILLA-CA-LICENSE').write_text('Mozilla CA Root Certificate bundle (cacert-2026-11-05.pem) via https://curl.se/docs/caextract.html is subject to the Mozilla Public License 2.0 (MPL-2.0).\n')
for dependency in ('react','react-dom','scheduler'):
    shutil.copy2(ROOT/'node_modules'/dependency/'LICENSE',notices/(dependency.upper()+'-LICENSE'))
(notices/'SQLITE-PUBLIC-DOMAIN').write_text('SQLite 3.54.0 is public domain: https://sqlite.org/copyright.html\n')
(notices/'STB-IMAGE-LICENSE').write_text((reader/'stb_image.h').read_text().split('ALTERNATIVE A - MIT License',1)[1].split('ALTERNATIVE B',1)[0])
run([tool,'self','--inspect','--file',package/'eboot.bin'],'inspect-self')
# Verify the final signed PS5 eboot.bin contains zero AVX-512 / zmm instructions (AMD Zen 2).
def audit_eboot_zmm(eboot_path,objdump_bin):
    import struct,tempfile
    data=Path(eboot_path).read_bytes()
    if data[:4]!=b'\x4f\x15\x3d\x1d':
        raise RuntimeError('Unexpected SELF magic in '+str(eboot_path))
    num_entries=struct.unpack_from('<H',data,0x18)[0]
    entries={}
    for idx in range(num_entries):
        props,off,filesz,_memsz=struct.unpack_from('<QQQQ',data,0x20+idx*32)
        if props&0x800:entries[(props>>20)&0xfff]=(off,filesz)
    elf_off=0x20+num_entries*32
    if data[elf_off:elf_off+4]!=b'\x7fELF':
        raise RuntimeError('Embedded ELF header not found in '+str(eboot_path))
    e_phoff=struct.unpack_from('<Q',data,elf_off+32)[0]
    e_phentsize,e_phnum=struct.unpack_from('<HH',data,elf_off+54)
    exec_segs=[]
    for idx in range(e_phnum):
        p_type,p_flags,_p_offset,p_vaddr,_p_paddr,_p_filesz,_p_memsz,_p_align=struct.unpack_from('<IIQQQQQQ',data,elf_off+e_phoff+idx*e_phentsize)
        if p_type==1 and (p_flags&1):
            if idx not in entries:raise RuntimeError(f'Missing SELF segment for executable PT_LOAD[{idx}]')
            s_off,s_sz=entries[idx]
            exec_segs.append((p_vaddr,data[s_off:s_off+s_sz]))
    if not exec_segs:raise RuntimeError('No executable PT_LOAD segment found in '+str(eboot_path))
    zmm_re=re.compile(r'\bzmm\d+\b|\{k[0-7]\}|\{z\}|\{(?:rn|rd|ru|rz)-sae\}|\{sae\}|\{1to\d+\}',re.I)
    total_insns=0;zmm_hits=[]
    with tempfile.TemporaryDirectory() as tmp:
        for seg_idx,(vaddr,text_bytes) in enumerate(exec_segs):
            shstr=b'\x00.text\x00.shstrtab\x00'
            text_off=64
            shstr_off=text_off+len(text_bytes)
            pad=(-shstr_off)&7
            shoff=shstr_off+len(shstr)+pad
            ehdr=struct.pack('<16sHHIQQQIHHHHHH',b'\x7fELF\x02\x01\x01'+b'\x00'*9,2,62,1,vaddr,0,shoff,0,64,0,0,64,3,2)
            sh0=b'\x00'*64
            sh1=struct.pack('<IIQQQQIIQQ',1,1,6,vaddr,text_off,len(text_bytes),0,0,16,0)
            sh2=struct.pack('<IIQQQQIIQQ',7,3,0,0,shstr_off,len(shstr),0,0,1,0)
            elf_obj=Path(tmp)/f'seg-{seg_idx}.elf'
            elf_obj.write_bytes(ehdr+text_bytes+shstr+b'\x00'*pad+sh0+sh1+sh2)
            proc=subprocess.Popen([str(objdump_bin),'-d','--triple=x86_64','--x86-asm-syntax=intel',str(elf_obj)],stdout=subprocess.PIPE,stderr=subprocess.PIPE,text=True)
            for line in proc.stdout:
                parts=line.split('\t')
                if len(parts)<3:continue
                total_insns+=1
                if zmm_re.search(parts[2]):zmm_hits.append(line.strip())
            err=proc.stderr.read()
            if proc.wait()!=0:raise RuntimeError(f'llvm-objdump failed on {eboot_path}: {err[-2000:]}')
    if total_insns<1000:raise RuntimeError(f'Unexpectedly small disassembly for {eboot_path}: insns={total_insns}')
    print(f'PS5 eboot.bin ISA audit: insns={total_insns} zmm_count={len(zmm_hits)}',flush=True)
    (build/'zmm-audit.log').write_text(f'insns={total_insns}\nzmm_count={len(zmm_hits)}\n'+'\n'.join(zmm_hits[:20])+('\n' if zmm_hits else ''))
    if zmm_hits:
        for hit in zmm_hits[:20]:print('  FORBIDDEN AVX-512:',hit,flush=True)
        raise RuntimeError(f'Forbidden AVX-512/zmm instruction(s) found in eboot.bin: zmm_count={len(zmm_hits)}')
audit_eboot_zmm(package/'eboot.bin',llvm/'llvm-objdump')
# Audit named imports before SCE conversion replaces them with opaque NIDs.
run([llvm/'llvm-readelf','--dyn-syms',pie],'import-audit')
audit=(build/'import-audit.log').read_text()
language_imports=[line for line in audit.splitlines() if ' UND ' in line and line.endswith('sceSystemServiceParamGetInt')]
if len(language_imports)!=1 or ' WEAK ' in language_imports[0]:
    raise RuntimeError('System language must use a resolved native app import, not an unresolved weak symbol')
for forbidden in ('sceKernelOpen','sceKernelUnlink','sceKernelRename','sceAppInstUtil','sceNetBind','sceNetListen','sceKernelMprotect','ptrace','arc4random_buf'):
    if forbidden in audit:raise RuntimeError('Unexpected native capability: '+forbidden)
for line in audit.splitlines():
    if ' UND ' in line and re.search(r'\b(fopen|freopen|unlink|remove|rename|mkdir|rmdir|chmod|fchmod|fchown|chown|truncate|ftruncate|system|fdopen|pwrite|write|openat|mkdirat|fstatat|renameat|unlinkat)\s*$',line):
        raise RuntimeError('Unexpected unguarded file import: '+line)
# __real_write exists only in the reviewed, descriptor-confined owned store.
for source in sources:
    if source.is_relative_to(ROOT/'native') and source.is_file() and source.suffix in ('.cpp','.c') and source.name!='persistent_store.cpp' and '__real_write' in source.read_text():
        raise RuntimeError('Owned-store write bypass escaped its reviewed module: '+str(source))
if source_inventory()!=source_inputs:
    raise RuntimeError('Trofy sources changed during compilation; rebuild from a stable source snapshot')
receipt={'app':'Play Hub','author':'flamer','version':version,'hardware_tested':False,'initial_test_reference_firmware':'13.60','hardware_validated_firmwares':[],'firmware_policy':'capability-and-format-based; no exact-version gate','loader_target':'ShadowMountPlus + kstuff Lite','native_capabilities':['current-user-name','graphics','controller','app-exit','bounded-read-only-local-data'],'managed_heap_limit_MiB':320,'managed_heap_fallbacks_MiB':[256,224,192],'quickjs_limit_MiB':24,'statistics_collector':'bounded startup index + on-demand foreground metadata; hardware untested','network':False,'files':{str(p.relative_to(package)):common.digest(p) for p in sorted(package.rglob('*')) if p.is_file()},'app_sources':source_inputs,'dependencies':common.LOCK,'reader_dependencies':reader_lock}
receipt['original_images']={'strategy':'native-resolution on demand; 640x360 Gallery; single native photo','arena_MiB':320,'arena_fallbacks_MiB':[256,224,192],'gallery_MiB':64,'photo_MiB':48,'icons_MiB':40,'covers_MiB':80,'transport_budget_MiB':96,'asset_slots':253,'scaled_for_arena':True,'peek_cached_sources':True,'bounded_cover_prefetch':True,'small_image_batch':16,'metadata_cache_MiB_estimate':2,'decoder_quota_MiB':80,'video_playback':'native FFmpeg 7.1.1 VP9/VP8/H.264/HEVC (8/10/12-bit SDR & BT.2020 PQ/HLG HDR) + Opus/AAC/Vorbis + swresample/swscale (TFV1 read-only stream + libSceAudioOut)'+(' [x86asm/nasm]' if nasm_bin else ' [portable-c]'),'input_limits':{'source_MiB':16,'pixels':8388608},'dependencies':json.loads((ROOT/'scripts/image-dependencies.json').read_text())}
receipt['local_reader']={'enabled':True,'destination':'127.0.0.1:9021','uses_existing_loader':True,'one_shot':True,'sdk_process_permissions_changed':True,'trofy_app_permissions_changed':False,'payload_sha256':common.digest(payload),'payload_bytes':len(raw_payload),'main_expiry_seconds':5,'capture_expiry_seconds':13,'sdk_review':payload_review} if args.local_reader else {'enabled':False,'reason':'Not requested for this build'}
receipt['updater']={'enabled':args.local_reader,'on_demand_only':True,'https_only':True,'tls_stack':'mbedtls-3.6.4+mozilla-cacert','payload_sha256':common.digest(updater_payload),'payload_bytes':len(raw_updater),'dependencies':updater_lock['mbedtls']['version'],'cacert_version':updater_lock['cacert']['version'],'sdk_review':updater_review} if args.local_reader else {'enabled':False,'reason':'Not requested for this build'}
receipt['web']={'enabled_in_build':args.local_reader,'browser_diagnostics_default':args.web_diagnostics,'port':9111,'automatic':True,'persisted_per_profile':True,'catalog':'last saved foreground snapshot','read_only':True,'hardware_tested':False}
receipt['web'].update(protocol_revision=8,session_idle_seconds=7200,catalog_cache='own-index revision + ETag',image_cache_MiB=16,image_cache_entries=128,image_workers=2,image_worker_stack_KiB=1024,photo_download='direct authenticated attachment in original format',browser_catalog_refresh='on page load',browser_request_timeout_seconds=10,player_wait_timeout_seconds=15,browser_diagnostic_event_limit=200)
receipt['network']=args.local_reader
receipt['owned_store']={'enabled':args.local_reader,'mode':'descriptor-confined-one-shot-helper' if args.local_reader else 'session-only','root':'/data/playhub','profile_quota_MiB':256,'cover_quota_MiB':248,'index_limit_MiB':4,'preferences_limit_bytes':4096,'preference_debounce_ms':350,'bounded_transport_retries':2,'sdk_error_adapter':'carry-to-errno; payload owned-store only','native_title_filesystem':False,'fallback':'session RAM','sources_read_only':True,'permission_changes':False}
receipt['hidden_games']={'button':'square','restore':'settings','preferences_only':True,'limit':200,'source_deletion':False}
receipt['ui_feedback']={'sounds':5,'haptics':5,'max_weak_motor':0.10,'strong_motor':0,'optional_cover_light':True,'hardware_tested':False}
receipt['fatal_diagnostics']={'assertion_details':True,'fields':['file','line','function','condition','caller'],'notification':'optional weak export; checked before call','writes_files':False,'assertions_disabled':False}
receipt['native_json']=native_json_receipt
(package.parent/f'PlayHub-{version}.receipt.json').write_text(json.dumps(receipt,indent=2))
with zipfile.ZipFile(package.parent/f'PlayHub-{version}-folder.zip','w',zipfile.ZIP_DEFLATED) as archive:
    for p in package.rglob('*'):
        if p.is_file():archive.write(p,p.relative_to(package.parent))
build_image(package,package.parent/f"PlayHub-{config['titleId']}-{version}.exfat")
print('Play Hub native package ready:',package.parent,flush=True)
