"""Real helper IPC and file barriers, exclusively on synthetic PC fixtures."""
import hashlib,json,struct,sys,tempfile,shutil
from pathlib import Path
from check_reader_payload import run,png_fixture

def frame(magic,amount,profile=1):return struct.pack('<4sIQII',magic,profile,12345,amount,0)
def startup(binary,root):
    reply,code=run(binary,root,frame(b'TFQ2',2000))
    assert code==0 and reply[:4]==b'TFR2'
    return json.loads(reply[24:])
def preferences(binary,root,body,profile=1):
    try:reply,code=run(binary,root,frame(b'TFS4',len(body),profile),body)
    except ConnectionResetError:return None
    return json.loads(reply[24:]) if code==0 else None
def source_hashes(root):
    return {str(p.relative_to(root)):hashlib.sha256(p.read_bytes()).hexdigest() for p in root.rglob('*') if p.is_file() and 'own-data' not in p.relative_to(root).parts}

def main(binary):
 with tempfile.TemporaryDirectory(prefix='trofy-owned-helper-') as folder:
    root=Path(folder);(root/'own-data').mkdir()
    meta=root/'appmeta/PPSA00001';meta.mkdir(parents=True)
    (meta/'param.json').write_text(json.dumps({'titleId':'PPSA00001','localizedParameters':{'en-US':{'titleName':'Owned Fixture'}}}))
    (meta/'icon0.png').write_bytes(png_fixture())
    (meta/'pic0.png').write_bytes(png_fixture())
    before=source_hashes(root)
    legacy=root/'own-data/trofy';legacy.mkdir()
    (legacy/'custom_games.json').write_text('{"schemaVersion":1,"games":[]}')
    (legacy/'owner').write_text('TROFY-OWNED-STORE-1\n')
    legacy_prof=legacy/'00000001';legacy_prof.mkdir()
    (legacy_prof/'preferences.json').write_text('{"theme":"blue","sound":3}')
    with (legacy_prof/'cover-PPSA00009.argb').open('wb') as f: f.truncate(8*1024*1024)
    first=startup(binary,root)
    assert first['_store']=={'disk':True,'preferences':'{"theme":"blue","sound":3}'}
    own=root/'own-data/playhub';profile=own/'00000001'
    assert (own/'owner').read_text()=='TROFY-OWNED-STORE-1\n'
    assert (own/'.migrated_from_trofy').exists()
    assert (own/'custom_games.json').read_text()=='{"schemaVersion":1,"games":[]}'
    assert (legacy/'custom_games.json').read_text()=='{"schemaVersion":1,"games":[]}'
    assert (legacy_prof/'cover-PPSA00009.argb').stat().st_size==8*1024*1024
    assert not (profile/'cover-PPSA00009.argb').exists(),'Bulky .argb cache must be skipped during migration'
    assert (profile/'preferences.json').read_text()=='{"theme":"blue","sound":3}'
    assert (profile/'index.json').exists()
    body=b'{"theme":"night","sound":3}'
    assert preferences(binary,root,body)=={'stored':True}
    assert startup(binary,root)['_store']['preferences']==body.decode()
    assert preferences(binary,root,b'[]')=={'stored':False}
    assert preferences(binary,root,body,2) is None and not (own/'00000002').exists()
    assert preferences(binary,root,b'x'*4097) is None
    # Cache original pixels through the same wrapped entry point as the package.
    def art(kind, user=1, title=b'PPSA00001'):
        wire=struct.pack('<I160s',kind,title)
        batch=struct.pack('<IIII',1,2000,1024,0)+wire
        reply,code=run(binary,root,frame(b'TFA3',len(batch),user),batch)
        assert code==0
        return struct.unpack('<IIII',reply[24:40])[0],reply[40:]
    cover, background=art(1),art(2)
    assert cover[0]==background[0]==0
    assert (profile/'cover-PPSA00001.argb').exists()
    assert (profile/'background-PPSA00001.argb').exists()
    # Reads still work with the quota full; new art is returned but not persisted.
    filler=profile/'quota-fixture'
    with filler.open('wb') as out: out.truncate(256*1024*1024)
    other=root/'appmeta/PPSA00002';other.mkdir()
    (other/'pic0.png').write_bytes(png_fixture())
    assert art(2,title=b'PPSA00002')[0]==0
    assert not (profile/'background-PPSA00002.argb').exists()
    shutil.rmtree(other);filler.unlink()
    assert before==source_hashes(root),'Helper altered a source fixture'
    shutil.rmtree(meta) # Simulate uninstall on PC; the helper never does this.
    refreshed=startup(binary,root)
    game=next(g for g in refreshed['games'] if g['id']=='PPSA00001')
    assert game['title']=='Owned Fixture'
    assert art(1)==cover,'Cached cover lost after uninstall'
    assert art(2)==background,'Cached background lost after uninstall'
    # Corrupt artwork is rejected independently of the valid cover.
    (profile/'background-PPSA00001.argb').write_bytes(b'invalid')
    assert art(2)[0]!=0 and art(1)==cover
    # Refuse symlinks and hardlinks rather than modify targets outside own root.
    sentinel=root/'sentinel';sentinel.write_bytes(b'unchanged')
    prefs=profile/'preferences.json';prefs.unlink();prefs.symlink_to(sentinel)
    assert preferences(binary,root,body)=={'stored':False} and sentinel.read_bytes()==b'unchanged'
    prefs.unlink();prefs.hardlink_to(sentinel)
    assert preferences(binary,root,body)=={'stored':False} and sentinel.read_bytes()==b'unchanged'
    # Invalid owner cannot be adopted or repaired by the helper.
    (own/'owner').write_text('not Trofy')
    observed=startup(binary,root)
    assert not observed['_store']['disk'] and (own/'owner').read_text()=='not Trofy'
 print('PASS: helper creates only own root, saves preferences/index/cover/background, preserves uninstall history, refuses links and invalid owner; source hashes unchanged')
if __name__=='__main__':main(sys.argv[1])
