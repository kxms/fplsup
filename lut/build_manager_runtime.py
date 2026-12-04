#!/usr/bin/env python3
"""Compile the pinned fpSup FT4S reader and installer for offline fp L replay."""

import argparse
from hashlib import sha256
from pathlib import Path
import re
import subprocess
import tempfile

from import_jft import UPSTREAM
from upstream_home_helpers import string_owner_stubs, string_resolver
from verify_fpsup_isp import FP_HASH, FIRMWARE_SHA256, verify_manager_ui_data, verify_manager_ui_entries


SOURCES = {
    "fpSup/fpsup-ui/fpsup_ui.c": "72132b0a057464c0cf34fc21fddc4839672e3f3d7bf3c7296983b74b10777953",
    "fpSup/loader-v4/sloader4.h": "d05b9039fdf71f79513fbc53f6ef8d4c92042189fe7555c12195143df9429535",
    "fpSup/loader-v4/fpsup_home.c": "742fc0dcdeab122b32f9d6afff7be1ec2bf5bf84b6aa49367e21d230f7519164",
}


def build(checkout, fp, fpl, output):
    if sha256(fp).hexdigest() != FP_HASH or sha256(fpl).hexdigest() != FIRMWARE_SHA256:
        raise ValueError("Expected stock fp 5.02 and fp L 3.02 MAIN images")
    if output.exists():
        raise ValueError("Choose a new output path")
    entries = verify_manager_ui_entries(fp, fpl)
    gui = verify_manager_ui_data(fp, fpl)
    files = {}
    for path, digest in SOURCES.items():
        data = subprocess.check_output(["git", "-C", str(checkout), "show", f"{UPSTREAM}:{path}"])
        if sha256(data).hexdigest() != digest:
            raise ValueError(f"Unexpected pinned upstream source: {path}")
        files[Path(path).name] = data
    source = files["fpsup_ui.c"].decode()
    replacements = {
        "FPUI_GUI_OBJECT": gui["gui_object"], "FPUI_NBU_BASE": gui["nbu_base"],
        "FPUI_NBR_LOAD": int(entries["load_pack"], 16),
        "FPUI_VAR_REGISTER": int(entries["register_variable"], 16),
        "FPUI_VAR_WATCH": int(entries["watch_variable"], 16),
        "FPUI_POST_INT": int(entries["post_int"], 16),
        "FPUI_POST_STR": int(entries["post_text"], 16),
        "FPUI_SCREENS": int(entries["screen_manager"], 16),
    }
    for name, address in replacements.items():
        source, count = re.subn(
            r"(#define " + name + r"\s+)0x[0-9A-Fa-f]+u",
            lambda match: match[1] + hex(address) + "u", source)
        if count != 1:
            raise ValueError(f"Unexpected upstream constant: {name}")
    source += f'\n#define FPL_UI_LOOKUP {entries["lookup_variable"]}u\n'
    source += f'\n#define FPL_UI_RELEASE {entries["release_allocation"]}u\n'
    source += """
uint32_t fpl_manager_install(const struct sl_svc *svc, const void *ui)
{ return fpui_install(svc, ui); }
/* Caller-owned native allocation descriptor, released after UI references end. */
uintptr_t fpl_manager_allocate_pages(uint32_t *descriptor, uint32_t bytes)
{
    if (!descriptor || ((uintptr_t)descriptor & 3u) || !bytes || bytes > 0x300000u)
        return 0;
    for (uint32_t i = 0; i < 4; ++i)
        if (descriptor[i])
            return 0;
    FPUI_FW(FPUI_ALLOC_GET, void (*)(uint32_t *, uint32_t, uint32_t, uint32_t))(
        descriptor, 0, bytes, 0);
    return FPUI_FW(FPUI_ALLOC_ADDR, uintptr_t (*)(uint32_t *))(descriptor);
}
uint32_t fpl_manager_release_pages(uint32_t *descriptor)
{
    if (!descriptor || ((uintptr_t)descriptor & 3u))
        return 0;
    if (!(descriptor[0] | descriptor[1] | descriptor[2] | descriptor[3]))
        return 1;
    FPUI_FW(FPL_UI_RELEASE, void (*)(uint32_t *, uint32_t))(descriptor, 2);
    for (uint32_t i = 0; i < 4; ++i)
        descriptor[i] = 0;
    return 1;
}
/* GUI-owner only. Read the registered integer without subscribing to or
 * changing the stock variable. A missing/unsupported value leaves out alone. */
uint32_t fpl_manager_stock_icon(uint32_t *out)
{
    uintptr_t app = fpui_rd(FPUI_GUI_OBJECT), descriptor = 0;
    if (!out || fpui_bad(app) ||
        FPUI_FW(FPL_UI_LOOKUP, uint32_t (*)(uintptr_t, const char *, uintptr_t *))(
            app, "LV_ColorModeAll", &descriptor) || fpui_bad(descriptor) ||
        fpui_rd(descriptor) != 0)
        return 0;
    uint32_t value = fpui_rd(descriptor + 8u);
    if (value > 25)
        return 0;
    *out = value;
    return 1;
}
/* Register the single private icon variable with a caller-selected stock value.
 * The name remains in borrowed storage after registration and module teardown. */
uint32_t fpl_manager_bind_icon(const struct sl_svc *svc, const void *ui, uint32_t initial)
{
    const struct fpui_file *t = fpui_file(ui);
    if (!svc || !svc->borrow || !t || !fpui_header_ok(t) ||
        (uintptr_t)ui < SL_ALIAS || t->n_vars != 1 || initial > 25 ||
        t->vars_off > t->file_len - 12u || fpui_rd((uintptr_t)ui + t->vars_off) != 0)
        return 1;
    const char *name = fpui_var(ui, 0);
    uint32_t name_offset = fpui_rd((uintptr_t)ui + t->vars_off + 4u);
    if (name_offset > t->file_len - sizeof "LV_FPL_LutIcon" ||
        !fpui_same((uintptr_t)name, "LV_FPL_LutIcon"))
        return 1;
    uintptr_t app = fpui_rd(FPUI_GUI_OBJECT);
    if (fpui_bad(app))
        return 3;
    uintptr_t descriptor = 0;
    if (FPUI_FW(FPL_UI_LOOKUP, uint32_t (*)(uintptr_t, const char *, uintptr_t *))(
            app, name, &descriptor))
        return 10;
    if (descriptor)
        return !fpui_bad(descriptor) && fpui_rd(descriptor) == 0 &&
               fpui_rd(descriptor + 4u) == (uintptr_t)name ? 0 : 10;
    if (svc->borrow(svc, ui, (const uint8_t *)ui + t->file_len) != SL_OK)
        return 9;
    uint32_t def[3] = {0, (uint32_t)(uintptr_t)name, initial};
    return FPUI_FW(FPUI_VAR_REGISTER, fpui_fn3)((uint32_t)app, 1,
                                              (uint32_t)(uintptr_t)def) ? 10 : 0;
}
/* The caller obtains this exact range from the permanent resident query.
 * Only the variable name is registered here; no page or string-ID parser is
 * installed. Native variable registration borrows the resident name. */
struct fpl_icon_resident_range { struct sl_svc svc; uintptr_t lo, hi; };
static int fpl_icon_resident_borrow(const struct sl_svc *svc, const void *lo, const void *hi)
{
    const struct fpl_icon_resident_range *range = (const void *)svc;
    return (uintptr_t)lo == range->lo && (uintptr_t)hi == range->hi ? SL_OK : SL_BADARG;
}
uint32_t fpl_manager_bind_resident_icon(const void *ui, uint32_t bytes, uint32_t initial)
{
    uintptr_t at = (uintptr_t)ui;
    if ((at & 3u) || at < 0xc3000000u || at >= 0xc8000000u ||
        bytes < sizeof(struct fpui_file) || bytes > 4096u || bytes > 0xc8000000u - at ||
        fpui_rd(at + 64u) != bytes)
        return 1;
    struct fpl_icon_resident_range range;
    /* bind_icon consumes only borrow from this local service adapter. */
    range.svc.borrow = fpl_icon_resident_borrow;
    range.lo = at;
    range.hi = at + bytes;
    return fpl_manager_bind_icon(&range.svc, ui, initial);
}
/* Same borrowed-buffer and NBR image-load sequence as fpui_install/register.
 * Call on the GUI owner. Keep a successfully borrowed pack resident even if
 * the loader later fails; native resource references may already exist. */
uint32_t fpl_manager_load_icons(const struct sl_svc *svc, const void *pack, uint32_t bytes)
{
    uintptr_t at = (uintptr_t)pack;
    if (!svc || !svc->borrow || at < SL_ALIAS || !bytes || bytes > UINT32_MAX - at)
        return 1;
    uintptr_t app = fpui_rd(FPUI_GUI_OBJECT);
    if (fpui_bad(app))
        return 3;
    if (svc->borrow(svc, pack, (const uint8_t *)pack + bytes) != SL_OK)
        return 9;
    return FPUI_FW(FPUI_NBR_LOAD, fpui_fn4)((uint32_t)app, (uint32_t)at, bytes, 0) ? 6 : 0;
}
/* One image-load attempt for the current boot. The resident buffer and native
 * image registrations outlive this call and the diagnostic module. */
uint32_t fpl_manager_load_resident_icons(const void *ui, uint32_t bytes)
{
    uintptr_t at = (uintptr_t)ui;
    if ((at & 3u) || at < 0xc3000000u || at >= 0xc8000000u ||
        bytes < sizeof(struct fpui_file) || bytes > 4096u || bytes > 0xc8000000u - at ||
        fpui_rd(at + 64u) != bytes)
        return 1;
    const struct fpui_file *t = fpui_file(ui);
    if (!t || t->pack_off < sizeof *t || t->pack_off > bytes ||
        t->pack_len < 4u || t->pack_len > bytes - t->pack_off)
        return 1;
    struct fpl_icon_resident_range range;
    range.svc.borrow = fpl_icon_resident_borrow;
    range.lo = at + t->pack_off;
    range.hi = range.lo + t->pack_len;
    return fpl_manager_load_icons(&range.svc, (const void *)range.lo, t->pack_len);
}
/* The caller owns this buffer and can release it after any read failure.
 * Reuse fpSup's file format checks and file service without hidden allocation. */
const void *fpl_manager_read_into(const struct sl_svc *svc, const char *path,
                                void *buffer, uint32_t capacity)
{
    struct fpui_file h;
    uintptr_t at = (uintptr_t)buffer;
    if (!svc || !svc->file_read || !svc->publish || !path ||
        at < SL_ALIAS || (at & 63u) || capacity < sizeof h ||
        svc->file_read(svc, path, &h, sizeof h) != (int)sizeof h ||
        !fpui_header_ok(&h) || h.file_len > capacity)
        return 0;
    if (svc->file_read(svc, path, buffer, h.file_len) != (int)h.file_len)
        return 0;
    svc->publish(svc);
    const struct fpui_file *readback = buffer;
    return fpui_header_ok(readback) && readback->file_len == h.file_len ? buffer : 0;
}
int fpl_manager_request(const struct sl_svc *svc, const char *page)
{ return svc && svc->ui_go ? svc->ui_go(svc, page) : SL_BADARG; }
/* A successful return means queued; the GUI applies the value asynchronously.
 * The resource and its variable names must remain alive until delivery. */
uint32_t fpl_manager_set(const void *ui, uint32_t index, uint32_t value)
{
    const struct fpui_file *file = fpui_file(ui);
    if (!file || index >= file->n_vars ||
        fpui_rd((uintptr_t)ui + file->vars_off + 12u * index) != 0 ||
        !fpui_var(ui, index))
        return 0;
    fpui_set(ui, index, value);
    return 1;
}
/* GUI-owner only. 0 failed, 1 already current, 2 queued for GUI delivery. */
uint32_t fpl_manager_sync_icon(const void *ui, uint32_t enabled)
{
    uint32_t stock;
    uintptr_t descriptor = 0;
    const struct fpui_file *t = fpui_file(ui);
    const char *name = fpui_var(ui, 0);
    if (!t || t->n_vars != 1 || !name || enabled > 1 ||
        !fpui_same((uintptr_t)name, "LV_FPL_LutIcon") ||
        !fpl_manager_stock_icon(&stock))
        return 0;
    uintptr_t app = fpui_rd(FPUI_GUI_OBJECT);
    if (FPUI_FW(FPL_UI_LOOKUP, uint32_t (*)(uintptr_t, const char *, uintptr_t *))(
            app, name, &descriptor) || fpui_bad(descriptor) || fpui_rd(descriptor) != 0 ||
        fpui_rd(descriptor + 4u) != (uintptr_t)name)
        return 0;
    uint32_t value = enabled ? 26u : stock;
    if (fpui_rd(descriptor + 8u) == value)
        return 1;
    return fpl_manager_set(ui, 0, value) ? 2 : 0;
}
"""
    home = files["fpsup_home.c"].decode()
    # Preserve the upstream ARM resolver instruction for instruction.
    source += string_resolver(home, "fpl_manager_string_resolve")
    source += string_owner_stubs(home)
    source += """
typedef uint32_t u32;
#define rd32 fpui_rd
#define READER_POOL 0x14u
#define READER_POOL_LEN 0x10u
extern u32 str_head, str_ownfn, str_remfn;
struct strfile { struct strfile *next; u32 lo, hi; };
"""
    for name in ("str_owns_c", "str_remain_c"):
        start = home.index("static u32 " + name + "(")
        end = home.index("\n}", start) + 2
        source += home[start:end] + "\n"
    source += """
/* Offline binding to a caller-owned linked list using the upstream layout.
 * Keep every node and borrowed range alive while the native UI references it. */
void fpl_manager_strings_bind(uint32_t head)
{
    str_head = head;
    str_ownfn = (u32)(uintptr_t)str_owns_c;
    str_remfn = (u32)(uintptr_t)str_remain_c;
}
uint32_t fpl_manager_string_owns(uint32_t reader, uint32_t pointer)
{ return str_owns_c(reader, pointer); }
uint32_t fpl_manager_string_remaining(uint32_t reader, uint32_t pointer)
{ return str_remain_c(reader, pointer); }
"""
    # Native GUI callbacks can arrive at SP=4 mod 8. Keep C and its firmware
    # callees on an AAPCS-aligned stack and restore the caller's exact SP.
    exports = ("fpl_manager_install", "fpl_manager_allocate_pages", "fpl_manager_release_pages",
               "fpl_manager_stock_icon", "fpl_manager_bind_icon",
               "fpl_manager_bind_resident_icon",
               "fpl_manager_load_icons", "fpl_manager_load_resident_icons", "fpl_manager_read_into",
               "fpl_manager_request", "fpl_manager_set", "fpl_manager_sync_icon",
               "fpl_manager_strings_bind", "fpl_manager_string_owns",
               "fpl_manager_string_remaining")
    for name in exports:
        source = source.replace(name + "(", name + "_body(")
        source += rf"""
__asm__(".arm\n.balign 4\n.global {name}\n.type {name}, %function\n"
        "{name}:\n"
        "push {{r4, lr}}\n"
        "mov r4, sp\n"
        "bic sp, sp, #7\n"
        "bl {name}_body\n"
        "mov sp, r4\n"
        "pop {{r4, pc}}\n");
"""
    with tempfile.TemporaryDirectory() as temp:
        stage = Path(temp)
        (stage / "sloader4.h").write_bytes(files["sloader4.h"])
        (stage / "manager.c").write_text(source)
        obj = stage / "manager.o"
        subprocess.run(["clang", "--target=armv7-none-eabi", "-mcpu=cortex-a9", "-marm",
                        "-mfloat-abi=soft", "-mfpu=none", "-Os", "-ffreestanding",
                        "-fno-builtin", "-c", str(stage / "manager.c"), "-o", str(obj)], check=True)
        with output.open("xb") as destination:
            destination.write(obj.read_bytes())


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("fpsup_checkout", type=Path)
    parser.add_argument("fp_main", type=Path)
    parser.add_argument("fp_l_main", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    try:
        build(args.fpsup_checkout, args.fp_main.read_bytes(), args.fp_l_main.read_bytes(), args.output)
    except (OSError, ValueError, subprocess.CalledProcessError) as exc:
        parser.exit(1, f"Cannot compile manager runtime: {exc}\n")
    print("Built experimental ARM reader, installer and transition-request object")


if __name__ == "__main__":
    main()
