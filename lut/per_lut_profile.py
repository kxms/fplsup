"""Wire the per-LUT setting records into the existing native COLOR client."""

from pathlib import Path, PurePosixPath
import struct

from native_controls_profile import replace_once
from verify_fpsup_isp import MAIN_BASE


PROFILE = "native-controls-per-lut"
NATIVE_DIR = PurePosixPath("fpSup/lut/native")


def verify_adjustment_scales(main):
    expected = [(level * 2, level) for level in range(-5, 6)]
    for table in (0xc2e5121c, 0xc2e51274, 0xc2e512cc):
        actual = [struct.unpack_from("<b3xi", main, table - MAIN_BASE + i * 8)
                  for i in range(len(expected))]
        if actual != expected:
            raise ValueError(f"Unexpected native adjustment encoding at {table:#010x}")


def adapt_per_lut(files):
    runtime = str(NATIVE_DIR / "lut4.c")
    client = str(NATIVE_DIR / "cols.c")
    source = files[runtime].decode()
    source = replace_once(source, "    u32 borrows, returns, borrow_refused, borrow_failed;",
                          "    u32 borrows, returns, borrow_refused, borrow_failed;\n"
                          "    struct lut_adjustments *adjustments;\n"
                          "    struct lut_area adjustments_area;\n"
                          "#ifdef FPL_PER_LUT_TRACE\n"
                          "    u32 adjustments_trace[16];\n"
                          "#endif")
    source = replace_once(source, '#include "library4.c"',
                          '#include "library4.c"\n#include "native_per_lut.h"')
    files[runtime] = source.encode()
    source = files[client].decode()
    source = replace_once(source, "    u32 n = 0, over = 0;",
                          "    adj_select(s, s->library ? s->library->h.active : LIB_NONE);\n"
                          "    u32 n = 0, over = 0;")
    source = replace_once(source, "    if (s->library && want != s->library->h.active) library_pick(s, want);",
                          "    adj_flush(s);\n"
                          "    if (s->library && want != s->library->h.active) library_pick(s, want);\n"
                          "    adj_select(s, s->library ? s->library->h.active : LIB_NONE);")
    source = replace_once(source, "static void lc_preview(void *arg, u32 key) { lvb_preview(arg, key); }",
                          "static void lc_preview(void *arg, u32 key) {\n"
                          "    adj_select(arg, key);\n"
                          "    lvb_preview(arg, key);\n"
                          "}")
    source = replace_once(source, "    lvb_refresh(s);\n}\n/* From the entry",
                          "    adj_install(s);\n"
                          "    adj_select(s, s->library ? s->library->h.active : LIB_NONE);\n"
                          "    lvb_refresh(s);\n"
                          "    adj_trace_write(s);\n}\n/* From the entry")
    files[client] = source.encode()
    for header in ("native_per_lut.h", "per_lut_color_events.h"):
        files[str(NATIVE_DIR / header)] = Path(__file__).with_name(header).read_bytes()


def adapt_per_lut_colshare(files, path):
    source = files[path].decode()
    source = replace_once(source, '#include "colshare.h"',
                          '#include "colshare.h"\n#include "per_lut_color_events.h"')
    source = replace_once(source, "    if (L->sync_pending) sync(L);\n    return 0;",
                          "    if (L->sync_pending) sync(L);\n"
                          "    if (!recording() && !L->down) {\n"
                          "        const struct adj_color_events *events = L->svc->find(L->svc, ADJ_EVENTS_ID);\n"
                          "        if (events && events->magic == ADJ_EVENTS_ID) events->closed(events->context);\n"
                          "    }\n"
                          "    return 0;")
    files[path] = source.encode()
    header = PurePosixPath(path).with_name("per_lut_color_events.h")
    files[str(header)] = Path(__file__).with_name(header.name).read_bytes()
