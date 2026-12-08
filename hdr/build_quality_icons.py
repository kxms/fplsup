#!/usr/bin/env python3
"""Build the HDR quality labels with fpSup's NBR and XCI writers."""

import argparse
from pathlib import Path
import sys


def build(tools, output):
    sys.path.insert(0, str(tools))
    from nbr import Resource, build as pack, inspect
    from xci import decode, encode, text_tile

    resources = []
    for display, width, height, cap in (("QS", 168, 102, 38), ("LV", 118, 35, 21)):
        for suffix, text in (("DNG", "DNG+H"), ("JPEG", "HDR")):
            name = f"fpl_hdr_{display.lower()}_{suffix.lower()}"
            tile = encode(*text_tile(text, w=width, h=height, cap=cap))
            w, h, luma, alpha = decode(tile)
            if (w, h) != (width, height) or luma.shape != alpha.shape or not alpha.any():
                raise ValueError(f"Incorrect XCI round trip for {name}")
            resources.append(Resource(name, f"{name}.xci", tile))

    data = pack(resources)
    if {item["name"] for item in inspect(data)["resources"]} != {r.name for r in resources}:
        raise ValueError("The NBR registry does not match the HDR label names")
    with output.open("xb") as stream:
        stream.write(data)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("tools", type=Path, help="Pinned fpSup research/ui/tools directory")
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    build(args.tools, args.output)
