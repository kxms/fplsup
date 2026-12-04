#!/usr/bin/env python3
"""Compile fpSup's pinned lvb_build and record helpers for fp L 3.02."""

import argparse
from hashlib import sha256
from pathlib import Path
import subprocess
import tempfile

from import_jft import UPSTREAM
from prepare_upstream_runtime import PinnedSources
from verify_fpsup_isp import (FIRMWARE_SHA256, FILE_ROUTINES, FP_L_FILE_DELTA,
                              FP_L_FILE_MANAGER, FP_L_SD_VOLUME, FP_CKNEE, FPL_CKNEE, FPL_CLOCK_MS, FPL_LIBRARY_BUSY,
                              FPL_RECORDING, FP_LIBRARY_BUSY, FP_RECORDING, FPL_ROOT,
                              verify_catalogue, verify_cknee_tables, verify_curve_directory,
                              verify_fp_l_ygam_writer, verify_library_busy, verify_recording)


SOURCE_PATH = "fpSup/lut/native/lvb.c"
SOURCE_SHA256 = "d470e2212586cddc6416e560157366ab9b3839d5c478fdf947cf5d5c83274f53"
COLS_PATH = "fpSup/colshare/colshare.c"
COLS_SHA256 = "8543a7a90d51a2b9aa39ceb78eb38f3d94a7a23054ad5b0e71f795e03606a081"
FILE_PATH = "fpSup/loader-v4/sloader4.c"
FILE_SHA256 = "6ccb193052ba27fe224d1b693c7cc42e974d7189fd47f2c6a21001e688cd328c"
LIBRARY_PATH = "fpSup/lut/native/library4.c"
LIBRARY_SHA256 = "4cbff4f5fbf24f0001549f75f35d7e0ff20cab90413a1221d01205146b5cad14"


def upstream_functions(checkout, filename, digest, signatures, constants=(), ygam_stub=False):
    data = PinnedSources(checkout, UPSTREAM).read(filename)
    if sha256(data).hexdigest() != digest:
        raise ValueError(f"Unexpected upstream {filename} contents")
    source = data.decode("utf-8")
    functions = [f"/* From {filename} (GPL-3.0). */"]
    for name in constants:
        line = next(line for line in source.splitlines() if line.split()[:2] == ["#define", name])
        functions.append(line.split("/*", 1)[0].rstrip())
    for signature in signatures:
        start = source.index(signature)
        newline = source.index("\n", start)
        if source[newline - 1] == ";":
            start = source.index(signature, newline)
            newline = source.index("\n", start)
        end = newline if source[start:newline].split("/*", 1)[0].rstrip().endswith("}") else source.index("\n}", start) + 2
        functions.append(source[start:end])
    if ygam_stub:
        anchor = source.index(r'"lvb_ygam_stub:\n"')
        start = source.rindex("__asm__(", 0, anchor)
        close = r'\n");'
        end = source.index(close, anchor) + len(close)
        functions.extend((source[start:end], '__asm__(".arm");'))
    return "\n\n".join(functions) + "\n"


def build(checkout, main, data, destination, colshare=False):
    if destination.exists():
        raise ValueError("Choose a new output path")
    if sha256(main).hexdigest() != FIRMWARE_SHA256:
        raise ValueError("Expected the supported Sigma fp L 3.02 MAIN image")
    directory = verify_curve_directory(main)
    catalogue = verify_catalogue(main, data)
    mapping = {"08": "matrix_2", "10": "matrix_1", "28": "ycmat", "48": "curve_multiplier_keys",
               "50": "ceq", "70": "curve_mode"}
    ygam = verify_fp_l_ygam_writer(main)
    port = [f"#define LVB_CTXBASE {ygam['context_offsets']}u",
            f"#define LVB_P08 {FPL_ROOT + 8:#010x}u"]
    verify_cknee_tables(main, FPL_CKNEE)
    port.append(f"#define LVB_MS {FPL_CLOCK_MS:#010x}u")
    for name, (_, pointer, _, control) in zip(("ACQ", "MON", "MOV"), FPL_CKNEE):
        port.extend((f"#define LVB_KN_{name} {pointer:#010x}u",
                     f"#define LVB_KE_{name} {control:#010x}u"))
    for offset, name in mapping.items():
        table = catalogue[name]
        port.extend((f"#define LVB_T{offset} {table['pointer']}u",
                     f"#define LVB_N{offset} {table['count']}u"))
    with tempfile.TemporaryDirectory() as temp:
        stage = Path(temp)
        (stage / "upstream_lvb_port.h").write_text("\n".join(port) + "\n", encoding="ascii")
        lvb = upstream_functions(
            checkout, SOURCE_PATH, SOURCE_SHA256,
            ("static u32 lvb_rd(", "static void lvb_wr(",
             "static u32 *lvb_slots(", "static void lvb_rec(", "static int lvb_build(",
             "static u32 lvb_fnv(", "static int16_t lvb_s16(", "static u32 lvb_u16(",
             "static u32 lvb_u32(", "static int lvb_jft_in(", "static USED void lvb_ygam_post(",
             "static u32 lvb_kptr(", "static u32 lvb_kstock(", "static u32 lvb_kdesc(",
             "static void lvb_kb(", "static void lvb_kw(", "static void lvb_knee("),
            ("LVB_N", "LVB_R28", "LVB_R50", "JFT_MAGIC", "JFT_BYTES", "JFT_PAY_M1",
             "JFT_PAY_KN", "JFT_JFIT", "LVB_YG_SHADOW", "LVB_KN_MAGIC", "LVB_KN_HOLD"),
            ygam_stub=True)
        for (_, _, original, _), (_, _, port_record, _) in zip(FP_CKNEE, FPL_CKNEE):
            address = f"0x{original:08X}u"
            if lvb.count(address) != 1:
                raise ValueError(f"Unexpected use of CKNEE record {address} in upstream")
            lvb = lvb.replace(address, f"{port_record:#010x}u")
        (stage / "upstream_lvb_functions.h").write_text(lvb, encoding="utf-8")
        source = "upstream_lvb.c"
        if colshare:
            source = "upstream_colshare.c"
            (stage / "upstream_cols_port.h").write_text(
                f"#define ROOT 0xc2f28eccu\n"
                f"#define KEY_MODE {directory['mode_key']}u\n"
                f"#define KEY_CTX0 {directory['context_keys'][0]}u\n"
                f"#define KEY_CTX1 {directory['context_keys'][1]}u\n",
                encoding="ascii")
            verify_recording(main)
            cols = upstream_functions(
                checkout, COLS_PATH, COLS_SHA256,
                ("static int recording(", "static void keys(", "static int rec_has(",
                 "static int rec_holds(", "static void root_write("))
            verify_library_busy(main)
            library = upstream_functions(checkout, LIBRARY_PATH, LIBRARY_SHA256, ("static int library_busy(",))
            for original, port_address in zip((*FP_RECORDING, *FP_LIBRARY_BUSY),
                                              (*FPL_RECORDING, *FPL_LIBRARY_BUSY)):
                address = f"0x{original:08X}u"
                if library.count(address) != 1:
                    raise ValueError(f"Unexpected use of library busy field {address} in upstream")
                library = library.replace(address, f"{port_address:#010x}u")
            for original, port_address in zip(FP_RECORDING, FPL_RECORDING):
                address = f"0x{original:08X}u"
                if cols.count(address) != 1:
                    raise ValueError(f"Unexpected use of recording field {address} in upstream")
                cols = cols.replace(address, f"{port_address:#010x}u")
            (stage / "upstream_cols_functions.h").write_text(cols + library, encoding="utf-8")
        result = stage / "upstream_lvb.o"
        subprocess.run(["clang", "--target=armv7-none-eabi", "-mcpu=cortex-a9", "-marm",
                        "-mfloat-abi=soft", "-mfpu=none", "-ffreestanding", "-fno-builtin",
                        "-fno-strict-aliasing", "-Os", "-Wall", "-Wextra", "-Werror",
                        "-I", str(stage), "-c", str(Path(__file__).with_name(source)),
                        "-o", str(result)], check=True)
        with destination.open("xb") as output:
            output.write(result.read_bytes())


def build_file_reader(checkout, main, destination):
    """Compile fpSup's card read sequence with the verified fp L SD resolver."""
    if sha256(main).hexdigest() != FIRMWARE_SHA256:
        raise ValueError("Expected the supported Sigma fp L 3.02 MAIN image")
    source = upstream_functions(checkout, FILE_PATH, FILE_SHA256,
                                ("static u32 read_file_obj(",), ())
    macros = {"constructor": "f_ctor", "destructor": "f_dtor",
              "open": "f_open", "read": "f_read", "close": "f_close"}
    # Read using the original helper. The port resolves the mounted SD
    # volume and supplies its native object outside the upstream helper.
    native = {name: address + FP_L_FILE_DELTA for name, address, _ in FILE_ROUTINES if name in macros}
    ctor = f"""
#include <stdint.h>
typedef uint32_t u32;
#define FW(at, type) ((type)(uintptr_t)(at))
#define DRIVE_SD 0u
#define f_ctor(o, v) FW({native['constructor']:#x}, void (*)(void *, u32))(o, volume)
#define f_open(o, p) FW({native['open']:#x}, u32 (*)(void *, const char *, u32))(o, p, 1)
#define f_read(o, b, n, a) FW({native['read']:#x}, u32 (*)(void *, void *, u32, u32 *))(o, b, n, a)
#define f_close(o) FW({native['close']:#x}, void (*)(void *))(o)
#define f_dtor(o) FW({native['destructor']:#x}, void (*)(void *, u32))(o, 2)
"""
    signature = "static u32 read_file_obj(void *fo, const char *path, void *buf, u32 want)"
    if source.count(signature) != 1:
        raise ValueError("Unexpected fpSup file read signature")
    source = source.replace(signature, signature[:-1] + ", u32 volume)")
    wrapper = f"""
int fpl_lut_file_read(void *object, const char *path, void *buffer, u32 bytes)
{{
    if (!object || !path || !buffer || !bytes || bytes > 0x7fffffffu)
        return -1;
    const u32 manager = FW({FP_L_FILE_MANAGER:#x}, u32 (*)(void))();
    if (!manager)
        return -1;
    const u32 volume = FW({FP_L_SD_VOLUME:#x}, u32 (*)(u32, u32))(manager, 0);
    if (!volume)
        return -1;
    const u32 received = read_file_obj(object, path, buffer, bytes, volume);
    return received <= bytes ? (int)received : -1;
}}
"""
    with tempfile.TemporaryDirectory() as temp:
        stage = Path(temp)
        file = stage / "upstream_file.c"
        obj = stage / "file.o"
        file.write_text(ctor + source + wrapper, encoding="utf-8")
        subprocess.run(["clang", "--target=armv7-none-eabi", "-mcpu=cortex-a9", "-marm",
                        "-Os", "-ffreestanding", "-fno-builtin", "-Wall", "-Wextra", "-Werror",
                        "-c", str(file), "-o", str(obj)], check=True)
        with destination.open("xb") as output:
            output.write(obj.read_bytes())


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("fpsup", type=Path, help="fpSup checkout containing the pinned commit")
    parser.add_argument("fp_l_main", type=Path)
    parser.add_argument("fp_l_data", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--colshare", action="store_true", help="Build the upstream COL-Share table publisher")
    args = parser.parse_args()
    try:
        build(args.fpsup, args.fp_l_main.read_bytes(), args.fp_l_data.read_bytes(), args.output, args.colshare)
    except (OSError, ValueError, subprocess.CalledProcessError) as exc:
        parser.exit(1, f"Cannot build upstream LUT table engine: {exc}\n")


if __name__ == "__main__":
    main()
