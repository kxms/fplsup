"""Build one standalone feature BIN from a module folder.

usage: python3 features/build_standalone.py MODULE_FOLDER OUTPUT.BIN
The folder holds entry.S and module.c; see features/standalone.h.
"""
from pathlib import Path
import re
import struct
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parent
sys.path.insert(0, str(ROOT.parent / "display"))
from arm_link import link  # noqa: E402
from build_screenflip import seal  # noqa: E402

FLAGS = ["--target=arm-none-eabi", "-mcpu=cortex-a7", "-marm", "-mfpu=vfpv4-d16", "-mfloat-abi=softfp",
         "-ffreestanding", "-fno-builtin", "-fropi", "-mno-movt", "-fno-math-errno", "-std=c11",
         "-Wall", "-Wextra", "-Werror", "-Wno-unused-command-line-argument"]


def build(folder, compiler="clang"):
    """Returns the sealed file, the link result and the size of the module's state.
    A module that would not fit otherwise says "build: -Os" or "build: -Oz" at its top.
    One whose own functions the camera calls says "build: -mstackrealign": the firmware
    keeps the stack aligned to 4 bytes only, the compiler counts on 8."""
    folder = Path(folder)
    wanted = " ".join(re.findall(r"/\* build: ([^*]+) \*/", (folder / "module.c").read_text())).split()
    if set(wanted) - {"-Os", "-Oz", "-mstackrealign"}:
        raise ValueError(f"Unknown build option in {folder}")
    optimize = ([o for o in wanted if o.startswith("-O")] or ["-O2"]) + [o for o in wanted if o == "-mstackrealign"]
    with tempfile.TemporaryDirectory() as tmp:
        objects = []
        for name in ("entry.S", "module.c"):
            out = Path(tmp) / (name + ".o")
            subprocess.run([compiler, *FLAGS, *optimize, "-I", str(ROOT), "-c", str(folder / name), "-o", str(out)], check=True)
            objects.append(out)
        # The kernel saves d0-d15 only, so the upper half must stay unused.
        for obj in objects:
            text = subprocess.run(["xcrun", "llvm-objdump", "-d", "--mattr=+neon", "--no-show-raw-insn", str(obj)],
                                  check=True, capture_output=True, text=True).stdout
            text = re.sub(r"(?m)^\s*[0-9a-f]+:", "", text)  # addresses look like registers
            used = [int(n) for n in re.findall(r"\bd(\d+)\b", text)] + \
                   [2 * int(n) + 1 for n in re.findall(r"\bq(\d+)\b", text)]
            if max(used, default=0) > 15:
                raise ValueError(f"{obj.name}: vector register d{max(used)}")
        image, meta = link(objects, relocations=True)
    if [r for r in meta["relocations"] if r["movable"] and r["type"] not in (3, 28, 29)]:
        raise ValueError("Image must be position independent")
    if image[:4] != b"FSB4":
        raise ValueError("Header must come first")
    state = struct.unpack_from("<I", image, meta["exports"]["fpl_state_bytes"])[0]
    size = len(image) + 12
    block = (((size + 63) & ~63) + state + 63) & ~63
    if block > 65536:
        raise ValueError(f"Block is {block} bytes")
    image = bytearray(image)
    struct.pack_into("<2I", image, 8, size, block)
    return seal(image), meta, state


if __name__ == "__main__":
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    data, meta, state = build(sys.argv[1])
    out = Path(sys.argv[2])
    out.parent.mkdir(parents=True, exist_ok=True)
    out.write_bytes(data)
    print(f"{out.name} {len(data)} bytes, block {struct.unpack_from('<I', data, 12)[0]}, state {state}")
