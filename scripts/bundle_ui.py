"""Build the TV JavaScript for the local QuickJS tests with the pinned framework."""
from pathlib import Path
import os
import shutil
import subprocess


def prepare_bundler(framework, node_tools, js_only=False):
    js = framework / '.deps/embeddedReact/bridges/quickjs/js'
    shutil.copytree(js/'assets',node_tools/'assets',dirs_exist_ok=True)
    shutil.copytree(js/'src',node_tools/'src',dirs_exist_ok=True)
    shutil.copytree(framework/'tools/tailwind',node_tools/'tailwind',dirs_exist_ok=True)
    shutil.copy2(framework/'tools/wav.mjs',node_tools/'wav.mjs')
    bundler=(framework/'tools/bundle.mjs').read_text()
    bundler=bundler.replace("createRequire(resolve(here, 'package.json'))","createRequire(resolve(process.env.TROFY_NODE_TOOLS, 'package.json'))")
    bundler=bundler.replace("resolve(here, 'assets/","resolve(process.env.TROFY_NODE_TOOLS, 'assets/")
    bundler=bundler.replace("const nodeModules = resolve(here, 'node_modules');","const nodeModules = resolve(process.env.TROFY_NODE_TOOLS, 'node_modules');")
    bundler=bundler.replace("resolve(dirname(fileURLToPath(import.meta.url)), '../runtime/js/index.js')","resolve(process.env.TROFY_FRAMEWORK, 'runtime/js/index.js')")
    bundler=bundler.replace("legalComments: 'none',","legalComments: 'none', minify: true,")
    if js_only:
        # The PC harness supplies its own image/font fixtures. Stop after esbuild,
        # before the separate C asset compiler used only by the console.
        bundler, marker, _ = bundler.partition('// --- Bake imported assets')
        if not marker:
            raise RuntimeError('Review the updated framework bundler')
    (node_tools/'bundle.mjs').write_text(bundler)


def main():
    root = Path(__file__).resolve().parents[1]
    framework = root / 'vendor/ps5-react'
    engine = framework / '.deps/embeddedReact'
    output = root / 'output/native-build'
    generated = output / 'generated'
    tools = output / 'linux-tools'
    generated.mkdir(parents=True, exist_ok=True)
    tools.mkdir(exist_ok=True)
    for name in ('package.json', 'package-lock.json'):
        shutil.copy2(engine / 'bridges/quickjs/js' / name, tools / name)
    if not (tools / 'node_modules/esbuild').is_dir():
        subprocess.run(['npm', 'ci', '--prefix', tools, '--omit=dev', '--no-audit', '--no-fund'], check=True)
    prepare_bundler(framework, tools, js_only=True)
    subprocess.run(['node', tools / 'bundle.mjs', engine, root / 'trofy', generated], check=True,
                   env=dict(os.environ, TROFY_NODE_TOOLS=str(tools), TROFY_FRAMEWORK=str(framework)))


if __name__ == '__main__':
    main()
