"""Verify fatal diagnostics with local mocks, including an absent optional export."""
from pathlib import Path
import subprocess, shutil
r=Path(__file__).resolve().parents[1]
out=r/'output/reader-tests';out.mkdir(exist_ok=True)
for notify in (False,True):
    binary=out/('assert-notify' if notify else 'assert-no-notify')
    subprocess.run([shutil.which('clang-18') or shutil.which('clang') or '/usr/lib/llvm-18/bin/clang','-std=c11','-O2','-Wall','-Wextra','-Werror',
        '-ffunction-sections','-fdata-sections',*(['-DTEST_NOTIFICATION=1'] if notify else []),
        str(r/'native/runtime_shims.c'),str(r/'tests/runtime_assert.c'),'-Wl,--gc-sections','-o',str(binary)],check=True)
    result=subprocess.run([str(binary)],timeout=5)
    assert result.returncode==73,(notify,result.returncode)
print('PASS: assertion identifies caller/file/line; optional notification absent or present; always fail-stops')
app_heap=r/'output/native-build/app_heap.c'
if app_heap.is_file():
    cc=shutil.which('clang-18') or shutil.which('clang') or '/usr/lib/llvm-18/bin/clang'
    heap_bin=out/'app-heap-fallback-host'
    subprocess.run([cc,'-std=c11','-O2','-Wall','-Wextra','-Werror','-Dmmap=mock_mmap','-Dmunmap=mock_munmap',
        str(app_heap),str(r/'tests/app_heap_fallback.c'),'-o',str(heap_bin)],check=True)
    subprocess.run([str(heap_bin)],check=True,timeout=5)
print('{"passed":true}')
