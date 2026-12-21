"""Check real browser downloads independently using Python ZIP and hash readers."""
import json
import sys
import zipfile
import zlib
from hashlib import sha256
from pathlib import Path
from build_dynamic import Catalog


def check(site, downloads):
    catalog = Catalog(site)
    assert len(catalog.packages) == 240
    assert len(list(downloads.glob('*.zip'))) == 240
    parts = {x[1] for x in catalog.files}
    assert parts == {x.stem for x in catalog.parts.glob('*.deflate')}
    cores = {}
    variants = {}
    for key, pkg in catalog.packages.items():
        path = downloads / pkg['file']
        assert path.stat().st_size == pkg['bytes'] and sha256(path.read_bytes()).hexdigest() == pkg['sha256'], key
        with zipfile.ZipFile(path) as archive:
            names = archive.namelist()
            assert len(set(names)) == len(names) and archive.testzip() is None, key
            data = {n: archive.read(n) for n in names}
        manifest = json.loads(data.pop('SHA256.json'))
        assert manifest['files'] == {n:sha256(v).hexdigest() for n,v in data.items()}, key
        assert manifest['firmware']=='3.02' and manifest['model']=='SIGMA fp L'
        fields = key.split('-')
        photo = fields[0]=='photo'
        mode = 'both' if photo else fields[0]
        core = 'SD/'+{'both':'FPLBOTH','instant':'FPLSTART','fast':'FPLFAST'}[mode]+'.BIN'
        group = '-'.join(fields[:2]) if photo else mode
        assert cores.setdefault(group,manifest['files'][core]) == manifest['files'][core], key
        assert b'mem save' not in data['SD/AutoRun.txt'].lower()
        dev = fields[-1]=='dev'
        assert data['SD/FPLUSB.CFG']==(b'DEV1' if dev else b'PTP1')
        expected = {core,'SD/AutoRun.txt','SD/FPLUSB.CFG','LICENSE','THIRD_PARTY_NOTICES.md',
                    'README.en.md','README.zh-CN.md','Recovery/AutoRun.txt'}
        if dev:
            expected.update(('Tools/boot_timing.py','Tools/modules.py'))
        if not photo:
            expected.add('SD/FPLLUT.CFG')
            assert data['SD/FPLLUT.CFG']==(b'ON01' if 'lut' in fields else b'OFF1')
        if 'lut' in fields:
            expected.update('SD/fpSup/'+n for n in ('UI/FPSUP.BIN','UI/COLOR.BIN','LUT/Amber17Unit.cube',
                            'COL-Share_v0.0.1test.BIN','LUT_v0.1.10test.BIN'))
            lut = manifest['files']['SD/fpSup/LUT_v0.1.10test.BIN']
            assert variants.setdefault('adjustments' in fields,lut)==lut
        for name, sid, enabled in (
            ('ScreenFlip',b'FLIP','flip' in fields),('TapZoom',b'TAPZ','zoom' in fields),
            ('Desqueeze',b'DSQZ','desqueeze' in fields),('HDR',b'HDR4',photo and fields[1]!='hybrid'),
            ('HybridZoom',b'HYBZ',photo and fields[1]!='hdr')):
            if enabled:
                member='SD/fpSup/'+name+'.BIN'
                expected.add(member)
                blob=data[member]
                assert blob[:4]==b'FSB4' and blob[20:24]==sid and blob[-12:-4]==b'FPL302V1'
                assert zlib.crc32(blob[:-4])==int.from_bytes(blob[-4:],'little')
        assert set(data)==expected,(key,set(data)^expected)
    assert len(set(cores.values()))==6 and len(set(variants.values()))==2
    print('PASS 240 ZIPs, 6 cores, 2 LUT profiles, mutually exclusive USB modes, module IDs and checksums')


if __name__ == '__main__':
    check(*map(Path,sys.argv[1:]))
