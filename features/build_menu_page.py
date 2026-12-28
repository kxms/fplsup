"""Add a settings page for features to the fpSup page file.

usage: build_menu_page.py FPSUP.BIN OUT/FPSUP.BIN

FPSUP.BIN is the file lut/build_photo_pages.py makes for Preview 12, as found in
fpSup/UI on the card. The new page, FT_Sub, is the fpSup page itself with its
tabs and six rows, bound to the same variables, so the loader draws it and
answers its keys. features/menu.h puts a feature's rows in it. Differences:
  MENU goes back to the fpSup page, not to the camera's menu.
  LEFT and RIGHT on the tab bar change the tab, not the camera's menu page.
  The title is a text of its own, FT_TITLE.
  An open list tells of every UP and DOWN, so a feature can scroll it.
It tells by writing PH_Choice2; the fpSup page writes PH_Choice5 when it opens.
Only a new value is told, so it writes two, one after the other.
The loader hands both to the rows a feature has given to its photo page.
"""
from pathlib import Path
import struct
import sys

HOME, SUB, BACK, TITLE = "FT_Y6", "FT_Sub", "PH_Home", "FT_TITLE" + "_" * 23
SIGNAL, ENTERED = "PH_Choice2", "PH_Choice5"
HOME_OPEN = 201, 200
TELL_BACK, TELL_OPEN, TELL_UP, TELL_DOWN, TELL_CLOSED = 0, 1, 11, 21, 31     # + the row's place, 0 to 5
OBJECT, EVENT, ACTION = 0x10003, 0x10006, 0x10009


def fnv(text):
    h = 2166136261
    for c in text.encode(): h = (h ^ c) * 16777619 & 0xffffffff
    return h


class File:
    """The parts of an FT4S file: page pack, texts in it, variables, other texts, logo."""
    def __init__(self, data):
        head = struct.unpack_from("<13I12sI", data)
        magic, pack, size, strings, n_strings, n_refs, refs, n_vars, variables, logo, logo_size, texts, n_texts, self.machine, whole = head
        assert magic == 0x53345446 and whole == len(data)
        text = lambda o: data[o:data.index(b"\0", o)].decode("latin1")
        table = lambda o, n, k: [struct.unpack_from(f"<{k}I", data, o + 4 * k * i) for i in range(n)]
        self.pack, self.logo = data[pack:pack + size], data[logo:logo + logo_size]
        names = [text(o) for o, in table(strings, n_strings, 1)]
        self.refs = [(o, names[i]) for o, i in table(refs, n_refs, 2)]
        self.vars = [(kind, text(n), text(v) if kind == 2 else v) for kind, n, v in table(variables, n_vars, 3)]
        self.texts = [text(o) for o, in table(texts, n_texts, 1)]

    def build(self):
        names = list(dict.fromkeys(t for _, t in self.refs))
        blob, at = bytearray(), {}
        def place(t, own=False):                # texts the loader or a feature writes to stay their own
            if own or t not in at:
                at[t] = 68 + len(blob); blob.extend(t.encode("latin1") + b"\0")
            return at[t]
        # The page's request is the text the loader writes: one and the same.
        texts = [place(t, own=True) for t in self.texts]
        strings = [place(t) for t in names]
        variables = [(k, place(n), place(v) if k == 2 else v) for k, n, v in self.vars]
        blob.extend(bytes(-len(blob) % 4))
        out, offsets = bytearray(68) + blob, []
        index = {t: i for i, t in enumerate(names)}
        for rows in ([(s,) for s in strings], [(o, index[t]) for o, t in sorted(self.refs)], variables, [(t,) for t in texts]):
            offsets.append(len(out))
            for r in rows: out += struct.pack(f"<{len(r)}I", *r)
        logo = len(out) if self.logo else 0
        out += self.logo; out += bytes(-len(out) % 64)
        pack = len(out); out += self.pack; out += bytes(-len(out) % 4)
        struct.pack_into("<13I12sI", out, 0, 0x53345446, pack, len(self.pack), offsets[0], len(names), len(self.refs), offsets[1],
                         len(variables), offsets[2], logo, len(self.logo), offsets[3], len(texts), self.machine, len(out))
        return bytes(out)


class Pack:
    """The page container: names, pages sorted by hash, and which request leads where."""
    def __init__(self, data):
        u = lambda o: struct.unpack_from(">I", data, o)[0]
        assert data[:4] == b"NBR\0" and u(12) == 1
        self.start, end = data[:12], 12 + u(16)
        pool = data[20:end]; name = lambda o: pool[o:pool.index(b"\0", o)].decode()
        assert u(end) == 0x10001 and u(end + 8) == 4
        self.group, self.pages, starts = name(4), {}, []
        for i in range(u(end + 12)):
            h, n, one, at, *rest = struct.unpack_from(">8I", data, end + 16 + 32 * i)
            assert h == fnv(name(n)) and one == 1 and rest == [0, 0, 1024, 682]
            starts.append((at, name(n)))
        starts.sort()
        for (a, n), b in zip(starts, [s for s, _ in starts[1:]] + [len(data)]): self.pages[n] = (a, data[a:b])
        o = end + u(end + 4)
        assert data[o:o + 12] == struct.pack(">3I", 0x50001, 12, 1); o += 12
        words = struct.unpack_from(">11I", data, o); o += 44
        assert words[:2] == (0x50002, 44) and not any(words[3:9]) and words[10] == 40
        self.states, self.moves = [], []
        for _ in range(words[2]):
            assert u(o) == 0x50003 and u(o + 12) == u(o + 16) == 0; self.states.append(name(u(o + 8))); o += 20
        for _ in range(words[9]):
            assert u(o) == 0x50004 and u(o + 20) == 0; self.moves.append(tuple(name(u(o + 8 + 4 * k)) for k in range(3))); o += 24
        assert data[o:o + 8] == struct.pack(">2I", 0xffffffff, 8) and o + 8 == starts[0][0]
        self.names = list(dict.fromkeys(n.decode() for n in pool[4:].split(b"\0") if n))
        self.machine = next(n for n in self.names if n.startswith("Trans"))

    def build(self):
        """The container, and where each page went."""
        pool, at = bytearray(4), {}
        for n in dict.fromkeys(self.names + self.states + [e for m in self.moves for e in m]):
            at[n] = len(pool); pool += n.encode() + b"\0"; pool += bytes(-len(pool) % 4)
        order = sorted(self.pages, key=fnv)
        head = 20 + len(pool) + 16 + 32 * len(order) + 12 + 44 + 20 * len(self.states) + 24 * len(self.moves) + 8
        places, body = {}, bytearray()
        for n, (_, page) in self.pages.items(): places[n] = head + len(body); body += page
        out = bytearray(self.start) + struct.pack(">2I", 1, 8 + len(pool)) + pool
        out += struct.pack(">4I", 0x10001, 16 + 32 * len(order), 4, len(order))
        for n in order: out += struct.pack(">8I", fnv(n), at[n], 1, places[n], 0, 0, 1024, 682)
        out += struct.pack(">3I", 0x50001, 12, 1) + struct.pack(">11I", 0x50002, 44, len(self.states), *[0] * 6, len(self.moves), 40)
        for n in self.states: out += struct.pack(">5I", 0x50003, 20, at[n], 0, 0)
        for m in self.moves: out += struct.pack(">6I", 0x50004, 24, *(at[n] for n in m), 0)
        out += struct.pack(">2I", 0xffffffff, 8)
        assert len(out) == head
        return bytes(out + body), places


class Page:
    """The records of a page, one after the other. A record: kind, bytes, contents."""
    def __init__(self, data, refs):
        self.head = bytearray(data[:struct.unpack_from(">I", data, 4)[0]])
        o = data.index(struct.pack(">2I", OBJECT, 36), len(self.head))
        self.middle, self.records = data[len(self.head):o], []
        while struct.unpack_from(">I", data, o)[0] != 0xffffffff:
            n = struct.unpack_from(">I", data, o + 4)[0]
            assert data[o] == 0 and data[o + 1] == 1 and 8 <= n < 0x4000
            self.records.append([bytearray(data[o:o + n]), {k - o: t for k, t in refs.items() if o <= k < o + n}]); o += n
        self.end = data[o:]
        assert len(self.end) == 8 and sum(len(r[1]) for r in self.records) == len(refs)
        # Names of the camera's own texts, by what is known to use them.
        n = struct.unpack_from(">I", self.head, 16)[0]
        self.types = {struct.unpack_from(">I", self.head, 20 + 8 * i)[0]: 24 + 8 * i for i in range(n)}
        self.write_kind = next((self.word(r, 8) for r in self.records if r[1].get(36) == "FT_Key"), None)
        self.key_kind = next((self.word(self.event_of(i), 8) for i, r in enumerate(self.records) if r[1].get(36) == "FT_Choice0"), None)

    @staticmethod
    def word(r, o): return struct.unpack_from(">I", r[0], o)[0]
    @staticmethod
    def put(r, o, v): struct.pack_into(">I", r[0], o, v)
    def kind(self, r): return self.word(r, 0)
    def event_of(self, i):
        while self.kind(self.records[i]) != EVENT: i -= 1
        return self.records[i]
    def actions(self, i): return self.records[i + 1:i + 1 + self.word(self.records[i], 16)]
    def events(self): return [i for i, r in enumerate(self.records) if self.kind(r) == EVENT]
    def count(self, kind, by): struct.pack_into(">I", self.head, self.types[kind], struct.unpack_from(">I", self.head, self.types[kind])[0] + by)

    def write(self, name, value):
        """Set a variable, as the page sets FT_Key. Owner, event and number come with replace()."""
        model = next(r for r in self.records if r[1].get(36) == "FT_Key" and len(r[0]) == 46)
        return [bytearray(model[0]), {36: name, 41: str(value)}]
    def request(self, name):
        model = next(r for r in self.records if r[1].get(36, "").startswith("FT_GO"))
        return [bytearray(model[0]), {36: name}]
    def replace(self, i, new):
        """Give event i these actions; those already there keep their numbers."""
        old, event = self.actions(i), self.records[i]
        for r in old: self.count(self.word(r, 8), -1)
        used = {self.word(r, 28) for r in new if any(r is o for o in old)}
        for r in new:
            self.count(self.word(r, 8), 1)
            if any(r is o for o in old): continue
            number = max(used, default=0) + 1; used.add(number)
            self.put(r, 20, self.word(event, 24)); self.put(r, 24, self.word(event, 28)); self.put(r, 28, number)
        self.records[i + 1:i + 1 + len(old)] = new
        self.put(event, 16, len(new))

    def build(self):
        out, refs = bytearray(self.head) + self.middle, {}
        for data, r in self.records:
            refs.update({len(out) + k: t for k, t in r.items()}); out += data
        return bytes(out + self.end), refs


def add_page(file):
    pack = Pack(file.pack)
    assert SUB not in pack.pages and (HOME, SUB, SUB) not in pack.moves and pack.machine.encode() in file.machine
    refs = {n: {o - a: t for o, t in file.refs if a <= o < a + len(d)} for n, (a, d) in pack.pages.items()}
    assert sum(map(len, refs.values())) == len(file.refs)
    sub, home = (Page(pack.pages[HOME][1], refs[HOME]) for _ in range(2))
    assert home.build() == (pack.pages[HOME][1], refs[HOME])            # nothing lost on the way

    # The fpSup page: tell when it opens.
    enter = home.events()[0]
    assert any(r[1].get(36) == "FT_Focus" for r in home.actions(enter))
    home.replace(enter, home.actions(enter) + [home.write(ENTERED, v) for v in HOME_OPEN])

    # The settings page.
    for r in sub.records:
        for k, t in r[1].items():
            if t == "fpSup": r[1][k] = TITLE
            elif t.startswith("FT_GO"): r[1][k] = "none"                 # no request but its own
    sub.replace(enter, sub.actions(enter) + [sub.write("FT_Go", 0)])
    model = Page(pack.pages[HOME][1], refs[HOME])        # still has the request to copy
    ask = model.request
    left, right, menu = MENU12, MENU01, MENU
    changed = {"menu": 0, "tab": 0, "open": 0, "up": 0, "down": 0, "closed": 0}
    lists = {}                                                          # list object -> row
    for i, r in enumerate(sub.records):
        if r[1].get(36, "").startswith("FT_Choice"): lists[sub.word(r, 20)] = int(r[1][36][9:])
    shut = closed(sub, lists)
    app_state = sub.word(ask("x"), 8)
    i = 0
    while i < len(sub.records):
        r = sub.records[i]
        if sub.kind(r) == EVENT and len(r[0]) >= 32:
            old, owner = sub.actions(i), sub.word(r, 24)
            is_key = sub.word(r, 8) == sub.key_kind
            asks = [a for a in old if sub.word(a, 8) == app_state]
            if is_key and sub.word(r, 20) == menu and asks and len(asks[0][0]) == (53 if owner == FOOTER else 48):
                sub.replace(i, [sub.write(SIGNAL, TELL_BACK), sub.write("FT_Go", 0), ask(BACK)]); changed["menu"] += 1
            elif is_key and asks and owner == TAB_BAR and len(asks[-1][0]) == 41:
                assert len(asks) == 1 and asks[0] is old[-1]
                by = 10 if sub.word(asks[0], 36) == left else 11
                assert sub.word(asks[0], 36) in (left, right)
                sub.replace(i, old[:-1] + [sub.write("FT_Key", by)]); changed["tab"] += 1
            elif owner in lists:
                what = None
                if is_key and len(old) == 1 and not old[0][1] and len(old[0][0]) == 55:
                    way = old[0][0][-5:-1]
                    what = ("up", TELL_UP) if way == STEP_UP else ("down", TELL_DOWN) if way == STEP_DOWN else None
                    assert what
                elif old and old[-1][1].get(36) == "FT_Key":
                    # 20: the list closes, 21 to 26: it opens
                    what = ("closed", TELL_CLOSED) if len(old) == 4 and int.from_bytes(old[-1][0][41:45], "big") == shut else ("open", TELL_OPEN)
                if what:
                    sub.replace(i, old + [sub.write(SIGNAL, what[1] + lists[owner])]); changed[what[0]] += 1
        i += 1
    assert changed == {"menu": 9, "tab": 6, "open": 6, "up": 6, "down": 6, "closed": 6}, changed

    # Put it together: same names for the same things, new places for the texts.
    made = {n: (d, refs[n]) for n, (_, d) in pack.pages.items()}
    made[HOME], made[SUB] = home.build(), sub.build()
    pack.pages = {n: (0, d) for n, (d, _) in made.items()}
    pack.states.append(SUB)
    pack.moves += [(HOME, SUB, SUB), (SUB, HOME, BACK)]
    file.pack, places = pack.build()
    file.refs = [(places[n] + o, t) for n, (_, r) in made.items() for o, t in r.items()]
    return file


# Places in the camera's own texts, as this page file has them.
TAB_BAR, FOOTER = 0x37, 0x1f
STEP_UP, STEP_DOWN = (0x254b8).to_bytes(4, "big"), (0x25428).to_bytes(4, "big")        # "dst - 1", "dst + 1"
MENU12, MENU01, MENU = 0x1a7f0, 0x1a798, 0x1a784                                        # texts of the same name
def closed(page, lists):
    """The text "20": what all six lists write when they close."""
    seen = [int.from_bytes(r[0][41:45], "big") for r in page.records if r[1].get(36) == "FT_Key" and page.word(r, 20) in lists]
    return max(set(seen), key=seen.count)


if __name__ == "__main__":
    source, out = map(Path, sys.argv[1:])
    data = add_page(File(source.read_bytes())).build()
    out.parent.mkdir(parents=True, exist_ok=True); out.write_bytes(data)
    print(f"{out}: {len(data)} bytes, {len(data) - source.stat().st_size} more")
