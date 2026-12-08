#!/usr/bin/env python3
"""Load, inspect, stop and configure fp L resident modules over USB."""

import argparse
from hashlib import sha256
import json
from pathlib import Path
import secrets
import struct
import time
import zlib

HEADER = struct.Struct("<4sBBHIHHI")
SMALL_FRAME, LARGE_FRAME = 64, 1024
SMALL_PAYLOAD, LARGE_PAYLOAD = 44, 1004
CMD_BEGIN, CMD_CHUNK, CMD_SEAL = 10, 11, 12
CMD_LOAD, CMD_STOP, CMD_STATUS, CMD_RESTART = 15, 16, 17, 28
CMD_IDENTITY, CMD_RETIRE = 63, 64
CMD_READ_WINDOW, CMD_SNAPSHOT = 7, 9
CMD_READ_MODULE = 19
RESTART_MAGIC = 0x31525046
PLUGIN_MAGIC = 0x314D5046
PLUGIN_MAX = 524288
STAGING_MAX = 2097152


class Link:
    def __init__(self, device):
        self.device = device

    def exchange(self, command, payload=b""):
        wire = LARGE_FRAME if command == CMD_CHUNK else SMALL_FRAME
        if len(payload) > (LARGE_PAYLOAD if wire == LARGE_FRAME else SMALL_PAYLOAD):
            raise ValueError("USB request is too large")
        version = 2 if wire == LARGE_FRAME else 1
        sequence = secrets.randbits(32)
        frame = bytearray(wire)
        HEADER.pack_into(frame, 0, b"FPSH", version, command, 0, sequence,
                         len(payload), 0, 0)
        frame[HEADER.size:HEADER.size + len(payload)] = payload
        struct.pack_into("<I", frame, 16, zlib.crc32(frame))
        if self.device.write(0x01, frame, timeout=1500) != wire:
            raise RuntimeError("Short USB request")
        reply = bytearray(self.device.read(0x82, wire, timeout=1500))
        if len(reply) != wire:
            raise RuntimeError("Short USB reply")
        magic, got_version, got_command, flags, got_sequence, size, status, crc = HEADER.unpack_from(reply)
        struct.pack_into("<I", reply, 16, 0)
        if ((magic, got_version, got_command, flags, got_sequence) !=
                (b"FPSH", version, command, 0, sequence) or
                size > wire - HEADER.size or zlib.crc32(reply) != crc):
            raise RuntimeError("USB reply identity or checksum mismatch")
        if status:
            raise RuntimeError(f"Camera refused command {command} (status {status})")
        return bytes(reply[HEADER.size:HEADER.size + size])


def upload(link, data):
    checksum = zlib.crc32(data)
    began = False
    try:
        reply = link.exchange(CMD_BEGIN, struct.pack("<II", len(data), checksum))
        if reply != struct.pack("<I", 0x31475055):
            raise RuntimeError("Camera did not accept staged upload")
        began = True
        for offset in range(0, len(data), 1000):
            part = data[offset:offset + 1000]
            reply = link.exchange(CMD_CHUNK, struct.pack("<I", offset) + part)
            if reply != struct.pack("<I", offset + len(part)):
                raise RuntimeError("Camera returned an unexpected upload offset")
        while True:
            reply = link.exchange(CMD_SEAL)
            if len(reply) != 12:
                raise RuntimeError("Unexpected upload verification reply")
            checked, crc, state = struct.unpack("<3I", reply)
            if checked > len(data):
                raise RuntimeError("Camera verification offset exceeded the upload")
            if state == 2 and checked == len(data):
                if crc != checksum:
                    raise RuntimeError("Camera upload checksum verification failed")
                return
            if state != 4 or checked >= len(data):
                raise RuntimeError("Camera did not finish upload verification")
    except Exception:
        if began:
            try:
                link.exchange(13)
            except Exception:
                pass
        raise


def status(link, command=CMD_STATUS):
    reply = link.exchange(command)
    if len(reply) != 16:
        raise RuntimeError("Unexpected module status reply")
    used, state, base, value = struct.unpack("<4I", reply)
    if used > 4 or (used == 0) != (state == 0):
        raise RuntimeError("Invalid module slot status")
    return used, state, base, value


def validate_fpm(data):
    if len(data) < 32 or len(data) > STAGING_MAX or len(data) % 4:
        raise ValueError("FPM file is outside the camera staging size limit")
    magic, version, oldbase, image_bytes, fixups, entry, diag, restart = struct.unpack_from("<8I", data)
    if (magic != PLUGIN_MAGIC or version not in (1, 2) or oldbase != 0x10000000 or
            image_bytes < 128 or image_bytes > PLUGIN_MAX or
            len(data) != 32 + image_bytes + fixups * 16 or fixups > 4096 or
            entry >= image_bytes or entry & 3 or diag > image_bytes - 128 or diag & 3 or
            (version == 2 and (not restart or restart >= image_bytes or restart & 3 or
                               restart == entry))):
        raise ValueError("Invalid FPM header or slot layout")
    return version, image_bytes, fixups


def load_module(link, path):
    data = path.read_bytes()
    validate_fpm(data)
    before = status(link)
    if before[0] >= 4:
        raise RuntimeError("All four module slots are occupied")
    if before[0] and before[1] != 4:
        raise RuntimeError("The current top module must be stopped before loading another")
    upload(link, data)
    reply = link.exchange(CMD_LOAD)
    if len(reply) != 16:
        raise RuntimeError("Unexpected module load reply")
    result = struct.unpack("<4I", reply)
    if result[1] != 2 or result[3]:
        raise RuntimeError(f"Module did not start cleanly (state={result[1]}, error={result[3]})")
    return result


def stop_and_reclaim(link, timeout):
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        state = status(link)
        if state[0] == 0:
            return state
        link.exchange(CMD_STOP)
        state = status(link)
        if state[1] == 4:
            identity = link.exchange(CMD_IDENTITY)
            if len(identity) != 16:
                raise RuntimeError("Unexpected module identity reply")
            used, identical_state, base, generation = struct.unpack("<4I", identity)
            if (used, identical_state, base) != state[:3] or not generation:
                raise RuntimeError("Module changed while stopping; not reclaiming")
            result = link.exchange(CMD_RETIRE, struct.pack("<2I", base, generation))
            if len(result) != 16:
                raise RuntimeError("Unexpected reclaim reply")
            final = status(link)
            if final[0] != used - 1:
                raise RuntimeError("Module reclaim was not confirmed")
            return final
        time.sleep(0.1)
    raise TimeoutError("Module did not stop and reclaim before timeout")


def stop_module(link, timeout):
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        current = status(link)
        if current[0] == 0 or current[1] == 4:
            return current
        link.exchange(CMD_STOP)
        time.sleep(0.1)
    raise TimeoutError("Module did not reach the stopped state before timeout")


def restart_settings(link, squeeze, mirror, rotate, tap):
    current = status(link)
    if current[0] == 0 or current[1] != 4 or current[3]:
        raise RuntimeError("Display module must be stopped and restorable before changing settings")
    identity = link.exchange(CMD_IDENTITY)
    used, state, base, generation = struct.unpack("<4I", identity)
    if (used, state, base) != current[:3] or not generation:
        raise RuntimeError("Module identity changed before settings update")
    squeeze_milli = {"1": 1000, "1.333": 1333, "1.6": 1600, "2": 2000}[squeeze]
    flags = int(mirror) | (int(rotate) << 1) | (int(tap) << 2)
    config = struct.pack("<4sII", b"FPR1", base, squeeze_milli) + struct.pack("<I", flags)
    upload(link, config)
    reply = link.exchange(CMD_RESTART)
    if len(reply) != 16:
        raise RuntimeError("Unexpected module restart reply")
    restarted = struct.unpack("<4I", reply)
    if restarted[1] != 2 or restarted[2] != base or restarted[3]:
        raise RuntimeError("Display settings restart was not confirmed")
    return restarted


def diagnostic_windows(link):
    snapshot = link.exchange(CMD_SNAPSHOT)
    if len(snapshot) < 20:
        raise RuntimeError("Incomplete camera diagnostic snapshot")
    magic, count, generation = struct.unpack_from("<4s2I", snapshot)
    if (magic != b"DIA1" or not 1 <= count <= 4 or not generation or
            len(snapshot) != 12 + count * 8):
        raise RuntimeError("Invalid camera diagnostic snapshot")
    windows = tuple(struct.iter_unpack("<2I", snapshot[12:]))
    if any(not 0 < size <= 4096 or not 0x40000000 <= base <= 0x80000000 - size
           for base, size in windows):
        raise RuntimeError("Invalid camera diagnostic window")
    return windows


def read_span(link, command, at, size):
    request = struct.pack("<2I", at, size)
    reply = link.exchange(command, request)
    if len(reply) != 8 + size or reply[:8] != request:
        raise RuntimeError("Unexpected camera diagnostic span")
    return reply[8:]


def lut_preflight(link, build, timeout):
    path = build / "probe.fpm"
    receipt = json.loads((build / "build.json").read_text())
    payload = path.read_bytes()
    version, _, _ = validate_fpm(payload)
    fields = receipt.get("lut_preflight")
    offset, = struct.unpack_from("<I", payload, 24)
    if (version != 1 or not fields or len(fields) != 28 or
            sha256(payload).hexdigest() != receipt["payload_sha256"] or
            payload[32 + offset:36 + offset] != b"FHMD"):
        raise ValueError("Expected a verified build of the LUT preflight probe")
    if status(link)[0]:
        raise RuntimeError("LUT preflight requires an empty module stack")
    loaded = load_module(link, path)
    identity = status(link, CMD_IDENTITY)
    if identity[:3] != loaded[:3] or not identity[3]:
        raise RuntimeError("Could not identify the loaded LUT preflight probe")
    try:
        stopped = stop_module(link, timeout)
        expected_stop = (identity[0], 4, identity[2], identity[3])
        if stopped[:3] != expected_stop[:3] or status(link, CMD_IDENTITY) != expected_stop:
            raise RuntimeError("The LUT preflight probe changed during stop")
        data = b"".join(read_span(link, CMD_READ_MODULE, offset + start, 32)
                        for start in range(0, 128, 32))
        if status(link, CMD_IDENTITY) != expected_stop:
            raise RuntimeError("The LUT preflight probe changed during readback")
        magic, phase, probe_kind, changes, *values = struct.unpack("<4I28I", data)
        if (magic, phase, probe_kind) != (0x444d4846, 3, 0x32505349) or changes >> len(values):
            raise RuntimeError("Unexpected LUT preflight reply")
    finally:
        current = status(link, CMD_IDENTITY)
        if (current[0], current[2], current[3]) == (identity[0], identity[2], identity[3]):
            if stop_and_reclaim(link, timeout)[0]:
                raise RuntimeError("The LUT preflight probe did not return the stack to empty")
        else:
            raise RuntimeError("Could not confirm LUT preflight slot ownership for cleanup")
    return {"stable": not changes,
            "changed": [fields[i][0] for i in range(28) if changes & (1 << i)],
            "values": {name: value for (name, _, _), value in zip(fields, values)},
            "slots_used": 0}


HDR_GEOMETRY_OFFSET = 680
HDR_GEOMETRY_SIZES = {1: (4 + 52) * 4, 2: (4 + 57) * 4}


def decode_hdr_geometry(data):
    if len(data) not in HDR_GEOMETRY_SIZES.values():
        raise ValueError("Incomplete HDR geometry snapshot")
    native_magic, native_phase, native_detail, _, geo_magic, version, phase = struct.unpack_from("<7I", data)
    if not native_magic:
        return {"state": "loading"}
    if (native_magic != 0x444D4846 or geo_magic != 0x314F4547 or
            len(data) != HDR_GEOMETRY_SIZES.get(version)):
        raise ValueError("Unexpected HDR geometry snapshot format")
    if native_phase == 0xEE:
        return {"state": "installation-failed", "detail": native_detail}
    if phase in (0, 1):
        return {"state": "ready" if phase == 1 and native_phase == 1 else "loading"}
    if phase != 2:
        raise ValueError("Unexpected HDR geometry snapshot state")

    words = struct.unpack_from("<52I", data, 16)
    begin, a, b, bayer, gain, writer = words[18:24]
    sizes = tuple(words[10:14])
    x, y, w, h = words[14:18]
    errors = []
    modes = {2: "HDR"} if version == 1 else {0: "DNG+H", 2: "HDR"}
    if words[6] not in modes or sizes != (9520, 6328, 2384, 1584):
        errors.append("Unexpected file plan or output size")
    if not (0 < begin < min(a, b, bayer) and len({a, b, bayer}) == 3 and
            max(a, b, bayer) < gain < writer):
        errors.append("A complete A/B submission was not observed before gain")
    if not w or not h or x + w > sizes[0] or y + h > sizes[1]:
        errors.append("Unexpected native JPEG crop")
    if words[9] > 9999:
        errors.append("Unexpected saved JPEG number")
    report = {
        "state": "saved",
        "mode": modes.get(words[6], "unknown"),
        "tables_available_before_gain": not errors,
        "errors": errors,
        "filename": f"SDIM{words[9]:04d}.JPG",
        "sequence": dict(zip(("begin", "table_a", "table_b", "bayer", "before_gain", "jpeg_writer"),
                             (begin, a, b, bayer, gain, writer))),
        "jpeg_size": list(sizes[:2]),
        "map_size": list(sizes[2:]),
        "jpeg_crop": [x, y, w, h],
        "table_banks": [words[26] if a else None, words[27] if b else None],
        "table_a": {"control": words[28], "entries": list(struct.unpack_from("<19H", data, 16 + 29 * 4))}
                   if a else None,
        "table_b": {"control": words[39], "entries": list(struct.unpack_from("<24H", data, 16 + 40 * 4))}
                   if b else None,
    }
    if version == 2:
        alignment, micros, raw_w, raw_h, publication = struct.unpack_from("<5I", data, 16 + 52 * 4)
        states = ("missing-tables", "applied", "identity", "unsupported-profile")
        if alignment >= len(states) or not publication or publication % 2:
            raise ValueError("Unexpected alignment status or incomplete diagnostic snapshot")
        report.update(alignment=states[alignment], alignment_us=micros, raw_size=[raw_w, raw_h])
    return report


def hdr_geometry_report(link):
    windows = diagnostic_windows(link)
    base, size = windows[-1]
    report_size = size - HDR_GEOMETRY_OFFSET
    if (len(windows) != 4 or report_size not in HDR_GEOMETRY_SIZES.values() or
            read_span(link, CMD_READ_WINDOW, base, 4) != b"ULG1"):
        raise RuntimeError("The camera is not running the HDR geometry diagnostic package")
    raw = b"".join(read_span(link, CMD_READ_WINDOW, base + HDR_GEOMETRY_OFFSET + offset,
                             min(32, report_size - offset))
                   for offset in range(0, report_size, 32))
    return decode_hdr_geometry(raw)


def boot_timing_report(link):
    from boot_timing import decode

    base, size = diagnostic_windows(link)[0]
    if size < 128:
        raise RuntimeError("Camera resident has no complete boot diagnostic window")
    data = b"".join(read_span(link, CMD_READ_WINDOW, base + offset, 32)
                    for offset in range(0, 128, 32))
    return decode(data)


def display_report(link):
    base, size = diagnostic_windows(link)[0]
    if size not in (160, 192, 200, 216):
        raise RuntimeError("Camera resident has no display diagnostic window")
    report = read_span(link, CMD_READ_WINDOW, base + 128, 32)
    if report[:4] != b"DSP1":
        raise RuntimeError("Unexpected display diagnostic reply")
    owner, picture, picture_core, touch, touch_core, gui, gui_core = struct.unpack_from("<7I", report, 4)
    states = ("unseen", "entered", "other-core", "gate-rejected", "admitted", "other-caller",
              "invalid-picture")
    if picture >= len(states) or touch >= len(states) or gui >= len(states):
        raise RuntimeError("Unknown camera display diagnostic state")
    picture_core = str(picture_core) if picture else "-"
    touch_core = str(touch_core) if touch else "-"
    gui_core = str(gui_core) if gui else "-"
    return (f"owner-core={owner} picture={states[picture]} picture-core={picture_core} "
            f"touch={states[touch]} touch-core={touch_core} "
            f"gui={states[gui]} gui-core={gui_core}")


def lut_boot_report(link):
    base, size = diagnostic_windows(link)[0]
    if size not in (192, 200, 216):
        raise RuntimeError("Camera resident has no LUT boot report")
    raw = read_span(link, CMD_READ_WINDOW, base + 160, 32)
    magic, phase, mode, resources, manager, region, cols, lut = struct.unpack("<4sIIiiiII", raw)
    phases = ("unrequested", "reading", "gui-pending", "applying", "active", "failed", "preflight-done",
              "input-rejected", "gui-install-failed")
    modes = ("disabled", "read-only-preflight", "apply", "fpsup-home-only")
    if magic != b"LUT1" or phase >= len(phases) or mode >= len(modes):
        raise RuntimeError("Unexpected LUT boot report layout")
    report = {"phase": phases[phase], "mode": modes[mode],
            "resources_result": None if resources == -0x80000000 else resources,
            "manager_result": None if manager == -0x80000000 else manager,
            "region_result": None if region == -0x80000000 else region,
            "colshare_file_bytes": cols, "lut_file_bytes": lut,
            "preflight_passed": mode == 1 and phase == 6 and resources == manager == region == 0
            and bool(cols and lut)}
    if size >= 200:
        magic, activation = struct.unpack("<4si", read_span(link, CMD_READ_WINDOW, base + 192, 8))
        if magic != b"LUT2":
            raise RuntimeError("Unexpected LUT activation report")
        report["activation_result"] = None if activation == -0x80000000 else activation
    if size == 216:
        magic, ready_tick, loader_tick, source = struct.unpack(
            "<4sIII", read_span(link, CMD_READ_WINDOW, base + 200, 16))
        if magic != b"LUT3" or source > 3:
            raise RuntimeError("Unexpected LUT startup timing report")
        report["loader_entry_tick_us"] = loader_tick
        report["lut_ready_tick_us"] = ready_tick if phase == 4 else None
        report["startup_source"] = ("legacy-autorun", "card-autorun", "warm-handoff", "settings-bootstrap")[source]
    return report


def gui_page_report(link):
    windows = diagnostic_windows(link)
    if len(windows) < 2 or windows[1][1] not in (128, 144):
        raise RuntimeError("Camera resident has no GUI snapshot")
    base, size = windows[1]
    data = b"".join(read_span(link, CMD_READ_WINDOW, base + offset, 32)
                    for offset in range(0, 128, 32))
    magic, version, error = struct.unpack_from("<4s2I", data)
    if magic != b"GUI1" or version != 1:
        raise RuntimeError("Unknown GUI snapshot layout")
    current, held = struct.unpack_from("<2I", data, 36)
    page = data[96:128].split(b"\0", 1)[0].decode("ascii", errors="replace")
    summary = (f"gui-page={page or 'unknown'} current={bool(current)} "
               f"held={bool(held)} snapshot-error={error}")
    if size == 144 and page == "Y2_5_1":
        valid, resource, cursor, flags = struct.unpack(
            "<4I", read_span(link, CMD_READ_WINDOW, base + 128, 16))
        if valid == 1 and resource in (1, 2):
            source = "stock" if resource == 1 else "redirected"
            summary += (f"\ntools-resource={source} reader-matched={bool(flags & 4)} "
                        f"reader-bytes={cursor} layout-tree={bool(flags & 1)} "
                        f"index-allocation={bool(flags & 2)}")
    return summary


def display_module_report(link, path):
    data = path.read_bytes()
    version, _, _ = validate_fpm(data)
    offset, = struct.unpack_from("<I", data, 24)
    if version != 2 or data[32 + offset:36 + offset] != b"FHMD":
        raise ValueError("Expected a display module FPM")
    identity = status(link, CMD_IDENTITY)
    if not identity[0] or identity[1] not in (2, 3, 4) or not identity[3]:
        raise RuntimeError("No active or stopped display module")
    timing = None
    if identity[1] == 4:
        command, start = CMD_READ_MODULE, offset
        if data[32 + offset + 128:32 + offset + 132] == b"HMT1":
            timing = read_span(link, command, start + 128, 24)
    else:
        windows = diagnostic_windows(link)
        base, size = windows[-1]
        sizes = {656, HDR_GEOMETRY_OFFSET}
        sizes.update(HDR_GEOMETRY_OFFSET + n for n in HDR_GEOMETRY_SIZES.values())
        if len(windows) != 4 or size not in sizes or read_span(link, CMD_READ_WINDOW, base, 4) != b"ULG1":
            raise RuntimeError("This resident cannot snapshot running module diagnostics")
        command, start = CMD_READ_WINDOW, base + 132 * 4
        if size >= 680:
            timing = read_span(link, command, start + 128, 24)
    leading = read_span(link, command, start, 36)
    config = read_span(link, command, start + 36, 12)
    details = (read_span(link, command, start + 48, 16) +
               read_span(link, command, start + 64, 24))
    counts = struct.unpack("<7I", read_span(link, command, start + 88, 28))
    touch_count, menu_state, menu_flags = struct.unpack(
        "<3I", read_span(link, command, start + 116, 12))
    if status(link, CMD_IDENTITY) != identity:
        raise RuntimeError("Display module changed during diagnostic read")
    magic, phase, filters, geometry_action, frame, result, committed, touch, tap = struct.unpack("<9I", leading)
    squeeze, flags, stage = struct.unpack("<3I", config)
    results = ("none", "committed", "unavailable", "stale", "restored", "unknown")
    stages = ("none", "lock", "snapshot", "route", "update")
    action, applied_taps = geometry_action & 0xff, geometry_action >> 8
    actions = ("none", "baseline", "refresh", "tap", "desqueeze")
    if (magic != 0x444D4846 or phase not in (1, 2, 3) or squeeze not in (1000, 1333, 1600, 2000) or
            flags & ~7 or result >= len(results) or stage >= len(stages) or action >= len(actions) or
            any(x > 1 for x in (frame, committed, touch, tap))):
        raise RuntimeError("Module diagnostics do not match the display layout")
    summary = (f"squeeze-milli={squeeze} flags={flags} frame-seen={frame} "
            f"frame-stage={stages[stage]} frame-result={results[result]} frame-committed={committed} "
            f"touch-seen={touch} touch-accepted={tap}")
    if struct.unpack_from("<I", details)[0] == 0x3147504c:
        _, prepared, installed, result = struct.unpack_from("<4I", details)
        summary += f"\nlive-pages-prepared={prepared:#x} installed={installed:#x} status={result:#x}"
        synced, = struct.unpack_from("<I", details, 24)
        summary += f" icon-sync-status={synced}"
    elif struct.unpack_from("<I", details)[0] == 0x31465042:
        _, requested, address, released = struct.unpack_from("<4I", details)
        summary += f"\npage-buffer-requested={requested} address={address:#x} released={bool(released)}"
        rebuilt, used = struct.unpack_from("<2I", details, 16)
        if rebuilt or used:
            summary += f" rebuilt-pages-mask={rebuilt:#x} used-bytes={used}"
    elif struct.unpack_from("<I", details)[0] == 0x31574c49:
        _, result, yielded, task, detail = struct.unpack_from("<5I", details)
        summary += (f"\nisp-task-window={'observed' if result == 0 else 'unavailable'} "
                    f"status={result} yielded={yielded} rejected-task={task} task-state={detail}")
    elif struct.unpack_from("<I", details)[0] == 0x3152434c:
        _, selects, caller, row, native, commits, setting, effective, selection = struct.unpack_from("<9I", details)
        summary += (f"\nlut-selects={selects} caller={caller:#x} row={row} native={native} "
                    f"commits={commits} setting={setting:#x} effective={effective} "
                    f"enabled={bool(selection & 1)} notified={bool(selection & 2)}")
    elif any(details):
        selector, fmt, masks, layer, *geometry = struct.unpack("<10I", details)
        def pair(word):
            return f"{word & 0xffff}x{word >> 16}"
        rects = [f"{pair(area)}@{pair(origin)}/{pair(bounds)}"
                 for bounds, area, origin in (geometry[:3], geometry[3:])]
        summary += f"\nselector={selector} format={fmt} picture-layer={layer} "
        if action:
            summary += f"geometry={actions[action]} prior-accepted-crop={pair(masks) if masks else 'unknown'} "
        else:
            summary += (f"cache-valid={masks >> 24} submitted={masks & 0x3f:#04x} "
                        f"overlay-requests={masks >> 6 & 3:#x} enabled={masks >> 8 & 0x3f:#04x} "
                        f"gates={masks >> 16 & 0x3f:#04x} ")
        summary += f"input={rects[0]} output={rects[1]}"
    if timing and timing.startswith(b"HMT1"):
        _, loaded, first_idle, core_ready, ui_ready, active = struct.unpack("<4s5I", timing)
        summary += (f"\nhdr-menu module-us={loaded} first-idle-us={first_idle} "
                    f"main-qs-ready-us={core_ready} live-view-ready-us={ui_ready} gui-work-us={active}")
    if any(counts):
        total, applied, lock, snapshot, route, update, zoom = counts
        summary += (f"\nframes={total} applied={applied} lock-rejected={lock} "
                    f"snapshot-rejected={snapshot} route-rejected={route} update-rejected={update} "
                    f"last-zoom={zoom}")
    if touch_count:
        summary += f"\ntouch-records-single={touch_count}"
    if menu_state in (0x49434f00, 0x49434f01):
        if menu_state == 0x49434f01 and menu_flags > 25:
            raise RuntimeError("Stock icon probe returned an unsupported value")
        registration = f" icon-register-status={applied_taps - 256}" if applied_taps >= 256 else ""
        images = f" icon-image-status={(filters >> 16) - 1}" if filters >> 16 else ""
        return summary + (f"\nstock-color-icon={menu_flags}" if menu_state & 1 else
                          "\nstock-color-icon=unavailable") + f" resident-icon-bytes={filters & 0xffff}" + registration + images
    menu_states = ("not-observed", "no-arguments", "other-origin", "valid-event",
                   "deferred", "installed", "failed", "stopped")
    registration_stage = (menu_flags >> 8) & 255
    if menu_state >= len(menu_states) or registration_stage > 11:
        raise RuntimeError("Unknown native menu diagnostic state")
    menu_bits = (("prepared", 1), ("registered", 2), ("subscribed", 4),
                 ("page-installed", 8), ("fault", 16), ("gui-owner", 32),
                 ("expected-origin", 64), ("event-present", 128))
    menu_ready = ",".join(label for label, bit in menu_bits if menu_flags & bit) or "none"
    summary += f"\nnative-menu={menu_states[menu_state]} menu-steps={menu_ready}"
    if registration_stage == 11:
        summary += " hdr-icons=load-failed"
    elif registration_stage == 10:
        phases = ("idle", "allocate", "prepare", "preflight", "install", "ready", "live-view")
        pages = ("Main", "QS Common", "QS STILL", "Live view")
        waits = ("none", "cache-busy", "current-layout", "held-layout", "tree-range", "tree-referenced")
        phase, page, wait = (menu_flags >> 16) & 15, (menu_flags >> 20) & 15, menu_flags >> 24
        if phase >= len(phases) or page >= len(pages) or wait >= len(waits):
            raise RuntimeError("Unknown HDR menu diagnostic state")
        summary += f" hdr-page={pages[page]} phase={phases[phase]} wait={waits[wait]}"
    elif registration_stage:
        stages = ("", "register", "lookup-after-register", "descriptor", "subscribe",
                  "initial-selection", "lookup", "color-resources", "color-files", "lut-card-recipe")
        summary += f" menu-registration={stages[registration_stage]} detail={menu_flags >> 16:#x}"
    elif menu_states[menu_state] == "installed":
        trees = ("unobserved", "layout-mismatch", "row-absent", "row-present")
        tree = menu_flags >> 24
        if tree >= len(trees):
            raise RuntimeError("Unknown native Tools tree diagnostic state")
        summary += f" tools-tree={trees[tree]}"
    if geometry_action:
        summary += f" geometry-taps-applied={applied_taps}"
    if filters:
        names = ("record", "view", "layout", "page", "held", "pending", "outside-picture")
        rejected = ",".join(name for index, name in enumerate(names, 1) if filters & (1 << index))
        summary += f"\ntouch-filters={rejected or hex(filters)}"
    return summary


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    action = parser.add_mutually_exclusive_group(required=True)
    action.add_argument("--status", action="store_true")
    action.add_argument("--boot-timing", action="store_true",
                        help="Read the resident startup phases over USB")
    action.add_argument("--hdr-geometry", action="store_true",
                        help="Read the Fine single-HDR geometry diagnostic")
    action.add_argument("--display-report", action="store_true",
                        help="Read picture and touch entry states from the display resident")
    action.add_argument("--gui-page-report", action="store_true",
                        help="Read the active native GUI page name")
    action.add_argument("--display-module-report", type=Path, metavar="FPM",
                        help="Read the display module's frame and touch results")
    action.add_argument("--lut-preflight", type=Path, metavar="BUILD",
                        help="Run the read-only LUT preflight and reclaim its slot")
    action.add_argument("--lut-boot-report", action="store_true",
                        help="Read the LUT boot resource preflight over USB")
    action.add_argument("--load", type=Path, metavar="FPM")
    action.add_argument("--stop", action="store_true", help="Stop the top module but keep its slot")
    action.add_argument("--stop-and-reclaim", action="store_true")
    action.add_argument("--settings", action="store_true",
                        help="Restart the stopped display module with new settings")
    parser.add_argument("--squeeze", choices=("1", "1.333", "1.6", "2"), default="1")
    parser.add_argument("--mirror", action="store_true")
    parser.add_argument("--rotate-180", action="store_true")
    parser.add_argument("--tap-zoom", action="store_true")
    parser.add_argument("--timeout", type=float, default=120)
    args = parser.parse_args()
    try:
        if not 0 < args.timeout <= 600:
            raise ValueError("Timeout must be between 1 and 600 seconds")
        import usb.core
        import usb.util

        try:
            import libusb_package
            backend = libusb_package.get_libusb1_backend()
        except ImportError:
            backend = None

        devices = list(usb.core.find(find_all=True, idVendor=0x1003, idProduct=0xc442,
                                     backend=backend))
        if len(devices) != 1:
            raise RuntimeError("Connect exactly one fp L with USB control selected")
        device = devices[0]
        try:
            interface = device.get_active_configuration()[(0, 0)]
            kind = (interface.bInterfaceClass, interface.bInterfaceSubClass,
                    interface.bInterfaceProtocol)
            endpoints = {ep.bEndpointAddress for ep in interface
                         if ep.bmAttributes & 3 == 2}
            if kind != (255, 255, 255) or not {0x01, 0x82} <= endpoints:
                raise RuntimeError("The camera's resident USB interface is unavailable")
            usb.util.claim_interface(device, 0)
            link = Link(device)
            if args.boot_timing:
                print(json.dumps(boot_timing_report(link), indent=2))
                return
            if args.hdr_geometry:
                print(json.dumps(hdr_geometry_report(link), indent=2))
                return
            if args.display_report:
                print(display_report(link))
                return
            if args.gui_page_report:
                print(gui_page_report(link))
                return
            if args.display_module_report:
                print(display_module_report(link, args.display_module_report))
                return
            if args.lut_preflight:
                print(json.dumps(lut_preflight(link, args.lut_preflight, args.timeout), indent=2))
                return
            if args.lut_boot_report:
                print(json.dumps(lut_boot_report(link), indent=2))
                return
            if args.status:
                result = status(link)
            elif args.load:
                result = load_module(link, args.load)
            elif args.stop:
                result = stop_module(link, args.timeout)
            elif args.stop_and_reclaim:
                result = stop_and_reclaim(link, args.timeout)
            else:
                result = restart_settings(link, args.squeeze, args.mirror,
                                          args.rotate_180, args.tap_zoom)
            print(f"slots-used={result[0]} top-state={result[1]} detail={result[3]}")
        finally:
            usb.util.dispose_resources(device)
    except (ImportError, OSError, RuntimeError, TimeoutError, ValueError, KeyError, struct.error) as exc:
        parser.exit(1, f"Module operation failed: {exc}\n")


if __name__ == "__main__":
    main()
