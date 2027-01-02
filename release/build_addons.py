"""Build optional v4 modules once. The browser appends just the selected files."""
from hashlib import sha256
from pathlib import Path
import struct
import zlib

from build_dynamic import encode

ROOT = Path(__file__).resolve().parents[1]
# Modules in testing/ are opt-in experiments.
MODULES = {
    "crop": ("crop", "CROP", 12),
    "eyefocus": ("eyefocus", "EYE", 13),
    "camerainfo": ("camerainfo", "INFO", 16),
    "flicker": ("testing/flicker", "FLICKER", 4),
    "autofocus": ("testing/autofocus", "AF-C", 5),
    "grain": ("testing/grain", "GRAIN", 6),
    "monofilter": ("testing/monofilter", "MONO", 7),
    "halation": ("testing/halation", "HALO", 8),
    "doubleexp": ("testing/doubleexp", "DOUBLE", 9),
    "highlight": ("testing/highlight", "HIGHLGT", 10),
    "trapfocus": ("testing/trapfocus", "TRAP", 15),
}


def build_addons(catalog):
    from features.build_standalone import build
    ids = set()
    total = 0

    def record(name, raw):
        stream = encode(raw)
        digest = sha256(stream).hexdigest()
        target = catalog.parts / (digest + ".deflate")
        if not target.exists():
            target.write_bytes(stream)
        if target.read_bytes() != stream:
            raise ValueError(f"Invalid module part {name}")
        return [name, digest, zlib.crc32(raw), len(raw), sha256(raw).hexdigest(), len(stream)]

    for key, (folder, stem, pr) in MODULES.items():
        raw, _, _ = build(ROOT / folder)
        magic, header, length, allocation, entry, identity = struct.unpack_from("<4s5I", raw)
        if (magic != b"FSB4" or header != 48 or length != len(raw) or
                not length <= allocation <= 65536 or allocation % 64 or
                not (entry & 1 and 49 <= entry < length - 12) or not identity or identity in ids or
                raw[-12:-4] != b"FPL302V1" or zlib.crc32(raw[:-4]) != int.from_bytes(raw[-4:], "little")):
            raise ValueError(f"Invalid standalone module {stem}")
        ids.add(identity)
        total += allocation + 64
        catalog.addons[key] = dict(pr=pr, testing=folder.startswith("testing/"), files=[
            record(f"SD/fpSup/{stem}.BIN", raw),
            record(f"Modules/{stem}.md", (ROOT / folder / "README.md").read_bytes()),
        ])
    if total + 5 * (1024 + 64) > 262144:
        raise ValueError("Combined feature blocks exceed the v4 budget")
