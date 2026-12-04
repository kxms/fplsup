#!/usr/bin/env python3
"""Convert a unit-axis JFIT color fit to fp L 3.02 still-develop tables."""

import argparse
import hashlib
import json
from pathlib import Path
import struct

UPSTREAM = "71d36a9b2cee2f53b3646a5c1b76678f84efc78c"
JFIT_REFERENCES = {
    7: UPSTREAM,
    8: "553bdb2475e9172f0c56b4fcebe0292dc2668af9",
}
JFIT_FORMATS = tuple(f"JFIT v{version}" for version in JFIT_REFERENCES)
TABLE_SIZES = (88, 12288, 1348, 96, 72, 16)
JFT_HEADER = struct.Struct("<4sIII8s10I")
JFT_PAYLOAD = struct.Struct("<I9h2x6144H7h2x72H18I9h2x16s")
JFT_CHART_SIZE = 212
CEQ_SPANS = {
    "CEQ_ORG": (28, 48),
    "CEQ_TGT": (220, 48),
    "CEQ24_ORG": (440, 24),
    "CEQ24_TGT": (536, 24),
}


def fp_l_ceq_defaults():
    """Build the fp L 3.02 still-develop descriptor with empty color knots."""
    words = [0] * (TABLE_SIZES[2] // 4)
    controls = {
        2: 3, 3: 1, 103: 4095, 104: 4095, 107: 16383, 108: 16383,
        109: 65535, 195: 64, 196: 64, 199: 64, 200: 64, 213: 128,
        214: 128, 215: 1, 283: 4095, 286: 64, 287: 64, 288: 64,
        290: 3, 291: 3, 292: 3, 299: 128, 300: 128,
    }
    for index, value in controls.items():
        words[index] = value
    words[219:235] = [65536] * 16
    stages = {
        name: {"words": [{"input_byte_offset": start + 4 * i} for i in range(count)]}
        for name, (start, count) in CEQ_SPANS.items()
    }
    return struct.pack(f"<{len(words)}I", *words), stages


def fnv1a(data):
    digest = 2166136261
    for byte in data:
        digest = ((digest ^ byte) * 16777619) & 0xffffffff
    return digest


def read_jft(data):
    header = JFT_HEADER.unpack_from(data)
    magic, version, header_size, total = header[:4]
    if magic != b"JFT1" or header_size != JFT_HEADER.size:
        raise ValueError("Expected a JFT1 file")
    if header[9] not in JFIT_REFERENCES:
        raise ValueError("Expected JFIT version 7 or 8")
    # Upstream v8 stores the curve on either a unit or an 8x axis. The
    # still-develop tables carry no axis metadata, so accept only axis 1.
    if version in (2, 3) and header[-1] == 8:
        raise ValueError("Wide-axis JFT requires upstream range-aware curve application")
    if version != 1 or header[-1] != 0:
        raise ValueError("Invalid JFT version or axis word")
    expected_total = header_size + JFT_PAYLOAD.size
    if total != expected_total or len(data) not in (total, total + JFT_CHART_SIZE):
        raise ValueError("Invalid JFT length")
    payload = data[header_size:total]
    checksum = header[-2]
    if fnv1a(payload) != checksum:
        raise ValueError("Invalid JFT payload checksum")
    if len(data) != total:
        chart = data[total:]
        magic, size, match, core_checksum = struct.unpack_from("<4sIII", chart)
        chart_checksum, = struct.unpack_from("<I", chart, JFT_CHART_SIZE - 4)
        if ((magic, size, core_checksum) != (b"JFC1", JFT_CHART_SIZE, checksum)
                or match > 100 or fnv1a(chart[:-4]) != chart_checksum):
            raise ValueError("Invalid JFT chart block")
    return payload


def parameters(data, template, stages):
    payload = read_jft(data)
    shift, *m2 = struct.unpack_from("<I9h", payload)
    if shift != 0:
        raise ValueError("The fp L still-develop path has only verified matrix shift 0")
    curves_offset = 24
    curves = payload[curves_offset:curves_offset + TABLE_SIZES[1]]
    color_offset = curves_offset + len(curves)
    ycmat_values = struct.unpack_from("<7h", payload, color_offset)
    ceq_values = struct.unpack_from("<72H", payload, color_offset + 16)
    ygam_offset = color_offset + 16 + 144
    ygam = payload[ygam_offset:ygam_offset + TABLE_SIZES[4]]
    m1_offset = ygam_offset + len(ygam)
    matrix = (*struct.unpack_from("<9h", payload, m1_offset), *m2)
    if not all(-1024 <= x <= 1023 for x in matrix):
        raise ValueError("Invalid signed 11-bit matrix")
    hue = ceq_values[48:]
    steps = [(b - a) % 65536 for a, b in zip(hue, hue[1:] + hue[:1])]
    if min(steps) < 683 or sum(steps) != 65536:
        raise ValueError("CEQ destination hue angles must follow the color ring")
    if any(value > 8190 for value, in struct.iter_unpack("<H", curves)):
        raise ValueError("Invalid RGB curves")
    knee = payload[m1_offset + 20:]
    enabled, a, c, sa, sc, b, d, sb, sd = struct.unpack("<I2H2B2H2B", knee)
    if enabled not in (0, 1) or (enabled and (max(a, b, c, d) > 511 or max(sa, sb, sc, sd) > 24)):
        raise ValueError("Invalid CKNEE record")

    if len(template) != TABLE_SIZES[2]:
        raise ValueError("Wrong size for the fp L CEQ template")
    ceq = bytearray(template)
    occupied = set()
    # The upstream JFIT reference uses 24 source hue knots with a common
    # saturation and spacing. Only its destination planes are in the JFT.
    src = ([512] * 24, [683] * 24, [(i * 65536 + 12) // 24 for i in range(24)])
    tgt = (ceq_values[:24], ceq_values[24:48], hue)
    for kind, planes in (("ORG", src), ("TGT", tgt)):
        for name, count, start in ((f"CEQ_{kind}", 16, 0), (f"CEQ24_{kind}", 8, 16)):
            fields = stages[name]["words"]
            if len(fields) != 3 * count:
                raise ValueError(f"Wrong number of CEQ words in {name}")
            for component, plane in enumerate(planes):
                if len(plane) != 24 or any(not 0 <= int(x) <= 65535 for x in plane):
                    raise ValueError(f"Invalid CEQ plane in {name}")
                for i, value in enumerate(plane[start:start + count]):
                    offset = fields[component * count + i]["input_byte_offset"]
                    if offset % 4 or not 0 <= offset <= len(ceq) - 4 or offset in occupied:
                        raise ValueError(f"Invalid or overlapping CEQ offset in {name}")
                    occupied.add(offset)
                    struct.pack_into("<I", ceq, offset, int(value))

    ycmat = [0] * 24
    for i, value, mask in zip((0, 1, 2, 4, 5, 6, 7), ycmat_values,
                              (4095, 4095, 4095, 1023, 1023, 1023, 1023), strict=True):
        ycmat[i] = value & mask
    files = {
        "matrix-descriptor.bin": struct.pack("<22I", *(x & 2047 for x in matrix), 0, 0, 0, 0),
        "rgb-curves.bin": curves,
        "ceq-descriptor.bin": bytes(ceq),
        "ycmat-descriptor.bin": struct.pack("<24I", *ycmat),
        "ygam-shadow.bin": ygam,
        "cknee-record.bin": knee if enabled else bytes(16),
    }
    if tuple(map(len, files.values())) != TABLE_SIZES:
        raise ValueError("Unexpected output table size")
    return files


def write_tables(directory, tables, data, template):
    jfit_version = JFT_HEADER.unpack_from(data)[9]
    upstream = JFIT_REFERENCES[jfit_version]
    directory.mkdir()
    for name, content in tables.items():
        (directory / name).write_bytes(content)
    receipt = {
        "model": "Sigma fp L", "firmware": "3.02", "format": f"JFIT v{jfit_version}",
        "upstream_reference": upstream, "jft_sha256": hashlib.sha256(data).hexdigest(),
        "ceq_template_sha256": hashlib.sha256(template).hexdigest(),
        "usage": "Offline still-develop parameter tables; no runtime validation",
        "files": {name: hashlib.sha256(content).hexdigest() for name, content in tables.items()},
    }
    (directory / "lut-import.json").write_text(json.dumps(receipt, indent=2) + "\n")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    # Accept the former option so existing build commands still work.
    parser.add_argument("--upstream", type=Path, help=argparse.SUPPRESS)
    parser.add_argument("--ceq-template", type=Path, help="Override the fp L CEQ template")
    parser.add_argument("--ceq-map", type=Path, help="Override the fp L CEQ field map")
    parser.add_argument("jft", type=Path)
    parser.add_argument("output", type=Path, help="New directory for offline parameter files")
    args = parser.parse_args()
    if bool(args.ceq_template) != bool(args.ceq_map):
        parser.error("--ceq-template and --ceq-map must be used together")
    try:
        if args.ceq_template:
            template = args.ceq_template.read_bytes()
            stages = json.loads(args.ceq_map.read_text())["stages"]
        else:
            template, stages = fp_l_ceq_defaults()
        data = args.jft.read_bytes()
        tables = parameters(data, template, stages)
        write_tables(args.output, tables, data, template)
    except (OSError, ValueError, KeyError, TypeError, struct.error) as exc:
        parser.exit(1, f"LUT import failed: {exc}\n")


if __name__ == "__main__":
    main()
