"""Run the real Trofy JS bundle in the native lite runtime on the PC only.

Uses pinned local sources, disconnected CMake, 24 MiB JS and PS5 scene caps.
No device discovery, sockets, console paths or payload execution.
"""
from pathlib import Path
import argparse, json, re, subprocess

ROOT = Path(__file__).resolve().parents[1]
parser = argparse.ArgumentParser()
parser.add_argument('--bundle', type=Path, required=True)
args = parser.parse_args()
bundle = args.bundle.resolve()
assert bundle.is_relative_to(ROOT) and bundle.is_file()
framework = ROOT / 'vendor/ps5-react'
engine = framework / '.deps/embeddedReact'
out = ROOT / 'output/runtime-check'
out.mkdir(parents=True, exist_ok=True)
flags = dict(re.findall(r'^(ERUI_\w+):[^=]+=([^\n\r]+)', (ROOT / 'output/native-build/renderer/CMakeCache.txt').read_text(), re.M))
commands = [
    ['cmake', '-S', str(engine / 'bridges/quickjs'), '-B', str(out), '-DCMAKE_BUILD_TYPE=Release',
     '-DFETCHCONTENT_FULLY_DISCONNECTED=ON', '-DFETCHCONTENT_SOURCE_DIR_QUICKJS=' + str(framework / '.deps/quickjsSource'), '-DBUILD_TESTING=OFF',
     '-DCMAKE_C_FLAGS=-DERUI_MAX_ANIMATIONS=256 -DER_BRIDGE_MAX_HANDLES=2048 -DER_BRIDGE_MAX_ANIM_COMPLETIONS=256',
     *['-D' + key + '=' + value for key, value in flags.items()]],
    ['cmake', '--build', str(out), '--target', 'er-bridge-quickjs', '-j', '4'],
    ['cc', '-std=c11', '-O2', str(ROOT / 'tests/ui-runtime-host.c'), str(engine / 'backends/software/renderer_backend.c'), '-I' + str(engine / 'backends/software'), '-I' + str(engine / 'bridges/quickjs'), '-I' + str(engine / 'engine/include'), '-I' + str(framework / '.deps/quickjsSource'),
     str(out / 'liber-bridge-quickjs.a'), str(out / 'engine/libembedded-react.a'), str(out / '_deps/quickjs-build/libqjs.a'), '-lm', '-pthread', '-o', str(out / 'trofy-ui-runtime')]
]
for i, command in enumerate(commands):
    with (out / f'host-build-{i}.log').open('w') as log:
        run = subprocess.run(command, stdout=log, stderr=subprocess.STDOUT)
    if run.returncode:
        print((out / f'host-build-{i}.log').read_text()[-5000:])
        raise SystemExit(run.returncode)
    print('Native PC UI harness build step', i + 1, 'passed', flush=True)
prefix = (ROOT / 'tests/ui-runtime-fixtures.js').read_text(encoding='utf-8')
footer = (ROOT / 'tests/ui-runtime-assertions.js').read_text(encoding='utf-8')
source = bundle.read_text(encoding='utf-8')
reports = []
for scenario in ('media', 'slow-media', 'media-error', 'startup-timeout', 'catalog500', 'render-error', 'settings', 'web-settings', 'update-ui', 'hero-cache', 'carousel', 'session-store', 'persistent-settings', 'hide-game', 'warm-cache', 'navigation', 'feedback', 'gallery', 'gallery-atomic', 'gallery-large', 'gallery-filtered', 'gallery-astrobot', 'trophy-controls', 'search-keyboard', 'nav-sound', 'photo-controls', 'image-reuse', 'startup-visuals', 'startup-art-timeout', 'photo-shortcut', 'photo-memory', 'photo-pending', 'gallery-empty', 'memory-diagnostics', 'locale-en', 'locale-es', 'locale-fr', 'locale-missing', 'trophy-detail', 'gallery-window', 'gallery-polish', 'layouts-0', 'layouts-1', 'layouts-34', 'layouts-500'):
    test = out / ('case-' + scenario + '.js')
    test.write_text('globalThis.__case=' + json.dumps(scenario) + ';\n' + prefix + '\n' + source + '\n' + footer, encoding='utf-8')
    run = subprocess.run([str(out / 'trofy-ui-runtime'), str(test)], capture_output=True, text=True, timeout=120)
    (out / ('case-' + scenario + '.log')).write_text(run.stdout + run.stderr, encoding='utf-8')
    print(run.stdout[-1500:], flush=True)
    if run.returncode:
        print(run.stderr[-4000:])
        raise SystemExit(run.returncode)
    peak = int(re.search(r'ARENA_PEAK=(\d+)', run.stdout).group(1))
    if not 0 < peak < 24 * 1024 * 1024:
        raise RuntimeError(f'{scenario} exceeded QuickJS memory budget')
    reports.append({'scenario': scenario, 'passed': True, 'arena_peak_bytes': peak})
    # Logs retain the result; do not keep 28 duplicate bundles on the PC/CI.
    test.unlink()
(out / 'results.json').write_text(json.dumps({'bundle': str(bundle.relative_to(ROOT)), 'native_lite_profile': True, 'software_compositor': True, 'PS5_GPU_tested': False, 'JS_heap_MiB': 24, 'scenarios': reports}, indent=2) + '\n')
print('{"passed":true}')
