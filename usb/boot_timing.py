#!/usr/bin/env python3
"""Decode a local USB diagnostic window's boot-phase timestamps."""

import argparse
import json
from pathlib import Path
import struct


TAG = 0x42540100
PHASES = ("resident_initialization", "startup_script_restored", "usb_interface_patched", "first_usb_reply")
SLOTS = (10, 11, 12, 15)


def decode(data):
    if len(data) != 128:
        raise ValueError("Expected the 128-byte USB diagnostic window")
    words = struct.unpack("<32I", data)
    if words[0] != 0x444d4846:
        raise ValueError("Not a USB resident diagnostic window")
    flags = words[16]
    if flags == 0:
        return {"available": False, "reason": "This resident has no boot timing record"}
    if flags & 0xffffff00 != TAG or flags & 255 not in (1, 3, 7, 15):
        raise ValueError("Unknown or inconsistent boot timing format")
    count = (flags & 255).bit_length()
    ticks = [words[slot] for slot in SLOTS[:count]]
    return {
        "available": True, "recorded_phases": list(PHASES[:count]),
        "camera_ticks_us": dict(zip(PHASES, ticks)),
        "intervals_ms": {PHASES[i] + "_to_" + PHASES[i + 1]:
                         round(((ticks[i + 1] - ticks[i]) & 0xffffffff) / 1000, 3)
                         for i in range(count - 1)},
        "scope": "Resident initialization onward; excludes earlier AutoRun delay and BIN file loading",
        "note": "USB activation can wait for an earlier USB connection to be released",
    }


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("diagnostic", type=Path, help="Local 128-byte USB diagnostic window")
    args = parser.parse_args()
    try:
        result = decode(args.diagnostic.read_bytes())
    except (OSError, ValueError) as exc:
        parser.exit(1, f"Cannot decode boot timing: {exc}\n")
    print(json.dumps(result, indent=2))


if __name__ == "__main__":
    main()
