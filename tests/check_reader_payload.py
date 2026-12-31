"""Exercise real reader entry/protocol on loopback sockets using temporary copies."""
import hashlib
import json
from contextlib import closing
from pathlib import Path
import socket
import sqlite3
import struct
import subprocess
import sys
import tempfile
import time
import base64
import zlib
import shutil
from check_collector import package
from synthetic_fixtures import state_fixture

def png_fixture(width=1,height=1,pixel=b"\xff\x00\x00\xff",body=None,compression=-1):
    def chunk(name,data):
        return struct.pack(">I",len(data))+name+data+struct.pack(">I",zlib.crc32(name+data)&0xffffffff)
    raw=body if body is not None else (b"\0"+pixel*width)*height
    return b"\x89PNG\r\n\x1a\n"+chunk(b"IHDR",struct.pack(">IIBBBBB",width,height,8,6,0,0,0))+chunk(b"IDAT",zlib.compress(raw,compression))+chunk(b"IEND",b"")

def run(binary, root, frame, extra=b"", shutdown=False):
    with socket.socket() as server:
        server.bind(("127.0.0.1", 0)); server.listen(1)
        with socket.create_connection(server.getsockname()) as client:
            accepted, _ = server.accept()
            with accepted:
                proc = subprocess.Popen([binary, str(root)], stdin=accepted, stdout=accepted, stderr=subprocess.PIPE)
            client.settimeout(6)
            ready=b""
            while len(ready)<4:
                chunk=client.recv(4-len(ready))
                if not chunk: raise AssertionError("Reader did not announce readiness")
                ready+=chunk
            assert ready==b"TFY3"
            client.sendall(frame + extra)
            if shutdown: client.shutdown(socket.SHUT_WR)
            client.settimeout(6)
            result = bytearray()
            while chunk := client.recv(32768): result.extend(chunk)
            proc.communicate(timeout=6)
            return bytes(result), proc.returncode

def main(binary):
    with tempfile.TemporaryDirectory() as folder:
        root = Path(folder)
        sentinel = root / "unchanged.bin"; sentinel.write_bytes(b"read-only fixture")
        meta = root / "appmeta/PPSA00001"; (meta / "trophy2").mkdir(parents=True)
        conf = root / "conf/NPWR00001_00"; conf.mkdir(parents=True)
        state = root / "NPWR00001_00"; state.mkdir()
        (meta / "param.json").write_text(json.dumps({"titleId":"PPSA00001","localizedParameters":{"en-US":{"titleName":"Synthetic Game"}}}))
        user_meta = root / "user-appmeta/PPSA00001"; user_meta.mkdir(parents=True)
        red=png_fixture(); blue=png_fixture(pixel=b"\x00\x00\xff\xff"); green=png_fixture(pixel=b"\x00\xff\x00\xff")
        (user_meta / "icon0.png").write_bytes(red)
        (meta / "icon0.png").write_bytes(blue)
        binding=bytearray(532);struct.pack_into(">IIQQQ",binding,0,0xD294A018,1,532,384,1);binding[132:144]=b"NPWR00001_00"
        (meta / "trophy2/npbind.dat").write_bytes(binding)
        shared={"schemaVersion":"0.90","trophyNpCommId":"NPWR00001_00","trophySetVersion":"1","trophyDefinitionRevision":"1"}
        definition={**shared,"platform":["PS5"],"defaultLanguage":"en-US","trophies":[{"id":"0000","grade":"P","hidden":False}]}
        localized={**shared,"metadata":{"trophyMetadata":[{"id":"0000","name":"Synthetic Trophy","detail":"Test"}]}}
        ucp=package({"tropconf.json":json.dumps(definition).encode(),"tropmeta_en-US.json":json.dumps(localized).encode(),
                     "trop0000.png":blue,"icon0_en-US.png":blue,"icon0_pt-BR.png":green})
        (conf / "TROPHY.UCP").write_bytes(ucp)
        (state / "TRPTITLE.DAT").write_bytes(state_fixture())
        with closing(sqlite3.connect(root / "sl2_log.db")) as db, db:
            db.execute("CREATE TABLE tbl_log(event_id,created_date,log,log_header)")
            for profile, seconds in (("00000001",60),("00000002",900)):
                db.execute("INSERT INTO tbl_log VALUES(?,?,?,?)",("ApplicationSessionEnd","2026-10-13T12:00:00Z",
                    json.dumps({"appTitleId":"PPSA00001","appSessionId":"same","appCategoryType":"ps5_native_game","fgTime":seconds}),
                    json.dumps({"localUserIds":[profile]})))
        before={str(p):hashlib.sha256(p.read_bytes()).hexdigest() for p in root.rglob("*") if p.is_file()}
        request = struct.pack("<4sIQII", b"TFQ2", 1, 12345, 1000, 0)
        reply, status = run(binary, root, request)
        assert status == 0 and len(reply) >= 24
        magic, profile, nonce, size, reserved = struct.unpack("<4sIQII", reply[:24])
        assert (magic, profile, nonce, reserved) == (b"TFR2", 1, 12345, 0)
        assert size == len(reply) - 24 and size <= 6*1024*1024
        result = json.loads(reply[24:]); assert result["mode"] == "live" and len(result["games"]) == 1
        assert result["games"][0]["minutes"] == 1 and result["trophies"][0]["earned"] is True
        assert all("localArtwork" not in item for item in result["games"]+result["trophies"])
        assert result["memories"]==[] and "ART:ON_DEMAND" in result["diagnostics"]
        # The real helper receives language through bounded IPC, with no system
        # service imported into its process. Invalid tags remain rejected.
        for tag,lang in ((0x544c0001,'pt-BR'),(0x544c0002,'es-ES'),(0x544c0003,'fr-FR'),(0x544c0004,'en-US'),(0x544c0005,'ja-JP'),(0x544c0006,'ko-KR'),(0x544c0007,'zh-CN'),(0x544c0008,'de-DE'),(0x544c0009,'it-IT'),(0x544c000a,'ru-RU')):
            with tempfile.TemporaryDirectory() as localized:
                copy=Path(localized)/'copy';shutil.copytree(root,copy)
                param=copy/'appmeta/PPSA00001/param.json'
                param.write_text(json.dumps({'titleId':'PPSA00001','localizedParameters':{key:{'titleName':key} for key in ('pt-BR','es-ES','fr-FR','en-US','ja-JP','ko-KR','zh-CN','de-DE','it-IT','ru-RU')}}))
                answer,code=run(binary,copy,struct.pack('<4sIQII',b'TFQ2',1,12345,2000,tag))
                assert code==0 and json.loads(answer[24:])['games'][0]['title']==lang
        answer,code=run(binary,root,struct.pack('<4sIQII',b'TFQ2',1,12345,1000,0x544c000b))
        assert code!=0 and not answer
        # Session ends can be written after the player starts a newer game.
        # Exercise the actual reader and its row cap against PC-only copies.
        with tempfile.TemporaryDirectory() as chronological:
            copy=Path(chronological)/'copy';shutil.copytree(root,copy)
            shutil.copytree(copy/'appmeta/PPSA00001',copy/'appmeta/PPSA00002')
            param=copy/'appmeta/PPSA00002/param.json'
            config=json.loads(param.read_text());config['titleId']='PPSA00002';param.write_text(json.dumps(config))
            with closing(sqlite3.connect(copy/'sl2_log.db')) as db,db:
                db.execute('DELETE FROM tbl_log')
                for event,title,session,date in [('ApplicationSessionStart','PPSA00001','old','2026-10-13T10:00:00Z'),
                    ('ApplicationSessionStart','PPSA00002','new','2026-10-13T11:00:00Z'),
                    ('ApplicationSessionEnd','PPSA00001','old','2026-10-13T12:00:00Z')]:
                    db.execute('INSERT INTO tbl_log VALUES(?,?,?,?)',(event,date,json.dumps({'appTitleId':title,'appSessionId':session,
                        'appCategoryType':'ps5_native_game','fgTime':60}),json.dumps({'localUserIds':['00000001']})))
            before_copy={str(p):hashlib.sha256(p.read_bytes()).digest() for p in copy.rglob('*') if p.is_file()}
            answer,code=run(binary,copy,struct.pack('<4sIQII',b'TFQ2',1,12345,2400,0))
            observed=json.loads(answer[24:]);assert code==0
            assert observed['games'][0]['id']=='PPSA00002', 'Late end replaced the latest launch'
            assert observed['games'][1]['minutes']==1
            assert before_copy=={str(p):hashlib.sha256(p.read_bytes()).digest() for p in copy.rglob('*') if p.is_file()}
            with closing(sqlite3.connect(copy/'sl2_log.db')) as db,db:
                db.execute('DELETE FROM tbl_log')
                body=json.dumps({'appTitleId':'PPSA00001','appSessionId':'old','appCategoryType':'ps5_native_game','fgTime':60})
                identity=json.dumps({'localUserIds':['00000001']})
                db.executemany('INSERT INTO tbl_log VALUES(?,?,?,?)', [('ApplicationSessionEnd','2026-10-12T10:00:00Z',body,identity)]*4100)
                db.execute('INSERT INTO tbl_log VALUES(?,?,?,?)',('ApplicationSessionStart','2026-10-13T11:00:00Z',
                    json.dumps({'appTitleId':'PPSA00002','appSessionId':'new','appCategoryType':'ps5_native_game'}),identity))
            answer,code=run(binary,copy,struct.pack('<4sIQII',b'TFQ2',1,12345,2400,0))
            observed=json.loads(answer[24:]);assert code==0
            assert observed['games'][0]['id']=='PPSA00002' and observed['partial']
            assert any(':LIMIT' in c for c in observed['diagnostics'])
        def art(kind,key):
            body=struct.pack("<IIII",1,2000,48*1024*1024,0)+struct.pack("<I160s",kind,key.encode())
            answer,status=run(binary,root,struct.pack("<4sIQII",b"TFA3",1,12345,len(body),0x544c0001),body)
            assert status==0 and len(answer)>=40
            magic,profile,nonce,size,reserved=struct.unpack("<4sIQII",answer[:24])
            assert (magic,profile,nonce,reserved)==(b"TFI3",1,12345,0) and size==len(answer)-24
            error,width,height,index=struct.unpack("<IIII",answer[24:40])
            return error,width,height,answer[40:]
        def cover_pixels():
            error,width,height,pixels=art(1,"PPSA00001")
            assert not error and (width,height)==(1,1) # source resolution, no thumbnail
            return pixels
        assert cover_pixels()==b"\x00\x00\xff\xff"
        assert art(3,"PPSA00001-0000")== (0,1,1,b"\xff\x00\x00\xff")
        (user_meta / "icon0.png").unlink()
        assert cover_pixels()==b"\xff\x00\x00\xff"
        (meta / "icon0.png").unlink()
        assert cover_pixels()==b"\x00\xff\x00\xff"
        (user_meta / "icon0.png").symlink_to(meta / "elsewhere.png")
        (meta / "elsewhere.png").write_bytes(red)
        assert cover_pixels()==b"\x00\xff\x00\xff"
        (user_meta / "icon0.png").unlink();(meta / "elsewhere.png").unlink()
        (user_meta / "icon0.png").write_bytes(b"broken PNG")
        assert cover_pixels()==b"\x00\xff\x00\xff"
        (user_meta / "pic0.png").write_bytes(png_fixture(32,16))
        assert art(2,"PPSA00001")[1:3]==(32,16)
        (user_meta / "pic0.png").unlink()
        assert art(2,"PPSA00001")==(0,1,1,b"\x00\xff\x00\xff") and art(2,"PPSA99999")[0]!=0 and art(1,"../../x")[0]!=0
        (user_meta / "icon0.png").write_bytes(red);(meta / "icon0.png").write_bytes(blue)
        original=(state / "TRPTITLE.DAT").read_bytes()
        for flag in (0,16):
            (state / "TRPTITLE.DAT").write_bytes(state_fixture(flag))
            answer,status=run(binary,root,request)
            locked=json.loads(answer[24:])
            assert status==0 and not locked["trophies"][0]["earned"]
            assert "localArtwork" not in locked["trophies"][0]
            assert art(3,"PPSA00001-0000")[0]!=0
        (state / "TRPTITLE.DAT").write_bytes(original)
        # Large catalog carries lightweight summaries. The first game and
        # two completed sets can confirm medals before per-game pages open.
        with tempfile.TemporaryDirectory() as wide_directory:
            wide=Path(wide_directory)/'copy';shutil.copytree(root,wide)
            for number in range(2,33):
                title=f'PPSA{number:05}'
                shutil.copytree(wide/'appmeta/PPSA00001',wide/'appmeta'/title)
                param_file=wide/'appmeta'/title/'param.json'
                config=json.loads(param_file.read_text());config['titleId']=title
                param_file.write_text(json.dumps(config))
            answer,status=run(binary,wide,struct.pack('<4sIQII',b'TFQ2',1,12345,2400,0))
            assert status==0 and len(answer)<100000
            collection=json.loads(answer[24:])
            assert len(collection['games'])==32 and len(collection['trophies'])==3
            assert all(t['tier']=='platinum' and t['earned'] for t in collection['trophies'])
            assert collection['detailsDeferred'] and sum(g['earned'] for g in collection['games'])==32
            query=struct.pack('<II10s102s',2000,1,b'PPSA00032',b'')
            answer,status=run(binary,wide,struct.pack('<4sIQII',b'TFD3',1,12345,len(query),0),query)
            detail=json.loads(answer[24:])
            assert status==0 and len(detail['games'])==1 and detail['games'][0]['id']=='PPSA00032'
            assert detail['trophies'][0]['gameId']=='PPSA00032'
        # Paginated captures use exact owner + .ext links. No capture body
        # is returned by a catalog request, only twelve small metadata rows.
        with tempfile.TemporaryDirectory() as media_directory:
            copy=Path(media_directory)/'copy';shutil.copytree(root,copy)
            folder=copy/'av_contents/photo/NPXS40087/PPSA00001/001';folder.mkdir(parents=True)
            for number in range(30):
                base=f'20261015_120000_{number:08}'
                data=bytearray(1024);struct.pack_into('<II',data,0,0x13590001,1)
                (folder/(base+'.dat')).write_bytes(data)
                (folder/(base+'.meta')).write_text(json.dumps({'appVerTitleId':'PPSA00001','segmentInfo':{'start':1792065600000,'end':1792065600000}}))
                (folder/(base+'.ext')).write_text(json.dumps({'version':3,'trophy':[{'trophyTitleId':'NPWR00001_00','trophyId':0}]}))
                (folder/(base+'.png')).write_bytes(red)
            cursor=b'';seen=[]
            for _ in range(3):
                query=struct.pack('<II10s102s',2400,2,b'PPSA00001',cursor)
                answer,status=run(binary,copy,struct.pack('<4sIQII',b'TFD3',1,12345,len(query),0),query)
                page=json.loads(answer[24:]);assert status==0
                if not cursor:
                    assert page['mediaCountsComplete']
                    assert (page['mediaTotal'],page['mediaPhotos'],page['mediaVideos'])==(30,30,0)
                assert len(page['memories'])<=12
                seen.extend(m['id'] for m in page['memories'])
                assert all(m['trophyIds']==['PPSA00001-0000'] for m in page['memories'])
                cursor=page['mediaCursor'].encode()
            assert len(seen)==30 and len(set(seen))==30 and not page['mediaMore']
            # A historical game's title details can be absent on a fresh demand query.
            (copy/'appmeta/PPSA00001/param.json').rename(copy/'deferred-param.json')
            query=struct.pack('<II10s102s',2400,2,b'PPSA00001',b'')
            answer,status=run(binary,copy,struct.pack('<4sIQII',b'TFD3',1,12345,len(query),0),query)
            page=json.loads(answer[24:])
            assert status==0 and page['mediaCountsComplete'] and page['mediaTotal']==30
            # Fresh photos without a generated system thumbnail can use their
            # validated original. A video body is never treated as an image.
            key=seen[0]
            body=struct.pack('<IIII',1,2000,48*1024*1024,0)+struct.pack('<I160s',4,key.encode())
            answer,status=run(binary,copy,struct.pack('<4sIQII',b'TFA3',1,12345,len(body),0),body)
            assert status==0 and struct.unpack('<IIII',answer[24:40])==(0,1,1,0)
            assert answer[40:]==b'\x00\x00\xff\xff'
        # Mixed-media ASTRO BOT fixture: 38 Layer-1 .meta photos + 5 Layer-2 trophy .MP4 videos
        # Verify counts match (43/38/5), pagination NEVER drops the 5 videos, and f:video:0 returns all 5 immediately.
        with tempfile.TemporaryDirectory() as mix_dir:
            copy=Path(mix_dir)/"copy";shutil.copytree(root,copy)
            pdir=copy/"av_contents/photo/NPXS40087/PPSA00001/001";pdir.mkdir(parents=True)
            for number in range(38):
                base=f"20261020_12{number//60:02}{number%60:02}_{number:08}"
                data=bytearray(1024);struct.pack_into("<II",data,0,0x13590001,1)
                (pdir/(base+".dat")).write_bytes(data)
                (pdir/(base+".meta")).write_text(json.dumps({"appVerTitleId":"PPSA00001","segmentInfo":{"start":1792497600000+number*1000,"end":1792497600000+number*1000}}))
                (pdir/(base+".png")).write_bytes(red)
            vdir=copy/"av_contents/video/_QkVidEdt/PPSA00001";vdir.mkdir(parents=True)
            for v in range(5):
                (vdir/f"20261010_01010{v}_trophy.MP4").write_bytes(b"\x00\x00\x00\x18ftypmp42")
            cursor=b"";seen=[];vid_seen=[]
            for _ in range(5):
                query=struct.pack("<II10s102s",2400,2,b"PPSA00001",cursor)
                answer,status=run(binary,copy,struct.pack("<4sIQII",b"TFD3",1,12345,len(query),0),query)
                page=json.loads(answer[24:]);assert status==0
                if not cursor:
                    assert page["mediaCountsComplete"] and (page["mediaTotal"],page["mediaPhotos"],page["mediaVideos"])==(43,38,5), page
                for m in page["memories"]:
                    seen.append(m["id"])
                    if m["kind"]=="video": vid_seen.append(m["id"])
                if not page["mediaMore"]: break
                cursor=page["mediaCursor"].encode()
            assert len(seen)==43 and len(set(seen))==43 and len(vid_seen)==5, (len(seen),len(vid_seen))
            fq=struct.pack("<II10s102s",2400,2,b"PPSA00001",b"f:video:0")
            fa,fs=run(binary,copy,struct.pack("<4sIQII",b"TFD3",1,12345,len(fq),0),fq)
            fpage=json.loads(fa[24:]);assert fs==0 and not fpage["mediaMore"]
            assert (fpage["mediaTotal"],fpage["mediaPhotos"],fpage["mediaVideos"])==(43,38,5)
            assert len(fpage["memories"])==5 and all(m["kind"]=="video" for m in fpage["memories"])
        # A request which cannot fit the original must fail without sending
        # a resized substitute, allocating beyond budget or accepting paths.
        small=struct.pack('<IIII',1,2000,1,0)+struct.pack('<I160s',1,b'PPSA00001')
        answer,status=run(binary,root,struct.pack('<4sIQII',b'TFA3',1,12345,len(small),0),small)
        assert status==0 and len(answer)==40 and struct.unpack('<IIII',answer[24:])[0]==3
        invalid=struct.pack('<IIII',1,2000,97*1024*1024,0)+struct.pack('<I160s',1,b'PPSA00001')
        answer,status=run(binary,root,struct.pack('<4sIQII',b'TFA3',1,12345,len(invalid),0),invalid)
        assert not answer and status!=0
        for frame in (struct.pack("<4sIQII", b"TFQ2", 2, 12345, 1000, 0),
                      struct.pack("<4sIQII", b"BAD1", 1, 12345, 1000, 0),
                      struct.pack("<4sIQII", b"TFQ2", 1, 12345, 99999, 0),
                      struct.pack("<4sIQII", b"TFQ1", 1, 12345, 1000, 0)):
            answer, status = run(binary, root, frame)
            assert answer == b"" and status != 0, "Invalid request was accepted"
        started = time.monotonic()
        answer, status = run(binary, root, b"", shutdown=True)
        assert not answer and status != 0 and time.monotonic()-started < 2
        after={str(p):hashlib.sha256(p.read_bytes()).hexdigest() for p in root.rglob("*") if p.is_file()}
        assert before == after
    print("PASS: local mock originals, wallpaper, read-only fallback, lazy definitions, capture paging/linking, profile/frame rejection and unchanged files")

if __name__ == "__main__": main(str(Path(sys.argv[1]).resolve(strict=True)))
