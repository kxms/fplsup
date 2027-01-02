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
    parts.update(row[1] for addon in catalog.addons.values() for row in addon["files"])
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


def check_modules(site, downloads, cases):
    catalog = Catalog(site)
    assert len(catalog.addons) == 11
    assert {k for k,v in catalog.addons.items() if not v["testing"]} == {"crop", "eyefocus", "camerainfo"}
    assert catalog.addons["trapfocus"]["pr"] == 15
    counts = set()
    for case in cases:
        base = catalog.read(case["key"])
        del base["SHA256.json"]
        for name in case["names"]:
            for path, digest, crc, size, raw_hash, packed in catalog.addons[name]["files"]:
                stream = (catalog.parts / (digest + ".deflate")).read_bytes()
                assert len(stream) == packed and sha256(stream).hexdigest() == digest
                raw = zlib.decompress(stream, -15)
                assert len(raw) == size and zlib.crc32(raw) == crc and sha256(raw).hexdigest() == raw_hash
                assert path not in base
                base[path] = raw
        blocks = [int.from_bytes(blob[12:16], "little") + 64 for blob in base.values()
                  if blob[:4] == b"FSB4" and blob[-12:-4] == b"FPL302V1"]
        assert len(blocks) <= 32 and sum(blocks) <= 262144
        counts.add(len(blocks))
        with zipfile.ZipFile(downloads / case["filename"]) as archive:
            assert archive.testzip() is None
            assert len(archive.namelist()) == len(base) + 1
            assert all(archive.read(path) == data for path, data in base.items())
            hashes = json.loads(archive.read("SHA256.json"))["files"]
            assert hashes == {path: sha256(raw).hexdigest() for path, raw in base.items()}
    print("PASS", len(cases), "optional module ZIPs, feature counts", sorted(counts))


if __name__ == '__main__':
    if len(sys.argv) == 4:
        check_modules(Path(sys.argv[1]), Path(sys.argv[2]), json.loads(sys.argv[3]))
    else:
        check(*map(Path, sys.argv[1:]))
