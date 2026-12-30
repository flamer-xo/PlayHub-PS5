"""Real helper IPC and file barriers, exclusively on synthetic PC fixtures."""
import errno,zlib,hashlib,json,struct,sys,tempfile,shutil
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
    reply,code=run(binary,root,frame(b'TFQ3',2000))
    assert code==0 and reply[:4]==b'TFC3'
    end=24+struct.unpack_from('<I',reply,16)[0]
    cached=json.loads(reply[24:end])
    assert cached['games'][0]['id']=='PPSA00001' and cached['_store']==first['_store']
    assert reply[end:end+4]==b'TFR2' and json.loads(reply[end+24:])['games']
    own=root/'own-data/playhub';profile=own/'00000001'
    avatars=own/'profile_avatars'
    avatars.mkdir(exist_ok=True)
    (avatars/'00000001.png').write_bytes(png_fixture())
    reply,code=run(binary,root,frame(b'TFQ3',2000))
    assert code==0 and reply[:4]==b'TFC3'
    offset=24+struct.unpack_from('<I',reply,16)[0]
    assert reply[offset:offset+4]==b'TFI3'
    assert struct.unpack_from('<IIII',reply,offset+24)==(0,1,1,0)
    assert reply[offset+44:offset+48]==b'TFR2'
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
        info=struct.unpack('<IIII',reply[24:40])
        assert len(reply)==40+info[1]*info[2]*4
        return info[0],reply[40:]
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

    # --- Regression suite: full crisp art + thumb_cache/v2 purge + CUST* Gallery parity ---
    (own/'owner').write_text('TROFY-OWNED-STORE-1\n')
    legacy_v1=own/'thumb_cache';legacy_v1.mkdir(parents=True,exist_ok=True)
    stale_v1_file=legacy_v1/'deadbeefdeadbeefdeadbeefdeadbeef.tftc'
    stale_v1_file.write_bytes(b'TFTC\x01\x00\x00\x00' + b'\x00'*64)
    assert stale_v1_file.exists()
    startup(binary,root)
    assert not stale_v1_file.exists(), 'Legacy v1 thumb_cache file must be purged on startup'

    # Custom covers/banners must decode at their full original dimensions (never 512x512 / 1280x720).
    def solid_png(w,h,r=40,g=120,b=200):
        return png_fixture(w,h,body=(b'\0'+bytes([r,g,b,255])*w)*h)
    cc_dir=own/'custom_covers';cc_dir.mkdir(exist_ok=True)
    (cc_dir/'hzd_cover.png').write_bytes(solid_png(800,1000,20,100,210))
    (cc_dir/'hzd_bg.png').write_bytes(solid_png(1600,900,10,40,90))
    (own/'custom_games.json').write_text(json.dumps({
        'schemaVersion':1,
        'games':[
            {
                'id':'CUST00016',
                'title':'Horizon Zero Dawn\u2122',
                'platform':'PS5',
                'minutes':120,
                'coverFile':'hzd_cover.png',
                'backgroundFile':'hzd_bg.png',
                'linkedCaptureTitleId':'PPSA13427',
            },
            {
                'id':'CUST00017',
                'title':'Horizon Alias',
                'platform':'PS5',
                'minutes':30,
                'linkedTitleId':'PPSA13427',
            },
        ],
    }))
    (own/'preferences.json').write_text(json.dumps({'includeAllProfiles':True}))

    def art_info(kind,title):
        wire=struct.pack('<I244s' if len(title.encode())>=160 else '<I160s',kind,title.encode())
        batch=struct.pack('<IIII',1,3500,64*1024*1024,0)+wire
        reply,code=run(binary,root,frame(b'TFA3',len(batch)),batch)
        assert code==0
        info=struct.unpack('<IIII',reply[24:40])
        assert len(reply)==40+info[1]*info[2]*4
        return info

    st_cov,cov_w,cov_h,_=art_info(1,'CUST00016')
    assert (st_cov,cov_w,cov_h)==(0,800,1000), f'Cover was downscaled: {(st_cov,cov_w,cov_h)}'
    st_bg,bg_w,bg_h,_=art_info(2,'CUST00016')
    assert (st_bg,bg_w,bg_h)==(0,1600,900), f'Hero banner was downscaled: {(st_bg,bg_w,bg_h)}'
    v2_dir=own/'thumb_cache'/'v2'
    assert v2_dir.is_dir() and any(v2_dir.glob('*.tftc')), 'v2 thumb cache should be populated'

    # Actual TFV1 handler and file barriers, with pipelined seeks and a clean stop.
    # Sparse data keeps the fixture small while exercising offsets beyond 4 GiB.
    for ext in ("webm","mp4"):
        key=f"video/_QkVidEdt/Test Game/Clip 01.{ext}"
        clip=root/"av_contents"/key
        clip.parent.mkdir(parents=True,exist_ok=True)
        offset=(1<<32)+17
        with clip.open("wb") as media:
            media.write(b"head")
            media.seek(offset)
            media.write(b"tail")
        request=struct.pack("<I248s",0,key.encode())
        commands=b"".join(struct.pack("<QII",pos,4,op) for pos,op in [(offset,1),(0,1),(0,0)])
        reply,code=run(binary,root,frame(b"TFV1",len(request)),request+commands)
        chunk=struct.pack("<QII",offset+4,0,4)
        assert code==0 and reply==struct.pack("<QII",offset+4,0,0)+chunk+b"tail"+chunk+b"head"
        clip.unlink()
    # Build 17 captures for CUST00016: 10 profile-2 photos + 5 profile-2 videos + 2 custom_gallery photos.
    av_photo=root/'av_contents/photo/NPXS40087/PPSA13427/001';av_photo.mkdir(parents=True)
    av_video=root/'av_contents/video/NPXS40087/PPSA13427/001';av_video.mkdir(parents=True)
    full_1080p=solid_png(1920,1080,180,90,40)
    tiny_thumb=solid_png(16,9,10,10,10)
    first_photo_key=None
    for i in range(10):
        base=f'20261201_1000{i:02d}_00000000'
        dat=bytearray(1024);struct.pack_into('<II',dat,0,0x13590001,2) # Owned by profile 2, NOT active profile 1
        (av_photo/(base+'.dat')).write_bytes(dat)
        (av_photo/(base+'.meta')).write_text(json.dumps({'appVerTitleId':'PPSA13427','segmentInfo':{'start':1796119200000+i*1000,'end':1796119200000+i*1000}}))
        (av_photo/(base+'.png')).write_bytes(full_1080p if i==0 else solid_png(3840,2160,20,60,120) if i==1 else solid_png(64,36,20,60,120))
        rel=f'photo/NPXS40087/PPSA13427/001/{base}.png'
        if first_photo_key is None:
            first_photo_key=rel
            tpath=root/'av_contents/thumbnails'/(rel+'.png')
            tpath.parent.mkdir(parents=True,exist_ok=True)
            tpath.write_bytes(tiny_thumb)
    for i in range(5):
        base=f'20261201_1100{i:02d}_00000000'
        dat=bytearray(1024);struct.pack_into('<II',dat,0,0x13590001,2) # Owned by profile 2
        (av_video/(base+'.dat')).write_bytes(dat)
        (av_video/(base+'.meta')).write_text(json.dumps({'appVerTitleId':'PPSA13427','segmentInfo':{'start':1796122800000+i*1000,'end':1796122810000+i*1000}}))
        (av_video/(base+'.mp4')).write_bytes(b'\x00\x00\x00\x18ftypmp42')
    clip_key=f'video/NPXS40087/PPSA13427/001/{base}.mp4'
    preview=root/'av_contents/thumbnails'/(clip_key+'.png')
    preview.parent.mkdir(parents=True,exist_ok=True)
    preview.write_bytes(full_1080p)
    assert art_info(5,clip_key)[:3]==(0,1920,1080)
    assert art_info(4,clip_key)[:3]==(0,1280,720)
    cg_dir=own/'custom_gallery/CUST00016';cg_dir.mkdir(parents=True)
    for i in range(2):
        (cg_dir/f'extra_{i}.png').write_bytes(solid_png(128,72,90,180,90))

    av_hashes_before={str(p.relative_to(root)):hashlib.sha256(p.read_bytes()).hexdigest() for p in (root/'av_contents').rglob('*') if p.is_file()}

    # mediaThumb for photo MUST decode from 1920x1080 full-res -> crisp 1280x720 (never tiny 16x9 Sony thumb).
    st_mt,mt_w,mt_h,_=art_info(4,first_photo_key)
    assert (st_mt,mt_w,mt_h)==(0,1280,720), f'mediaThumb used low-res Sony thumbnail: {(st_mt,mt_w,mt_h)}'
    cached=[p.read_bytes() for p in v2_dir.glob('*.tftc')]
    assert any(data[20:24]==struct.pack('<I',94) and data[24:26]==b'\xff\xd8' and data[-2:]==b'\xff\xd9' for data in cached)
    assert art_info(4,first_photo_key)[:3]==(0,1280,720)
    # Lightbox photo MUST return untouched 1920x1080 original.
    assert art_info(5,first_photo_key.replace('100000_', '100001_'))[:3]==(0,3840,2160)
    st_ph,ph_w,ph_h,_=art_info(5,first_photo_key)
    assert (st_ph,ph_w,ph_h)==(0,1920,1080), f'Lightbox photo was not full-res: {(st_ph,ph_w,ph_h)}'

    # media-index with includeAllProfiles: true -> ALL 17 captures for CUST00016, ALL 15 linked captures for CUST00017.
    q_idx=struct.pack('<II10s102s',2400,4,b'ALLGAMES0',b'')
    r_idx,c_idx=run(binary,root,frame(b'TFD3',len(q_idx)),q_idx)
    assert c_idx==0
    idx_json=json.loads(r_idx[24:])
    assert idx_json['indexed'] is True and idx_json['partial'] is False and idx_json['allProfiles'] is True
    c16=idx_json['mediaIndex']['CUST00016']
    assert (c16['total'],c16['photos'],c16['videos'],len(c16['memories']),c16['mediaMore'])==(17,12,5,17,False), f'CUST00016 mismatch: {c16}'
    assert all(m['durationMs']==10000 for m in c16['memories'] if m['kind']=='video')
    c17=idx_json['mediaIndex']['CUST00017']
    assert (c17['total'],c17['photos'],c17['videos'],len(c17['memories']))==(15,10,5,15), f'CUST00017 linkedTitleId mismatch: {c17}'

    # Direct page.kind="media" for CUST00016 matches media-index 1-to-1.
    q_med=struct.pack('<II10s102s',2400,2,b'CUST00016',b'')
    r_med,c_med=run(binary,root,frame(b'TFD3',len(q_med)),q_med)
    assert c_med==0
    med_json=json.loads(r_med[24:])
    m_photos=sum(1 for m in med_json['memories'] if m['kind']!='video')
    m_videos=sum(1 for m in med_json['memories'] if m['kind']=='video')
    assert (len(med_json['memories']),m_photos,m_videos)==(17,12,5), f'Direct CUST00016 media mismatch: {len(med_json["memories"])}, {m_photos}, {m_videos}'
    assert {m['id'] for m in med_json['memories']}=={m['id'] for m in c16['memories']}

    # When includeAllProfiles is false, profile-2 captures are excluded; only the 2 custom_gallery photos remain.
    (own/'preferences.json').write_text(json.dumps({'includeAllProfiles':False}))
    r_idx2,c_idx2=run(binary,root,frame(b'TFD3',len(q_idx)),q_idx)
    assert c_idx2==0
    idx_json2=json.loads(r_idx2[24:])
    assert idx_json2['allProfiles'] is False
    c16_single=idx_json2['mediaIndex']['CUST00016']
    assert (c16_single['total'],c16_single['photos'],c16_single['videos'])==(2,2,0), f'Single-profile filter failed: {c16_single}'

    av_hashes_after={str(p.relative_to(root)):hashlib.sha256(p.read_bytes()).hexdigest() for p in (root/'av_contents').rglob('*') if p.is_file()}
    assert av_hashes_before==av_hashes_after, 'av_contents must stay strictly read-only'
    # The catalog counts UTF-8 bytes, including the relative directory.
    prefix="photo/_QkVidEdt/"+"a"*105+"/ASTRO BOT (PS5), L'été: 空 - 01.02_"
    key=prefix+'b'*(240-len(prefix.encode())-4)+'.png'
    assert len(key.encode())==240
    path=root/'av_contents'/key
    path.parent.mkdir(parents=True,exist_ok=True)
    jpg=key[:-3]+'jpg'
    # Use a real JPEG encoded by the helper, with the same long filename.
    jpeg=next(blob[24:] for blob in cached if blob[8:16]==struct.pack('<II',1280,720) and blob[24:26]==b'\xff\xd8')
    (root/'av_contents'/jpg).write_bytes(jpeg)
    for kind in (4,5):assert art_info(kind,jpg)[:3]==(0,1280,720)
    raw=png_fixture(3840,2160,compression=0)
    assert len(raw)>16*1024*1024
    # Pad with a valid ancillary chunk to test the exact inclusive source limit.
    limit=64*1024*1024
    pad=b'phUb'+bytes(limit-len(raw)-12)
    path.write_bytes(raw[:-12]+struct.pack('>I',len(pad)-4)+pad+struct.pack('>I',zlib.crc32(pad))+raw[-12:])
    del raw,pad
    assert path.stat().st_size==limit
    assert art_info(4,key)[:3]==(0,1280,720)
    assert art_info(5,key)[:3]==(0,3840,2160)
    with path.open('ab') as photo:photo.write(b'x')
    assert art_info(5,key)[0]==(errno.EFBIG<<8)|1
    path.write_bytes(png_fixture(4096,4096))
    assert art_info(5,key)[:3]==(0,4096,4096)
    beyond=key[:-4]+'b.png'
    path.rename(root/'av_contents'/beyond)
    for kind in (4,5):
        assert art_info(kind,beyond)[0]!=0
        assert art_info(kind,key.replace('ASTRO','..'))[0]!=0
    print('PASS: 240-byte UTF-8 capture, 64 MiB PNG, full 4K and HD preview, 64 MiB RGBA, bounds and traversal')
 print('PASS: helper creates only own root, saves preferences/index/cover/background, preserves uninstall history, refuses links and invalid owner, purges v1 thumb_cache into v2, preserves crisp cover/banner/lightbox quality, and matches CUST* Gallery captures identically with includeAllProfiles; source hashes unchanged')
if __name__=='__main__':main(sys.argv[1])
