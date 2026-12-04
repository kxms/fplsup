#!/usr/bin/env python3
"""Decode the 48-byte HDRBOOT.BIN record from an fp L cold-loader run."""

import argparse
import json
from pathlib import Path
import struct


MAGIC = 0x32424846
RECORD_BYTES = 0x30


def decode(data: bytes) -> dict:
    if len(data) != RECORD_BYTES:
        raise ValueError("Expected a 48-byte HDRBOOT.BIN record")
    words = struct.unpack("<12I", data)
    if words[0] != MAGIC:
        raise ValueError("Not an fp L HDRBOOT record")
    started, finished = words[5], words[6]
    timing_available = bool(started and finished)
    timing = round(((finished - started) & 0xffffffff) / 1000, 3) if timing_available else None
    return {
        "record_status": words[1],
        "timing_available": timing_available,
        "loader_to_stage2_return_ms": timing,
        "scope": "cold-loader entry through Stage 2 return; includes BIN read and resident setup, excludes earlier AutoRun delay and later cleanup",
        "clock": "camera microsecond counter; elapsed time handles 32-bit wrap",
    }


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("record", type=Path, help="Local HDRBOOT.BIN copied from the SD card")
    args = parser.parse_args()
    try:
        result = decode(args.record.read_bytes())
    except (OSError, ValueError) as exc:
        parser.exit(1, f"Cannot decode loader timing: {exc}\n")
    print(json.dumps(result, indent=2))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
