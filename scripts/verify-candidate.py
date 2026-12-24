"""Match build inputs/package bytes; validate exFAT without installing it."""
from pathlib import Path
import hashlib,json,subprocess
root=Path(__file__).resolve().parents[1]
version=json.loads((root/'package.json').read_text())['version']
config=json.loads((root/'trofy/app.json').read_text(encoding='utf-8-sig'))
if '.'.join(str(int(part)) for part in config['version'].split('.'))!=version:
    raise RuntimeError('package.json and console app version differ')
receipt=json.loads((root/f'dist/ps5/PlayHub-{version}.receipt.json').read_text())
digest=lambda p:hashlib.sha256(p.read_bytes()).hexdigest()
for name,sha in receipt['app_sources'].items():
    if digest(root/name)!=sha:raise RuntimeError('Source changed: '+name)
package=root/'dist/ps5'/config['titleId']
for name,sha in receipt['files'].items():
    if digest(package/name)!=sha:raise RuntimeError('Package mismatch: '+name)
image=root/f"dist/ps5/PlayHub-{config['titleId']}-{version}.exfat"
subprocess.run(['fsck.exfat','-n',str(image)],check=True)
(image.parent/'SHA256SUMS').write_text(digest(image)+'  '+image.name+'\n')
(root/'output/candidate-verification.json').write_text(json.dumps({'version':version,'sha256':digest(image),'hardware_tested':False,'sources_match':True,'package_files_match':True,'exfat_fsck':True},indent=2)+'\n')
print('Candidate verified locally; physical validation is still required')
