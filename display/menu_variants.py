"""Forward-only edits from a selected Tools page to any of its subsets."""
import struct


def edits(page, target):
    # Only copy from bytes at or ahead of the write cursor. This lets the
    # camera compact the page once before publication without a second arena.
    result = bytearray()
    pos = start = shift = 0
    while pos < len(target):
        key = target[pos:pos+32]
        src = pos + shift
        if not page.startswith(key, src):
            src = page.find(key, pos)
        if src < 0:
            pos += 1
            continue
        if pos > start:
            result.extend(struct.pack('<II', 0xffffffff, pos-start))
            result.extend(target[start:pos])
        shift = src - pos
        end = pos + len(key)
        while end < len(target) and end+shift < len(page) and page[end+shift] == target[end]:
            end += 1
        result.extend(struct.pack('<II', src, end-pos))
        pos = start = end
    if start < pos:
        result.extend(struct.pack('<II', 0xffffffff, pos-start))
        result.extend(target[start:])
    return result


def encode(page, variants):
    data = bytearray(8*8)
    for mask, target in variants.items():
        struct.pack_into('<II', data, mask*8, len(data), len(target))
        if page != target:
            data.extend(edits(page, target))
    return data
