#!/usr/bin/env python3
"""Prepare an fp L 3.02 AutoRun timing candidate from an existing startup script."""

import argparse
import hashlib
from pathlib import Path
import re

FP_L_MAIN_SHA256 = "fb8c20968e01ff9d8edf5f3e3f681c7341958048a004e717092c75e11106d4b9"


def prepare(script: str, firmware: bytes, *, delay_ms: int) -> str:
    site = 0xC042180C
    offset = site - 0xC0000000
    if hashlib.sha256(firmware).hexdigest() != FP_L_MAIN_SHA256:
        raise ValueError("Expected Sigma fp L firmware 3.02 MAIN")
    if firmware[offset - 8:offset + 4].hex() != "0460c7e70100a0e35d0000eb":
        raise ValueError("Unexpected native shell delay instruction")

    return transform(script, delay_ms=delay_ms)


def transform(script: str, *, delay_ms: int) -> str:
    """Apply the reviewed delay and restore sequence to a stock loader script."""
    site = 0xC042180C
    lines = [line for line in script.splitlines() if not line.lstrip().startswith("#")]
    handoff_pattern = re.compile(r"mem set 0xc0bd2544 0xc03d9bb8", re.IGNORECASE)
    handoff = next((i for i, line in enumerate(lines) if handoff_pattern.fullmatch(line)), None)
    if handoff is None or any("0xc042180c" in line.lower() for line in lines):
        raise ValueError("Expected an unmodified fp L cold-loader script")
    if delay_ms not in (0, 1000, 2000) or lines.count("ctrl sleep 2000") != 1:
        raise ValueError("Expected one cold-loader delay and a 0, 1000 or 2000 ms setting")

    if delay_ms:
        lines[lines.index("ctrl sleep 2000")] = f"ctrl sleep {delay_ms}"
    else:
        lines.remove("ctrl sleep 2000")
    patch = f"mem set 0x{site:08X} 0xE320F000"
    restore = f"mem set 0x{site:08X} 0xEB00005D"
    return "\n".join([patch, *lines[:handoff], *([restore] * 3), *lines[handoff:]]) + "\n"


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("autorun", type=Path, help="Existing fp L 3.02 cold-loader script")
    parser.add_argument("firmware", type=Path, help="Matching firmware MAIN image")
    parser.add_argument("output", type=Path, help="New output path; existing files are refused")
    parser.add_argument("--delay-ms", type=int, choices=(1000, 2000), required=True)
    args = parser.parse_args()
    try:
        generated = prepare(args.autorun.read_text(encoding="ascii"),
                            args.firmware.read_bytes(), delay_ms=args.delay_ms)
        with args.output.open("x", encoding="ascii") as output:
            output.write(generated)
    except (OSError, UnicodeError, ValueError) as exc:
        parser.exit(1, f"Cannot prepare candidate: {exc}\n")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
