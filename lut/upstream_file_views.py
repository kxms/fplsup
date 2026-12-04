"""Adapt fpSup's shared file-view handler to the fp L 3.02 return address."""

from hashlib import sha256
from pathlib import Path
import struct
import subprocess
import tempfile

if __package__:
    from .build_color_menu import FIRMWARE_SHA256, MAIN_BASE, MODELS, build_models
    from .import_jft import UPSTREAM
else:
    from build_color_menu import FIRMWARE_SHA256, MAIN_BASE, MODELS, build_models
    from import_jft import UPSTREAM


SOURCE = "fpSup/uishare/fv_handler.S"
SOURCE_SHA256 = "ca3a8844aeb31297e1369c863565ba8746bd093fa92fdbfda42c4792a18c3f0c"
SITE = 0xc05e1dcc
STOCK = bytes.fromhex("40186860")
# The complete load, add, store and following size load/store agree on both cameras.
SIGNATURE = bytes.fromhex("d4f8b4104018686000982860")
TILE_OFFSET, TILE_BYTES = 0x14fba04, 750
TILE_SHA256 = "7c0cddbe72b1d7de7af76839665f40a1cf45e74067aea639cc9735e4e57d85db"


def validate_color_tile(firmware, tile):
    if (sha256(firmware[TILE_OFFSET:TILE_OFFSET + TILE_BYTES]).hexdigest() != TILE_SHA256 or
        len(tile) < 55 or len(tile) > 13312 or tile[:4] != b"XC\0\0" or
        struct.unpack_from("<2H", tile, 8) != (86, 74) or
        struct.unpack_from("<I", tile, 4)[0] + 32 != len(tile)):
        raise ValueError("Expected the verified fp L donor and a native 86 by 74 COLOR tile")


def source_for(checkout, firmware, resident=False, tile=None):
    if tile is not None and not resident:
        raise ValueError("COLOR tiles require resident-owned file-view storage")
    if (sha256(firmware).hexdigest() != FIRMWARE_SHA256 or
            firmware.find(SIGNATURE) != SITE - MAIN_BASE - 4 or firmware.count(SIGNATURE) != 1):
        raise ValueError("Expected the unique fp L 3.02 file-view address and size writes")
    source = subprocess.check_output(["git", "-C", str(checkout), "show", f"{UPSTREAM}:{SOURCE}"])
    original = b".word   0xC05E5BF1"
    if sha256(source).hexdigest() != SOURCE_SHA256 or source.count(original) != 1:
        raise ValueError("Unexpected fpSup file-view handler")
    if not resident:
        return source.replace(original, f".word   {SITE + 5:#010x}".encode("ascii"))
    # The absolute Thumb entry also covers the size load/store. Replay those
    # two operations in an ARM continuation before returning to stock Thumb.
    source = source.replace(original, b".word   fpl_fv_continue")
    source = source.replace(b".word   0                       @ filled in by ui_apply",
                            b".word   fpl_fv_table")
    if tile is not None:
        validate_color_tile(firmware, tile)
    adapter = f"""
.p2align 2
.global fpl_fv_continue
fpl_fv_continue:
    ldr r0, [sp]
    str r0, [r5]
    ldr pc, 1f
1:  .word {SITE + 9:#010x}

.data
.p2align 2
.global fpl_fv_table
fpl_fv_table:
    .word 0x56465346, 1, 0, {len(MODELS) + int(tile is not None)}
"""
    models = build_models(firmware, "set_flash_2" if tile is not None else "set_common_1")
    records, copies = [], []
    for index, (name, offset, _, _) in enumerate(MODELS):
        data = models[f"{name}.cvm"]
        label = f".Lcolor_model_{index}"
        records.append(f"    .word {MAIN_BASE + offset:#010x}, {label}, {len(data)}")
        copies.extend((".p2align 2", f"{label}:"))
        for row in range(0, len(data), 16):
            copies.append("    .byte " + ", ".join(str(value) for value in data[row:row + 16]))
    if tile is not None:
        records.append(f"    .word {MAIN_BASE + TILE_OFFSET:#010x}, .Lcolor_tile, {len(tile)}")
        copies.extend((".p2align 2", ".Lcolor_tile:"))
        for row in range(0, len(tile), 16):
            copies.append("    .byte " + ", ".join(str(value) for value in tile[row:row + 16]))
    return source + ("\n".join([adapter, *records, *copies]) + "\n").encode("ascii")


def build(checkout, firmware, destination):
    with tempfile.TemporaryDirectory() as temp:
        assembly = Path(temp) / "fv_handler.S"
        assembly.write_bytes(source_for(checkout, firmware))
        subprocess.run(["clang", "--target=armv7-none-eabi", "-mcpu=cortex-a9",
                        "-c", str(assembly), "-o", str(destination)], check=True)


def thumb_branch(source, target):
    offset = target - source - 4
    if offset & 1 or not -(1 << 24) <= offset < (1 << 24):
        raise ValueError("File-view veneer outside Thumb B.W range")
    sign = (offset >> 24) & 1
    j1 = 1 ^ sign ^ ((offset >> 23) & 1)
    j2 = 1 ^ sign ^ ((offset >> 22) & 1)
    return struct.pack("<2H", 0xf000 | sign << 10 | (offset >> 12 & 0x3ff),
                       0x9000 | j1 << 13 | j2 << 11 | (offset >> 1 & 0x7ff))


def replay(camera, call, firmware, scratch, view, entry, *, program=None, head=None, resident_table=None,
           tile=None):
    """Enter through the stock Thumb constructor and execute fpSup's ARM handler."""
    from unicorn import UC_HOOK_CODE
    from unicorn.arm_const import UC_ARM_REG_LR, UC_ARM_REG_PC, UC_ARM_REG_R0, UC_ARM_REG_R2

    veneer, payload = 0xc0c00000, 0x22000000
    camera.mem_map(payload, 4096)
    if resident_table is None:
        page = head & ~4095
        table = payload
        camera.mem_map(page, 4096)
        camera.mem_write(head, program)
        camera.mem_write(head + 8, struct.pack("<I", table))
    else:
        table = resident_table
        if bytes(camera.mem_read(table, 16)) != struct.pack("<4I", 0x56465346, 1, 0, len(MODELS) + int(tile is not None)):
            raise ValueError("Resident file-view table must start disabled")
    models = build_models(firmware, "set_flash_2" if tile is not None else "set_common_1")
    records, fixtures = [], []
    destination = payload + 0x100
    for index, (name, offset, size, _) in enumerate(MODELS):
        model = models[f"{name}.cvm"]
        if resident_table is None:
            camera.mem_write(destination, model)
            records.append((MAIN_BASE + offset, destination, len(model)))
            fixtures.append((offset, size, destination, model))
            destination += len(model)
        else:
            stock, copy, length = struct.unpack("<3I", camera.mem_read(table + 16 + 12 * index, 12))
            if (stock, length) != (MAIN_BASE + offset, len(model)):
                raise ValueError("Resident model link does not match the stock pointer and copy length")
            fixtures.append((offset, size, copy, model))
    if tile is not None:
        validate_color_tile(firmware, tile)
        if resident_table is None:
            raise ValueError("COLOR tile replay requires the resident file table")
        stock, copy, length = struct.unpack("<3I", camera.mem_read(table + 16 + 12 * len(MODELS), 12))
        if (stock, length) != (MAIN_BASE + TILE_OFFSET, len(tile)):
            raise ValueError("Resident COLOR tile entry does not match its donor")
        fixtures.append((TILE_OFFSET, TILE_BYTES, copy, tile))
    if resident_table is None:
        camera.mem_write(table, struct.pack("<4I", 0x56465346, 1, 0, len(records)) +
                         b"".join(struct.pack("<3I", *record) for record in records))
    reader = scratch + 0x900
    camera.mem_write(reader + 0xb4, struct.pack("<I", MAIN_BASE))
    selected = [0, 0]

    def lookup(uc, _address, _size, _context):
        uc.mem_write(uc.reg_read(UC_ARM_REG_R2), struct.pack("<I", selected[1]))
        uc.reg_write(UC_ARM_REG_R0, selected[0])
        uc.reg_write(UC_ARM_REG_PC, uc.reg_read(UC_ARM_REG_LR))

    original = bytes(camera.mem_read(veneer, 8))
    hook = camera.hook_add(UC_HOOK_CODE, lookup, begin=0xc05e4f30, end=0xc05e4f30)
    displaced = len(STOCK) if resident_table is None else 8
    original_site = bytes(camera.mem_read(SITE, displaced))
    if resident_table is None:
        camera.mem_write(veneer, struct.pack("<2I", 0xf000f8df, entry))
        camera.mem_write(SITE, thumb_branch(SITE, veneer))
    else:
        camera.mem_write(SITE, struct.pack("<2I", 0xf000f8df, entry))
    camera.ctl_remove_cache(SITE & ~15, SITE + 16)
    try:
        def open_view(offset, size, pointer, expected_size):
            selected[:] = offset, size
            if (call(0xc05e1d99, view, scratch, reader, count=10000) != 1 or
                    bytes(camera.mem_read(view, 16)) !=
                    struct.pack("<4I", expected_size, pointer, 0, 0xc2e0ff8c)):
                raise ValueError("fpSup handler did not preserve the native file-view ABI")
            if call(0xc05e1de9, view, reader) != 1 or camera.mem_read(view + 4, 4) != bytes(4):
                raise ValueError("The stock close failed after fpSup file redirection")

        offset, size = fixtures[0][:2]
        open_view(offset, size, MAIN_BASE + offset, size)
        camera.mem_write(table + 8, struct.pack("<I", len(fixtures)))
        for offset, size, pointer, model in fixtures:
            open_view(offset, size, pointer, len(model))
            if bytes(camera.mem_read(pointer, len(model))) != model:
                raise ValueError("fpSup redirected the COLOR constructor to an incorrect model")
        offset, size = fixtures[0][:2]
        open_view(offset + 4, size - 4, MAIN_BASE + offset + 4, size - 4)
        camera.mem_write(table + 8, bytes(4))
        open_view(offset, size, MAIN_BASE + offset, size)
    finally:
        camera.mem_write(SITE, original_site)
        if resident_table is None:
            camera.mem_write(veneer, original)
            camera.mem_unmap(page, 4096)
        else:
            camera.mem_write(table + 8, bytes(4))
        camera.ctl_remove_cache(SITE & ~15, SITE + 16)
        camera.hook_del(hook)
        camera.mem_unmap(payload, 4096)
