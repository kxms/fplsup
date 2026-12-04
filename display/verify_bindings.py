#!/usr/bin/env python3
"""Locate fp L display and input counterparts in two local firmware images."""

import argparse
from hashlib import sha256
import json
from pathlib import Path
import struct

BASE = 0xc0000000
FP_HASH = "aaa5208a028d9c4aebb9cc8614add723d456e96b2a95914f433079954320e622"
FPL_HASH = "fb8c20968e01ff9d8edf5f3e3f681c7341958048a004e717092c75e11106d4b9"
FP_CALLS = {"picture_callback": 0xc02e828c, "display_constructor_call": 0xc0303fbc,
            "gui_constructor_call": 0xc055f168}
FP_HANDLERS = {"display_text": (0xc03e4620, 0x174), "display_osd": (0xc03e3d00, 0x190)}
FP_SCREENFLIP_RELAYOUT = 0xc02e4420
FP_SLOTS = {
    "TouchOperationObserver": (0xc0cfccd8, 1),
    "DeviceOperationObserver": (0xc0cfd558, 1),
    "DisplayOsdFrameBufferCore": (0xc2ef6288, 3),
}
FPL_DISPLAY_METHODS = {
    "picture_geometry": (0xc0b88e98, 7, 0xc02fa168, (0xe92d41f0, 0xe24dd09c)),
    "picture_bypass": (0xc0b899e4, 7, 0xc02fada8, (0xe52d4004, 0xe1a0c000)),
}


def load(path, digest, model):
    image = path.read_bytes()
    if sha256(image).hexdigest() != digest:
        raise ValueError(f"Expected the exact {model} MAIN image")
    return image


def words(image, address, count):
    if address < BASE:
        raise ValueError("Invalid firmware address")
    return struct.unpack_from(f"<{count}I", image, address - BASE)


def matches(image, needle):
    position = image.find(needle)
    while position != -1:
        yield position + BASE
        position = image.find(needle, position + 1)


def word_references(image, value):
    return (address for address in matches(image, struct.pack("<I", value)) if address % 4 == 0)


def instruction_mask(word):
    if word & 0x0e000000 == 0x0a000000:  # B and BL
        return 0xff000000
    if word & 0x0ff00000 in (0x03000000, 0x03400000):  # MOVW and MOVT
        return 0xfff0f000
    if word & 0x0f7f0000 == 0x051f0000:  # PC-relative LDR
        return 0xfffff000
    return 0xffffffff


def same_instructions(source, target):
    return all((first ^ second) & instruction_mask(first) == 0
               for first, second in zip(source, target, strict=True))


def match_call(fp, fpl, site):
    preceding = 6
    source = words(fp, site - 4 * preceding, 32)
    anchors = [(fpl.count(struct.pack("<I", word)), index, word)
               for index, word in enumerate(source) if instruction_mask(word) == 0xffffffff]
    _, index, anchor = min(anchors)
    candidates = []
    for hit in word_references(fpl, anchor):
        start = hit - 4 * index
        if BASE <= start <= BASE + len(fpl) - 4 * len(source):
            if same_instructions(source, words(fpl, start, len(source))):
                candidates.append(start + 4 * preceding)
    if len(candidates) != 1:
        raise ValueError(f"Expected one fp L call site for fp {site:#010x}")
    return candidates[0]


def match_slot(fp, fpl, name, fp_table, slot):
    fp_method, = words(fp, fp_table + 4 * slot, 1)
    source = words(fp, fp_method, 16)
    candidates = []
    for type_name in matches(fpl, name.encode("ascii") + b"\0"):
        for type_name_ref in word_references(fpl, type_name):
            for typeinfo_ref in word_references(fpl, type_name_ref - 4):
                if typeinfo_ref < BASE + 4 or words(fpl, typeinfo_ref - 4, 1) != (0,):
                    continue
                address = typeinfo_ref + 4 + 4 * slot
                if address > BASE + len(fpl) - 4:
                    continue
                method, = words(fpl, address, 1)
                if BASE <= method <= BASE + len(fpl) - 64:
                    if same_instructions(source, words(fpl, method, len(source))):
                        candidates.append((address, method))
    if len(candidates) != 1:
        raise ValueError(f"Expected one fp L virtual method for {name}")
    return candidates[0]


def match_handler(fp, fpl, address, size):
    candidate = match_call(fp, fpl, address + 24) - 24
    if not same_instructions(words(fp, address, size // 4), words(fpl, candidate, size // 4)):
        raise ValueError("Native display handler body differs beyond relocatable instructions")
    return candidate


def verify_display_methods(fpl):
    if (words(fpl, 0xc02ec368, 4) != (0xe1a0100d, 0xe1a00005, 0xe3a02000, 0xeb000371) or
            words(fpl, 0xc02ed140, 6) != (0xe92d48f0, 0xe24dd014, 0xe1a05000,
                                         0xe1a06001, 0xe1a07002, 0xebfff31b)):
        raise ValueError("Unexpected fp L picture dispatcher handoff")
    result = {}
    for name, (table, slot, expected, prologue) in FPL_DISPLAY_METHODS.items():
        actual, = words(fpl, table + 4 * slot, 1)
        if actual != expected or words(fpl, actual, len(prologue)) != prologue:
            raise ValueError(f"Unexpected fp L display method: {name}")
        result[name] = {"vtable": f"{table:#010x}", "slot": slot,
                        "target": f"{actual:#010x}",
                        "entry_words": [f"{word:#010x}" for word in prologue]}
    return result


def verify_picture_consumer(fpl):
    # The native handler passes two different parts of the same message to
    # the layer setup and picture driver before caching accepted submissions.
    if words(fpl, 0xc02eacb0, 7) != (0xe5942000, 0xe3040928, 0xe34c0343, 0xe28510b0,
                                      0xeb000396, 0xe1a00004, 0xfaf7ee00):
        raise ValueError("Unexpected fp L picture consumer arguments")
    return {"handler": "0xc02eac28", "layer_setup": "0xc02ebb20",
            "layer_setup_message_offset": 0xb0, "picture_driver": "0xc00e64d1",
            "picture_descriptor_message_offset": 8}


def verify_screenflip_relayout(fp, fpl):
    target = match_handler(fp, fpl, FP_SCREENFLIP_RELAYOUT, 0x44)
    if (words(fpl, target + 0x1c, 2) != (0xe3a02004, 0xe5812004) or
            words(fpl, target + 0x28, 2) != (0xe1a0100d, 0xeb000793) or
            target + 0x2c + 8 + 4 * 0x793 != 0xc02ea2e8):
        raise ValueError("Unexpected fp L ScreenFlip relayout message")
    return {"target": f"{target:#010x}", "message_type": 4, "queue_submit": "0xc02ea2e8"}


def verify_touch_rotation(fp, fpl):
    constructor = words(fpl, 0xc0441658, 35)
    if (not same_instructions(words(fp, 0xc04453f8, 35), constructor) or
            (constructor[1], constructor[3], constructor[28], constructor[29]) !=
            (0xe3004790, 0xe34c4376, 0xe284001c, 0xeb00002b) or
            words(fpl, 0xc04417a8, 3) != (0xe30ec65c, 0xe34cc0cc, 0xe584c084)):
        raise ValueError("Unexpected fp L touch object construction")
    transform = words(fpl, 0xc0441d78, 31)
    if (transform != words(fp, 0xc0445b18, 31) or
            transform[:2] != (0xe5952080, 0xe3520001)):
        raise ValueError("Unexpected fp L touch rotation transform")
    return {"flag": "0xc376082c", "class_field": "0xc3760830", "class_table": "0xc0cce65c"}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("fp_main", type=Path, help="Local Sigma fp 5.02 MAIN image")
    parser.add_argument("fp_l_main", type=Path, help="Local Sigma fp L 3.02 MAIN image")
    args = parser.parse_args()
    try:
        fp = load(args.fp_main, FP_HASH, "Sigma fp 5.02")
        fpl = load(args.fp_l_main, FPL_HASH, "Sigma fp L 3.02")
        calls = {name: f"{match_call(fp, fpl, site):#010x}" for name, site in FP_CALLS.items()}
        handlers = {name: f"{match_handler(fp, fpl, address, size):#010x}"
                    for name, (address, size) in FP_HANDLERS.items()}
        methods = {}
        for name, (table, slot) in FP_SLOTS.items():
            address, target = match_slot(fp, fpl, name, table, slot)
            methods[name] = {"slot": f"{address:#010x}", "target": f"{target:#010x}"}
        print(json.dumps({"firmware": "Sigma fp L 3.02", "calls": calls, "handlers": handlers,
                          "methods": methods,
                          "display_methods": verify_display_methods(fpl),
                          "picture_consumer": verify_picture_consumer(fpl),
                          "screenflip_relayout": verify_screenflip_relayout(fp, fpl),
                          "touch_rotation": verify_touch_rotation(fp, fpl),
                          "verification": "offline comparison"}, indent=2))
    except (OSError, ValueError, struct.error) as exc:
        parser.exit(1, f"Cannot verify display bindings: {exc}\n")


if __name__ == "__main__":
    main()
