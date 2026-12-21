from pathlib import Path
import subprocess
import tempfile
import struct
import zlib
if __package__:
    from .arm_link import read_object
else:
    from arm_link import read_object


def screenflip(compiler="clang"):
    with tempfile.TemporaryDirectory() as tmp:
        obj = Path(tmp) / "flip.o"
        subprocess.run([compiler, "--target=arm-none-eabi", "-mcpu=cortex-a9", "-mthumb",
                        "-c", str(Path(__file__).with_name("ScreenFlip.S")), "-o", obj], check=True)
        elf = read_object(obj)
        if any(s[1] in (4, 9) and s[5] for s in elf["sections"]):
            raise ValueError("ScreenFlip must be position independent")
        section = elf["sections"][elf["names"].index(".text")]
        data = elf["data"][section[4]:section[4]+section[5]]
        if len(data) > 256 or struct.unpack_from("<4s4I4s",data) != (b"FSB4",48,len(data),256,49,b"FLIP"):
            raise ValueError("Unexpected ScreenFlip layout")
        return data


def seal(image):
    # Self-contained target and ABI trailer. CRC detects corruption, not authorship.
    data = bytearray(image)
    data.extend(b"FPL302V1")
    struct.pack_into("<I", data, 8, len(data)+4)
    if len(data)+4 > struct.unpack_from("<I",data,12)[0]:
        raise ValueError("Missing space for target trailer")
    return bytes(data) + struct.pack("<I", zlib.crc32(data))


FEATURES = {"ScreenFlip": "FLIP", "TapZoom": "TAPZ", "Desqueeze": "DSQZ",
            "HDR": "HDR4", "HybridZoom": "HYBZ"}


def build_features(compiler="clang"):
    images = {"ScreenFlip": screenflip(compiler)}
    root = Path(__file__).resolve().parent
    template = (root / "ScreenFlip.S").read_text().split("\npolicy:")[0]
    with tempfile.TemporaryDirectory() as tmp:
        work = Path(tmp)
        for name, sid in list(FEATURES.items())[1:]:
            obj = work / "policy.o"
            flags = [compiler, "--target=arm-none-eabi", "-mcpu=cortex-a9", "-mthumb"]
            subprocess.run([*flags, "-mfloat-abi=softfp", "-mfpu=vfpv3-d16", "-O2",
                            "-ffreestanding", "-fno-builtin", "-c", root.parent / "features" / (name+".c"),
                            "-o", obj], check=True)
            elf = read_object(obj)
            idx = elf["names"].index(".text")
            if any(s[1] in (4,9) and s[7] == idx and s[5] for s in elf["sections"]):
                raise ValueError(f"{name}: policy must have no external references")
            symbols = [v for table in elf["symbols"].values() for _,v,kind,owner in table
                       if kind == 18 and owner == idx]
            if symbols != [1]:
                raise ValueError(f"{name}: expected a single Thumb entry at offset zero")
            section = elf["sections"][idx]
            (work / "policy.raw").write_bytes(elf["data"][section[4]:section[4]+section[5]])
            asm = template.replace('"FLIP"', '"'+sid+'"').replace('256, entry', '1024, entry')
            asm += '\n.balign 8\npolicy: .incbin "policy.raw"\nname: .asciz "' + name + '"\n.balign 4\nend:\n'
            (work / "module.S").write_text(asm)
            subprocess.run([*flags, "-c", "module.S", "-o", "module.o"], cwd=work, check=True)
            elf = read_object(work / "module.o")
            section = elf["sections"][elf["names"].index(".text")]
            data = elf["data"][section[4]:section[4]+section[5]]
            if len(data)>1024 or struct.unpack_from("<4s4I4s",data)!=(b"FSB4",48,len(data),1024,49,sid.encode()):
                raise ValueError(name)
            images[name] = data
    return {name: seal(image) for name, image in images.items()}


if __name__ == "__main__":
    import sys
    Path(sys.argv[1]).write_bytes(seal(screenflip()))
