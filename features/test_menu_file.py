"""The page file with the settings page: nothing lost, nothing out of step.

usage: test_menu_file.py FPSUP.BIN    the file build_menu_page.py starts from
"""
from pathlib import Path
import struct
import sys

sys.path.append(str(Path(__file__).resolve().parents[1] / "lut"))
from build_menu_page import BACK, ENTERED, HOME, HOME_OPEN, SIGNAL, SUB, TITLE, File, Pack, Page, add_page

DATA = Path(sys.argv[1]).read_bytes()


def pages(file):
    pack = Pack(file.pack)
    return pack, {n: (d, {o - a: t for o, t in file.refs if a <= o < a + len(d)}) for n, (a, d) in pack.pages.items()}


def check(name, data, refs):
    """Every count in the page's head and events is the number of records that follow."""
    page, seen = Page(data, refs), {}
    for r in page.records:
        if page.kind(r) & 0xff in (4, 5, 6, 9, 14): seen[page.word(r, 8)] = seen.get(page.word(r, 8), 0) + 1
    for t, o in page.types.items():
        if t in seen: assert struct.unpack_from(">I", page.head, o)[0] == seen[t], (name, hex(t))
    for i in page.events():
        event, actions = page.records[i], page.actions(i)
        assert all(page.kind(a) in (0x10009, 0x1000a) for a in actions)
        done = [a for a in actions if page.kind(a) == 0x10009]
        assert all(page.word(a, o) == page.word(event, o + 4) for a in done for o in (20, 24))
        assert len({page.word(a, 28) for a in done}) == len(done)
        after = page.records[i + 1 + len(actions)] if i + 1 + len(actions) < len(page.records) else None
        assert after is None or page.kind(after) != 0x10009
    return page


old, new = File(DATA), File(add_page(File(DATA)).build())
assert (old.vars, old.texts, old.logo, old.machine) == (new.vars, new.texts, new.logo, new.machine)
assert Pack(old.pack).build()[0] == old.pack
(a, was), (b, now) = pages(old), pages(new)
for n in was:
    if n != HOME: assert was[n] == now[n]
assert set(now) == set(was) | {SUB} and b.states == a.states + [SUB] and b.moves == a.moves + [(HOME, SUB, SUB), (SUB, HOME, BACK)]
parts = {n: check(n, *now[n]) for n in now}
texts = lambda n: [t for _, t in sorted(now[n][1].items())]
assert texts(HOME).count(ENTERED) == len(HOME_OPEN) == 2 and SIGNAL not in texts(HOME) and TITLE not in texts(HOME)
assert texts(SUB).count(SIGNAL) == 9 + 4 * 6 and texts(SUB).count(BACK) == 9 and texts(SUB).count(TITLE) == 1 and "fpSup" not in texts(SUB)
assert not any(t.startswith("FT_GO") for t in texts(SUB))
assert sorted(set(texts(SUB)) - set(texts(HOME))) == sorted({SIGNAL, BACK, TITLE, "none", *map(str, (0, 1, 2, 3, 4, 5, 6, *range(11, 17), *range(21, 27), 31, *range(32, 37), 10))}
                                                               & set(texts(SUB)))
from build_manager_page import validate_resource
validate_resource(add_page(File(DATA)).build())
print(f"page file: {len(DATA)} -> {len(add_page(File(DATA)).build())} bytes; {len(parts[SUB].records)} records in {SUB}, all counts right, other pages unchanged")
