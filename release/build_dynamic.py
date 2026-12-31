"""Content-addressed card files and browser recipes. No ZIP intermediates."""
from hashlib import sha256
import json
from pathlib import Path
import re
import struct
import zlib

DEFAULT_STAMP = 0x00210000  # 1980-01-01, DOS date/time
PACKAGES = "window.FPL_PACKAGES = "
FILES = "window.FPL_FILES = "
ADDONS = "window.FPL_ADDONS = "


def compact(value):
    return json.dumps(value, separators=(",", ":"))


def encode(data):
    compressor = zlib.compressobj(wbits=-15)
    return compressor.compress(data) + compressor.flush()


def checksum_entry(files):
    manifest = {"model": "SIGMA fp L", "firmware": "3.02", "files": files}
    data = (json.dumps(manifest, indent=2) + "\n").encode("ascii")
    return ("SHA256.json", DEFAULT_STAMP, zlib.crc32(data), len(data), data)


def fingerprint(rows):
    """Hash ZIP32 headers and shared compressed members without creating a ZIP."""
    digest = sha256()
    offset = 0

    def emit(data):
        nonlocal offset
        digest.update(data)
        offset += len(data)

    directory = []
    for name, stamp, crc, size, data in rows:
        path = name.encode("ascii")
        common = struct.pack("<HHHIIIIHH", 20, 0, 0 if name == "SHA256.json" else 8, stamp, crc, len(data), size, len(path), 0)
        directory.append(b"PK\x01\x02\x14\x03" + common +
                         struct.pack("<HHHII", 0, 0, 0, 0o600 << 16, offset) + path)
        emit(b"PK\x03\x04" + common + path)
        emit(data)
    start = offset
    for entry in directory:
        emit(entry)
    emit(struct.pack("<IHHHHIIH", 0x06054b50, 0, 0, len(rows), len(rows), offset - start, start, 0))
    return offset, digest.hexdigest()


class Catalog:
    def __init__(self, site):
        self.site = site
        self.parts = site / "parts"
        self.parts.mkdir(exist_ok=True)
        self.packages = {}
        self.addons = {}
        self.files = []
        self.cache = {}
        self.ids = {}
        manifest = site / "packages.js"
        if manifest.exists():
            first, second, *rest = manifest.read_text().splitlines()
            if rest:
                self.addons = json.loads(rest[0].removeprefix(ADDONS).removesuffix(";"))
            self.packages = json.loads(first.removeprefix(PACKAGES).removesuffix(";"))
            self.files = json.loads(second.removeprefix(FILES).removesuffix(";"))
            self.ids = {tuple(item): i for i, item in enumerate(self.files)}

    def read(self, key):
        rows, contents = [], {}
        pkg = self.packages[key]
        for index, stamp in pkg["entries"]:
            name, sha, crc, size, raw_sha = self.files[index]
            if not re.fullmatch("[0-9a-f]{64}", sha):
                raise ValueError("Invalid part digest")
            data = (self.parts / (sha + ".deflate")).read_bytes()
            if sha256(data).hexdigest() != sha:
                raise ValueError(f"Damaged part: {name}")
            raw = zlib.decompress(data, -15)
            if name in contents or len(raw) != size or zlib.crc32(raw) != crc or sha256(raw).hexdigest() != raw_sha:
                raise ValueError(f"Invalid member: {name}")
            contents[name] = raw
            rows.append((name, stamp, crc, size, data))
        checksum = checksum_entry({name: sha256(raw).hexdigest() for name, raw in contents.items()})
        rows.append(checksum)
        contents[checksum[0]] = checksum[-1]
        if fingerprint(rows) != (pkg["bytes"], pkg["sha256"]):
            raise ValueError(f"Recipe mismatch: {key}")
        return contents

    def add(self, key, filename, files):
        if "SHA256.json" in files:
            raise ValueError("The composer generates SHA256.json")
        hashes = {}
        rows, entries = [], []
        for name, raw in sorted(files.items()):
            if not name.isascii() or name.startswith("/") or ".." in name.split("/") or "\\" in name:
                raise ValueError(f"Unsafe member: {name}")
            identity = sha256(raw).digest()
            if identity not in self.cache:
                data = encode(raw)
                sha = sha256(data).hexdigest()
                path = self.parts / (sha + ".deflate")
                if not path.exists():
                    path.write_bytes(data)
                elif path.read_bytes() != data:
                    raise ValueError(f"Part mismatch: {name}")
                self.cache[identity] = (sha, data)
            sha, data = self.cache[identity]
            hashes[name] = identity.hex()
            record = (name, sha, zlib.crc32(raw), len(raw), hashes[name])
            if record not in self.ids:
                self.ids[record] = len(self.files)
                self.files.append(record)
            stamp = DEFAULT_STAMP
            entries.append([self.ids[record], stamp])
            rows.append((name, stamp, record[2], len(raw), data))
        rows.append(checksum_entry(hashes))
        size, digest = fingerprint(rows)
        self.packages[key] = dict(file=filename, bytes=size, sha256=digest, entries=entries)

    def save(self):
        used = sorted({i for p in self.packages.values() for i, _ in p["entries"]})
        mapping = {i: n for n, i in enumerate(used)}
        files = [self.files[i] for i in used]
        packages = {k: dict(p, entries=[[mapping[i], t] for i, t in p["entries"]])
                    for k, p in self.packages.items()}
        script = f"{PACKAGES}{compact(packages)};\n{FILES}{compact(files)};\n"
        script += f"{ADDONS}{compact(self.addons)};\n"
        html = self.site / "index.html"
        text = html.read_text()
        for name, data in (("packages", script.encode()), ("assemble", (self.site / "assemble.js").read_bytes()),
                           ("composer", (self.site / "composer.js").read_bytes())):
            text, count = re.subn(r'src="' + name + r'\.js(?:\?[^"]*)?"',
                                  f'src="{name}.js?v={sha256(data).hexdigest()[:12]}"', text)
            if count != 1:
                raise ValueError(f"Missing script: {name}")
        css = sha256((self.site / "styles.css").read_bytes()).hexdigest()[:12]
        text = re.sub(r'href="styles\.css(?:\?[^"]*)?"', f'href="styles.css?v={css}"', text)
        temp = self.site / "packages.js.tmp"
        temp.write_text(script)
        temp.replace(self.site / "packages.js")
        html.write_text(text)
