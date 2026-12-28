import struct,sys,tempfile,unittest
from pathlib import Path
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'scripts'))
from presentation_assets import presentation_files,validate_dds

def dds():
    size=3840*2160
    return b'DDS '+struct.pack('<31I',124,0x81007,2160,3840,size,0,1,*([0]*11),
        32,4,int.from_bytes(b'DX10','little'),0,0,0,0,0,0x1000,0,0,0,0)+struct.pack('<5I',98,3,0,1,3)+bytes(size)

class PresentationAssets(unittest.TestCase):
    def test_native_launch_matches_splash(self):
        app=Path(__file__).resolve().parents[1]/'trofy'
        self.assertEqual((app/'assets/trofy-launch.png').read_bytes(),(app/'sce_sys/pic0.png').read_bytes())

    def test_packages_menu_and_launch_dds(self):
        with tempfile.TemporaryDirectory() as temp:
            root=Path(temp)
            (root/'icon0.png').write_bytes(b'\x89PNG\r\n\x1a\n'+bytes(8)+struct.pack('>II',512,512))
            (root/'pic0.png').write_bytes(b'source image')
            with self.assertRaises(FileNotFoundError):presentation_files(root)
            for name in ('pic0.dds','pic1.dds'):(root/name).write_bytes(dds())
            self.assertEqual([p.name for p in presentation_files(root)],['icon0.png','pic0.dds','pic1.dds'])

    def test_rejects_bad_format_dimensions_array_and_truncation(self):
        with tempfile.TemporaryDirectory() as temp:
            path=Path(temp)/'test.dds';valid=dds();path.write_bytes(valid);validate_dds(path)
            for offset,value in ((0,0),(16,1920),(128,99),(132,4),(140,2)):
                bad=bytearray(valid);struct.pack_into('<I',bad,offset,value);path.write_bytes(bad)
                with self.assertRaises(ValueError):validate_dds(path)
            path.write_bytes(valid[:-16])
            with self.assertRaises(ValueError):validate_dds(path)

if __name__=='__main__':unittest.main()
