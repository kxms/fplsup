"""Print fpSup/BANDnnn.LOG: python3 flicker/read_log.py FILE"""
from pathlib import Path
import struct
import sys


def bands(data):
    _, count, size, _ = struct.unpack_from("<4I", data)
    for i in range(count):
        r = data[16 + i * size:16 + (i + 1) * size]
        number, w, h, fmt, cycles, strength, score = struct.unpack_from("<4I3f", r)
        hz, shutter = struct.unpack_from("<fi", r, 156); fine = struct.unpack_from("<3f", r, 212); noise, = struct.unpack_from("<f", r, size - 4)
        parts = ([f"broad bands of {h / cycles:.0f} rows, +-{100 * strength:.1f} %, score {score:.1f}"] if cycles else []) + \
            ([f"fine bands of {h / fine[0]:.1f} rows, +-{100 * fine[1]:.2f} %, score {fine[2]:.2f}"] if fine[0] else []) + ([f"row noise {noise:.1f} counts"] if noise else [])
        name = r[164:212].split(b"\0")[0].decode("ascii", "replace")
        print(f"photo {number} {name} {w}x{h} {('12', '14', '16')[fmt]} bit, planned 1/{2 ** (shutter / 1024):.0f} s: " + "; ".join(parts) + (f"; light {hz:.1f} Hz" if hz else ""))


data = Path(sys.argv[1]).read_bytes()
if data[:4] != b"BND2": sys.exit("not a log of this version")
bands(data)
