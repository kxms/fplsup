"""Link freestanding ARM ELF objects for the preview emulator."""

from pathlib import Path
import struct


BASE = 0x10000000


def word(data, offset):
    return struct.unpack_from("<I", data, offset)[0]


def string(data, offset):
    return data[offset:data.index(0, offset)].decode("ascii")


def read_object(path):
    data = Path(path).read_bytes()
    if data[:7] != b"\x7fELF\x01\x01\x01" or struct.unpack_from("<2H", data, 16) != (1, 40):
        raise ValueError("Expected a little-endian ARM ELF32 relocatable object")
    table = word(data, 32)
    stride, count, names_index = struct.unpack_from("<3H", data, 46)
    if stride != 40:
        raise ValueError("Unexpected ELF section header size")
    sections = [struct.unpack_from("<10I", data, table + i * stride) for i in range(count)]
    names = sections[names_index]
    names_data = data[names[4]:names[4] + names[5]]
    symbols = {}
    for index, section in enumerate(sections):
        if section[1] != 2:
            continue
        if section[9] != 16:
            raise ValueError("Unexpected ELF symbol size")
        strings = sections[section[6]]
        strings_data = data[strings[4]:strings[4] + strings[5]]
        entries = []
        for offset in range(section[4], section[4] + section[5], 16):
            name, value, _, info, _, owner = struct.unpack_from("<IIIBBH", data, offset)
            entries.append((string(strings_data, name), value, info, owner))
        symbols[index] = entries
    return {
        "data": data, "sections": sections, "symbols": symbols, "addresses": {},
        "names": [string(names_data, section[0]) for section in sections],
    }


def link(paths, *, relocations=False):
    objects = [read_object(path) for path in paths]
    program = bytearray()
    globals_ = {}
    movable_globals = {}
    fixups = []
    for obj in objects:
        for index, section in enumerate(obj["sections"]):
            if not section[2] & 2:
                continue
            if obj["names"][index].startswith(".ARM."):
                continue
            if section[1] not in (1, 8):
                raise ValueError("Unsupported allocated section")
            alignment = max(4, section[8])
            if alignment & (alignment - 1):
                raise ValueError("Invalid ELF alignment")
            program.extend(bytes((-len(program)) % alignment))
            obj["addresses"][index] = BASE + len(program)
            if section[1] == 8:
                program.extend(bytes(section[5]))
            else:
                content = obj["data"][section[4]:section[4] + section[5]]
                if len(content) != section[5]:
                    raise ValueError("Truncated allocated section")
                program.extend(content)
        for entries in obj["symbols"].values():
            for name, value, info, owner in entries:
                if not name or not info >> 4 or not owner:
                    continue
                if owner == 0xfff1:
                    address = value
                elif owner in obj["addresses"]:
                    address = obj["addresses"][owner] + value
                else:
                    continue
                if name in globals_:
                    raise ValueError(f"Duplicate symbol {name}")
                globals_[name] = address
                movable_globals[name] = owner != 0xfff1

    def resolve(obj, symbol):
        name, value, _, owner = symbol
        if owner == 0:
            if name not in globals_:
                raise ValueError(f"Undefined symbol {name}")
            return globals_[name]
        if owner == 0xfff1:
            return value
        return obj["addresses"][owner] + value

    for obj in objects:
        for section in obj["sections"]:
            if section[1] != 9 or section[7] not in obj["addresses"]:
                continue
            if section[9] != 8:
                raise ValueError("Unexpected relocation size")
            for offset in range(section[4], section[4] + section[5], 8):
                displacement, info = struct.unpack_from("<2I", obj["data"], offset)
                kind = info & 255
                symbol = obj["symbols"][section[6]][info >> 8]
                target = resolve(obj, symbol)
                place = obj["addresses"][section[7]] + displacement
                position = place - BASE
                if displacement + 4 > obj["sections"][section[7]][5]:
                    raise ValueError("Relocation exceeds its section")
                instruction = word(program, position)
                value = target
                movable = movable_globals[symbol[0]] if symbol[3] == 0 else symbol[3] != 0xfff1
                if kind == 2:
                    instruction += target
                    value = instruction
                elif kind == 3:
                    instruction += target - place
                elif kind in (28, 29):
                    if instruction & 0x0e000000 != 0x0a000000 or target & 3:
                        raise ValueError(f"Expected an aligned ARM branch: {symbol[0]} "
                                         f"target={target:#x} place={place:#x}")
                    addend = (instruction & 0xffffff) << 2
                    if addend & 0x2000000:
                        addend -= 0x4000000
                    distance = target + addend - place
                    if distance % 4 or not -0x2000000 <= distance < 0x2000000:
                        raise ValueError("ARM branch is out of range")
                    instruction = (instruction & 0xff000000) | ((distance >> 2) & 0xffffff)
                elif kind in (43, 44):
                    addend = ((instruction >> 4) & 0xf000) | (instruction & 0xfff)
                    if addend >= 0x8000:
                        addend -= 0x10000
                    value = target + addend
                    half = value & 0xffff if kind == 43 else (value >> 16) & 0xffff
                    instruction = (instruction & ~0xf0fff) | ((half & 0xf000) << 4) | (half & 0xfff)
                else:
                    raise ValueError(f"Unsupported ARM relocation {kind}")
                struct.pack_into("<I", program, position, instruction & 0xffffffff)
                if relocations:
                    fixups.append({"offset": position, "type": kind,
                                   "target_offset": target - BASE,
                                   "value": value & 0xffffffff, "movable": movable})
    metadata = {
        "base": BASE,
        "exports": {name: address - BASE for name, address in globals_.items()},
    }
    if relocations:
        # The native loader consumes the image as words before the fixup list.
        program.extend(bytes(-len(program) % 4))
        metadata.update(bytes=len(program), relocations=fixups)
    return bytes(program), metadata
