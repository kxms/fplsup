#!/usr/bin/env python3
"""Extract verified fp L 3.02 UI inputs for offline menu-page construction."""

import argparse
from hashlib import sha256
import json
from pathlib import Path


MAIN_SHA256 = "fb8c20968e01ff9d8edf5f3e3f681c7341958048a004e717092c75e11106d4b9"
PAGE_START = 0x2B4B7E9
PAGE_BYTES = 195081
PAGE_SHA256 = "159f5e12c09c783d3befdeec7eee9645baa288b1d6aea6ced1cd6a7aa9fbd849"
DONOR_START = 0x2B5EB43
DONOR_BYTES = 8416
DONOR_SHA256 = "1ec262479073d58d2ef61225ecd5d926b837afa5fbeb35f9f017829b6aa0415b"
POOL_START = 0x18D01B4
POOL_BYTES = 176152
POOL_SHA256 = "0bf7d16ac102bd7d11be7cd0d21176be77783f67ff48ad1de8932b7874a119a2"


def extract(main_path: Path, output: Path) -> dict:
    main = main_path.read_bytes()
    if sha256(main).hexdigest() != MAIN_SHA256:
        raise ValueError("input is not the pinned fp L 3.02 MAIN image")
    page = main[PAGE_START:PAGE_START + PAGE_BYTES]
    donor = main[DONOR_START:DONOR_START + DONOR_BYTES]
    pool = main[POOL_START:POOL_START + POOL_BYTES]
    if len(page) != PAGE_BYTES or sha256(page).hexdigest() != PAGE_SHA256:
        raise ValueError("Y2_5_1 menu page does not match the verified resource")
    if len(donor) != DONOR_BYTES or sha256(donor).hexdigest() != DONOR_SHA256:
        raise ValueError("fixed-choice donor row does not match the verified resource")
    if len(pool) != POOL_BYTES or sha256(pool).hexdigest() != POOL_SHA256:
        raise ValueError("native UI string pool does not match the verified resource")
    if DONOR_START < PAGE_START or DONOR_START + DONOR_BYTES > PAGE_START + PAGE_BYTES:
        raise ValueError("donor row falls outside Y2_5_1")
    if output.exists():
        raise ValueError("output already exists; choose a new directory")
    output.mkdir(parents=True)
    (output / "tools-page.bin").write_bytes(page)
    (output / "fixed-choice-row.bin").write_bytes(donor)
    (output / "ui-strings.bin").write_bytes(pool)
    manifest = {
        "status": "OFFLINE_RESOURCE_ONLY_NOT_CAMERA_TESTED",
        "camera_accessed": False,
        "firmware_main_sha256": MAIN_SHA256,
        "menu_page": {
            "name": "Y2_5_1",
            "offset": f"0x{PAGE_START:x}",
            "length": PAGE_BYTES,
            "sha256": PAGE_SHA256,
        },
        "donor": {
            "name": "1_04_CINE",
            "offset": f"0x{DONOR_START:x}",
            "length": DONOR_BYTES,
            "sha256": DONOR_SHA256,
            "output": "fixed-choice-row.bin",
        },
        "string_pool": {
            "offset": f"0x{POOL_START:x}",
            "length": POOL_BYTES,
            "sha256": POOL_SHA256,
            "output": "ui-strings.bin",
        },
        "page_output": "tools-page.bin",
    }
    encoded = json.dumps(manifest, indent=2) + "\n"
    (output / "manifest.json").write_text(encoded, encoding="utf-8")
    return manifest


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("main", type=Path, help="local fp L 3.02 MAIN image")
    parser.add_argument("output", type=Path, help="new output directory")
    args = parser.parse_args()
    try:
        manifest = extract(args.main, args.output)
    except (OSError, ValueError) as exc:
        parser.exit(1, f"Cannot extract verified menu donor: {exc}\n")
    print(json.dumps(manifest, indent=2))


if __name__ == "__main__":
    main()
