"""Add independent photo options to an existing composer, reusing its two published LUT pairs."""
import argparse
import json
from pathlib import Path
from build_dynamic import Catalog

from build_preview import (DISPLAY_ROWS, LUT_FILES, card_members, digest,
                           add_recipes)


def add_packages(site, build, menu, icons, features):
    catalog = Catalog(site)
    info = json.loads((build / "card/resident-build/build.json").read_text())
    if info.get("photo_features") != features:
        raise ValueError("Selected photo features differ from the compiled package")
    display = build / "display"
    rows = json.loads((display / "build.json").read_text())["menu_assets"]["rows"]
    tools = [name for name, row in DISPLAY_ROWS.items() if row in rows]
    if len(tools) != len(rows):
        raise ValueError("Unknown Tools row")
    if set(tools) != set(DISPLAY_ROWS):
        raise ValueError("Use the full dynamic Tools page")
    update = card_members(build / "card", "both", False, display / "display.fpm",
                          build / "capture/fpl_hdr.fpm", menu, icons, True)
    home = "SD/fpSup/UI/FPSUP.BIN"
    if digest(update[home]) != "624a22d3828707e8c39cbf9aa560da911d6b95f5778ca66789b7a22f6e4d94a4":
        raise ValueError("The photo build requires the grouped HDR and Hybrid Zoom menus")
    from features.build_menu_page import File, add_page
    update[home] = add_page(File(update[home])).build()
    profiles = {}
    for profile in ("lut", "lut-adjustments"):
        base = catalog.read(f"both-{profile}-desqueeze-zoom-flip")
        if digest(base[home]) != "19ea6cd0d7f5acd2f2227b2350223185e4d7a477ba648cf8ce1e082c530c670f":
            raise ValueError("Unexpected LUT home version")
        profiles[profile] = {f"SD/{path}": base[f"SD/{path}"] for path in sorted(LUT_FILES)}
    add_recipes(catalog, update, "both", profiles, photo=features)
    catalog.save()


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("site", "build", "menu", "icons"):
        parser.add_argument(name, type=Path)
    parser.add_argument("features", choices=("hdr", "hybrid", "both"))
    add_packages(**vars(parser.parse_args()))
