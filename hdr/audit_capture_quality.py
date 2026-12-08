#!/usr/bin/env python3
"""Check the fp L 3.02 still capture quality evidence in local firmware files."""

import argparse
from hashlib import sha256
from pathlib import Path
from struct import unpack_from


MAIN_BASE = 0xC0000000
DATA_BASE = 0xC2F06A00
MAIN_SHA256 = "fb8c20968e01ff9d8edf5f3e3f681c7341958048a004e717092c75e11106d4b9"
DATA_SHA256 = "758daa9204c91763eb1298eea515b5bae97c2798e8ca9416329383e41a0790a8"

# Pinned instructions at the settings-to-frame copy, file gates and tag producer.
FILE_PLAN_EVIDENCE = {
    0xC0374B0C: (0xE594C030, 0xE583C00C),
    0xC037E7B0: (0xE594200C, 0xE3520001, 0x0A000002, 0xE594200C, 0xE3520000, 0x1A0001B6),
    0xC037EEB0: (0xE594200C, 0xE3520001, 0x0A00011D),
    0xC04BBB38: (0xEBEE75CA, 0xE1A01000, 0xE2850004, 0xEB0008F5, 0xE5C80011),
}

# The stock metadata producer translates the quality enum into one byte.
# 0x10 denotes DNG, 0x02 denotes Fine, 0x04 denotes Normal, 0x08 denotes Basic.
QUALITY_TAG_TABLE = 0xC2F326B4
EXPECTED_QUALITIES = {
    0: (0x12, "DNG + JPEG Fine"),
    1: (0x10, "DNG"),
    2: (0x02, "JPEG Fine"),
    3: (0x04, "JPEG Normal"),
    4: (0x08, "JPEG Basic"),
}


def audit(main_path, data_path):
    main, data = main_path.read_bytes(), data_path.read_bytes()
    if sha256(main).hexdigest() != MAIN_SHA256 or sha256(data).hexdigest() != DATA_SHA256:
        raise ValueError("Expected the pinned fp L 3.02 MAIN and DATA images")

    for address, expected in FILE_PLAN_EVIDENCE.items():
        words = unpack_from(f"<{len(expected)}I", main, address - MAIN_BASE)
        if words != expected:
            raise ValueError(f"Still file-plan evidence changed at {address:#010x}")

    table, entries = unpack_from("<II", data, QUALITY_TAG_TABLE - DATA_BASE)
    if entries != len(EXPECTED_QUALITIES) or not MAIN_BASE <= table <= DATA_BASE - 8 * entries:
        raise ValueError("Invalid stock quality tag table")
    tags = {}
    for i in range(entries):
        tag, quality = unpack_from("<B3xI", main, table - MAIN_BASE + 8 * i)
        tags[quality] = tag
    if tags != {quality: tag for quality, (tag, _) in EXPECTED_QUALITIES.items()}:
        raise ValueError("Stock quality translation changed")
    return tags


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("main", type=Path)
    parser.add_argument("data", type=Path)
    args = parser.parse_args()
    tags = audit(args.main, args.data)
    print("Stock settings +0x30 -> still save frame +0x0c")
    for quality, tag in sorted(tags.items()):
        print(f"{quality}: {EXPECTED_QUALITIES[quality][1]} (native quality tag {tag:#04x})")
    print("Verified the file-plan fields. The HDR still callback uses a separate Bayer input.")


if __name__ == "__main__":
    main()
