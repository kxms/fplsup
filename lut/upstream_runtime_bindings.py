"""Reuse firmware checks already established by the fp L LUT port."""

from hashlib import sha256
import re

from verify_fpsup_isp import (
    FILE_ROUTINES, FP_L_FILE_DELTA, FP_HASH, FIRMWARE_SHA256,
    FP_RECORDING, FPL_RECORDING, FP_LIBRARY_BUSY, FPL_LIBRARY_BUSY,
    MANAGER_UI_ENTRIES, verify_file_routines, verify_manager_ui_entries,
    verify_recording, verify_library_busy, verify_cknee,
    TASK_WRAPPERS, verify_task_wrappers,
    verify_directory_volume,
    verify, verify_catalogue, FP_CKNEE, FPL_CKNEE, LOOKUPS,
    MANAGER_MODEL_ENTRIES, verify_manager_model_entries,
    CONVERSION_SUPPORT_ENTRIES, verify_conversion_support,
    verify_dng_writers,
    verify_makernote_protection,
    MANAGER_UI_DATA, verify_manager_ui_data,
    LOADER_HOME_GUI_SITE, LOADER_HOME_GUI_NEXT, verify_loader_home_gui,
    verify_lut_0110_entries, verify_lut_gain_settings, verify_loader_boot_entries,
)


def verified_bindings(fp, fpl, data=None, *, lut_0110=False):
    if sha256(fp).hexdigest() != FP_HASH or sha256(fpl).hexdigest() != FIRMWARE_SHA256:
        raise ValueError("Expected stock fp 5.02 and fp L 3.02 MAIN images")
    files = verify_file_routines(fp, fpl)
    ui = verify_manager_ui_entries(fp, fpl)
    gui = verify_manager_ui_data(fp, fpl)
    home_gui = verify_loader_home_gui(fp, fpl)
    for image, port in ((fp, False), (fpl, True)):
        verify_recording(image, fp_l=port)
        verify_library_busy(image, fp_l=port)
    knee = verify_cknee(fp, fpl)
    tasks = verify_task_wrappers(fp, fpl)
    volume = verify_directory_volume(fp, fpl)
    models = verify_manager_model_entries(fp, fpl)
    conversion = verify_conversion_support(fp, fpl)
    dng = verify_dng_writers(fp, fpl)
    makernote = verify_makernote_protection(fp, fpl)
    bindings = {}

    def add(source, target, evidence):
        key = f"0x{source:08x}"
        record = {"target": f"0x{target:08x}", "evidence": evidence}
        if key in bindings and bindings[key] != record:
            raise ValueError(f"Conflicting verified binding {key}")
        bindings[key] = record

    for name, source, _ in FILE_ROUTINES:
        target = int(files[name], 16)
        if target != source + FP_L_FILE_DELTA:
            raise ValueError("File routine mapping changed")
        add(source, target, "verify_file_routines:" + name)
    for name, (source, target) in verify_loader_boot_entries(fp, fpl).items():
        add(source, target, "verify_loader_boot_entries:" + name)
    for name, source, _ in MANAGER_UI_ENTRIES:
        add(source, int(ui[name], 16), "verify_manager_ui_entries:" + name)
    add(LOADER_HOME_GUI_SITE, int(home_gui["gui_site"]["address"], 16),
        "verify_loader_home_gui:unique stock call context")
    add(LOADER_HOME_GUI_NEXT, int(home_gui["gui_next"]["address"], 16),
        "verify_loader_home_gui:unique resolver body")
    for name in ("resolve_string", "owns_string", "string_remaining"):
        source = next(source for entry, source, _ in MANAGER_UI_ENTRIES if entry == name)
        target = int(ui[name], 16)
        add(source & ~1, target & ~1, "verify_manager_ui_entries:" + name + " untagged hook site")
    for name, source, _ in MANAGER_UI_DATA:
        evidence = ("existing fp L display menu and GUI snapshot" if name == "gui_object"
                    else "verify_manager_ui_data:matching NBU header")
        add(source, gui[name], evidence)
    for source, target in zip(FP_RECORDING, FPL_RECORDING):
        add(source, target, "verify_recording:stock field readers and writers")
    for source, target in zip(FP_LIBRARY_BUSY, FPL_LIBRARY_BUSY):
        add(source, target, "verify_library_busy:stock field readers")
    add(0xc002b920, int(knee["clock_ms"], 16), "verify_cknee:clock instructions")
    for name, source, _ in TASK_WRAPPERS:
        add(source, int(tasks[name]["address"], 16), "verify_task_wrappers:" + name)
    add(int(volume["fp"]["getter"], 16), int(volume["fp_l"]["getter"], 16),
        "verify_directory_volume:stock mkdir call chain")
    for name, source, _, _ in MANAGER_MODEL_ENTRIES:
        add(source, int(models[name]["address"], 16), "verify_manager_model_entries:" + name)
    for name, source, _, _ in CONVERSION_SUPPORT_ENTRIES:
        add(source, int(conversion[name]["address"], 16), "verify_conversion_support:" + name)
    for name, entry in dng["functions"].items():
        add(entry["source"], entry["target"], "verify_dng_writers:layout " + name)
    for entry in dng["sites"]:
        add(entry["source"], entry["target"], "verify_dng_writers:call-site target")
        add(entry["source_word"], entry["target_word"], "verify_dng_writers:stock instruction guard")
    for entry in dng["tables"]:
        add(entry["source"], entry["target"], "verify_dng_writers:OFF matrix pointer")
        add(entry["source_pointer"], entry["target_pointer"], "verify_dng_writers:MOVW/MOVT site")
    for entry in makernote["sites"]:
        add(entry["source"], entry["target"], "verify_makernote_protection:call " + entry["name"])
        add(entry["source_word"], entry["target_word"], "verify_makernote_protection:stock instruction guard")
    add(0xc02d2f40, makernote["tone_lookup"], "verify_makernote_protection:complete tone lookup")
    add(0xc02d3a90, makernote["live_parameters"], "verify_makernote_protection:parameter block layout")
    if lut_0110:
        for name, (source, target) in verify_lut_0110_entries(fp, fpl).items():
            add(source, target, "verify_lut_0110_entries:" + name)
        banks, movie_fields = verify_lut_gain_settings(fp, fpl)
        for source, target in banks.items():
            add(source, target, "verify_lut_gain_settings:stock bank and field readers")
        bindings["0xc31b954c"]["movie_field_selector"] = f"{movie_fields:#010x}"
    if data is not None:
        isp = verify(fp, fpl)
        catalogue = verify_catalogue(fpl, data)
        add(int(isp["fp_root"], 16), int(isp["fp_l_root"], 16), "verify:ISP root getters")
        add(0xc02d5df0, int(isp["fp_l_getter"], 16), "verify:ISP root getter")
        for name, source, _ in LOOKUPS:
            add(source, int(isp["fp_l_lookups"][name], 16), "verify:ISP lookup " + name)
        directory = isp["fp_l_curve_directory"]
        for source, target in ((0xc0971114, directory["table"]),
                                (0xc2f19d44, directory["context_keys"][0]),
                                (0xc2f19d48, directory["context_keys"][1]),
                                (0xc3414d14, directory["mode_key"])):
            add(source, int(target, 16), "verify_curve_directory:stock readers")
        ygam = isp["fp_l_ygam"]
        add(0xc010a160, int(ygam["thumb_writer"], 16), "verify_ygam_writer")
        add(0xc07d4360, int(ygam["context_offsets"], 16), "verify_ygam_writer:context table")
        for name, source, count in (("matrix_2", 0xc0b39cc8, 35), ("matrix_1", 0xc0b3a010, 34),
                                     ("ycmat", 0xc2f1aae8, 35), ("curve_multiplier_keys", 0xc0b3aaec, 12),
                                     ("ceq", 0xc0b3ab1c, 36), ("curve_mode", 0xc0b3d670, 36)):
            if catalogue[name]["count"] != count:
                raise ValueError("Complete upstream runtime table count differs: " + name)
            add(source, int(catalogue[name]["pointer"], 16), "verify_catalogue:" + name)
        for original, target in zip(FP_CKNEE, FPL_CKNEE):
            for source, port in zip(original[1:], target[1:]):
                add(source, port, "verify_cknee:stock " + original[0] + " table and control")
    return bindings


GAIN_SOURCE = "fpSup/lut/native/lvb.c"
GAIN_ASSEMBLY = (
    ("ISP root slot 0x08", 0xc2f1a06c, 2),
    ("active settings bank selector", 0xc31b954c, 1),
    ("settings bank A", 0xc31b32bc, 1),
    ("settings bank B", 0xc31b8b84, 1),
    ("PQ last command", 0xc3413cf4, 2),
    ("context 0 tone key", 0xc2f19d44, 1),
)


def gain_assembly_sources(data):
    """Check the split operands against the pinned source before reporting them."""
    text = data.decode()
    start = text.index('"lvb_gs_stub:')
    end = text.index('extern const u8 lvb_gs_stub', start)
    stubs = text[start:end]
    movw = re.findall(r'"\s*movw(?:eq|ne)?\s+(\w+), #0x([\da-fA-F]+)\\n"', stubs)
    movt = re.findall(r'"\s*movt\s+(\w+), #0x([\da-fA-F]+)\\n"', stubs)
    expected_low = sorted(low & 0xffff for _, low, count in GAIN_ASSEMBLY for _ in range(count))
    # Alternate banks share one MOVT after their conditional MOVWs.
    expected_high = sorted([0xc2f1] * 3 + [0xc31b] * 2 + [0xc341] * 2)
    if (sorted(int(n, 16) for _, n in movw) != expected_low or
            sorted(int(n, 16) for _, n in movt) != expected_high):
        raise ValueError("Unexpected upstream gain-stub address operands")
    return [{"name": name, "source": f"{source:#010x}", "occurrences": count}
            for name, source, count in GAIN_ASSEMBLY]


def exclude_movie_gain_assembly(data):
    """Exclude the unused stubs in upstream's LUT_BISECT=4 build."""
    references = gain_assembly_sources(data)
    text = data.decode()
    entry = text.index('"lvb_gs_stub:')
    asm_start = text.rindex("__asm__(", 0, entry)
    asm_end = text.index(";", text.index("extern const u8 lvb_gs_stub", entry)) + 1
    fn_start = text.index("static u32 lvb_gain_install(", asm_end)
    fn_end = text.index("\n}\n", fn_start) + 2
    original = "s->lvb.gain_result = LUT_BISECT == 4 ? 0x99u : lvb_gain_install(s, M);"
    if text.count(original) != 1:
        raise ValueError("Unexpected upstream CinemaDNG gain install selection")
    text = text[:asm_start] + text[asm_end:fn_start] + text[fn_end:]
    text = text.replace(original, "s->lvb.gain_result = 0x99u;", 1)
    return text.encode(), references


def apply_verified_gain_assembly(data, bindings):
    """Relocate the verified split operands and preserve stock field selection."""
    text = data.decode()
    start = text.index('"lvb_gs_stub:')
    end = text.index('extern const u8 lvb_gs_stub', start)
    stubs = text[start:end]
    references = gain_assembly_sources(data)

    def relocate(record, binding, delta=0, registers=None):
        source = int(record["source"], 16)
        target = int(binding["target"], 16) + delta
        old_low, old_high = source & 0xffff, source >> 16
        registers = registers or ("ip",) * record["occurrences"]
        pattern = re.compile(rf'(" *movw +(?P<reg>ip|r1), #)0x{old_low:04X}(\\n"\n'
                             rf'" *movt +(?P=reg), #)0x{old_high:04X}(\\n")')
        if tuple(m["reg"] for m in pattern.finditer(stubs)) != registers:
            raise ValueError(f"Unexpected split operands for {record['name']}")
        record.update(target=f"{target:#010x}", evidence=binding["evidence"])
        return pattern.sub(lambda m: (f"{m[1]}0x{target & 0xffff:04X}{m[3]}"
                                     f"0x{target >> 16:04X}{m[4]}"), stubs)

    if "0xc2f1a064" in bindings:
        stubs = relocate(references[0], bindings["0xc2f1a064"], delta=8)
    if "0xc2f19d44" in bindings:
        stubs = relocate(references[-1], bindings["0xc2f19d44"])
    last_command = references[4]
    if last_command["source"] in bindings:
        stubs = relocate(last_command, bindings[last_command["source"]], registers=("ip", "r1"))
    if "0xc31b954c" in bindings:
        selector, bank_a, bank_b = references[1:4]
        selector_binding = bindings[selector["source"]]
        stubs = relocate(selector, selector_binding)
        target_a = int(bindings[bank_a["source"]]["target"], 16)
        target_b = int(bindings[bank_b["source"]]["target"], 16)
        if target_a >> 16 != target_b >> 16:
            raise ValueError("Settings banks no longer share a MOVT operand")
        old = ('"   movweq  r3, #0x32BC\\n"\n'
               '"   movwne  r3, #0x8B84\\n"\n'
               '"   movt    r3, #0xC31B\\n"')
        new = (f'"   movweq  r3, #0x{target_a & 0xffff:04X}\\n"\n'
               f'"   movwne  r3, #0x{target_b & 0xffff:04X}\\n"\n'
               f'"   movt    r3, #0x{target_a >> 16:04X}\\n"')
        movie_fields = int(selector_binding["movie_field_selector"], 16)
        read_format = '"   ldr     ip, [r3, #0x784]\\n"'
        select_movie = (f'"   movw    ip, #0x{movie_fields & 0xffff:04X}\\n"\n'
                        f'"   movt    ip, #0x{movie_fields >> 16:04X}\\n"\n'
                        '"   ldr     ip, [ip]\\n"\n'
                        '"   cmp     ip, #0\\n"\n'
                        '"   subeq   r3, r3, #0x180\\n"\n')
        if stubs.count(old) != 1 or stubs.count(read_format) != 1:
            raise ValueError("Unexpected upstream settings selection or movie format read")
        stubs = stubs.replace(old, new, 1).replace(read_format, select_movie + read_format, 1)
        for record in (bank_a, bank_b):
            record.update(bindings[record["source"]])
        selector["movie_field_selector"] = selector_binding["movie_field_selector"]
    return (text[:start] + stubs + text[end:]).encode(), references


def apply_bindings(files, bindings):
    # Preserve comments and all algorithms. Only exact known numeric tokens
    # change, including numeric tokens in inline assembly strings if present.
    pattern = re.compile(r'(/\*.*?\*/|//[^\n]*)|(\b0[xX][0-9a-fA-F]{8}(?![0-9a-fA-F]))', re.S)
    output, changes = {}, []
    for path, data in sorted(files.items()):
        text = data.decode()

        def replace(match):
            if match[1] is not None:
                return match[0]
            key = f"0x{int(match[2], 16):08x}"
            binding = bindings.get(key)
            if binding is None:
                return match[0]
            changes.append({"file": path, "line": text.count("\n", 0, match.start()) + 1,
                            "source": key, **binding})
            return binding["target"]

        output[path] = pattern.sub(replace, text).encode()
    return output, changes
