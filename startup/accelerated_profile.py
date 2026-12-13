"""Verified fp L 3.02 bindings for the optional retained startup loader."""

from hashlib import sha256
from struct import unpack_from

from startup.prepare_fast_autorun import FP_L_MAIN_SHA256


MAIN_BASE = 0xC0000000
AUTORUN_CALL = 0xC03DA638
AUTORUN_ENTRY = 0xC03DA970
AUTORUN_STOCK = 0xEB0000CC
PARKED_LOADER = 0xC072DE64
INSTANT_ENTRY_OFFSET = 0x1A0
PARKED_END = 0xC072E060
PARKED_RECORD = 0xC072EFB4
PARKED_RECORD_BYTES = 48
PARKED_SOURCE = PARKED_RECORD + PARKED_RECORD_BYTES
PARKED_PAYLOAD = "FPLSTART.BIN"
SETTINGS_OBJECT = 0xC30751FC
SETTINGS_INIT = 0xC00221A8
SETTINGS_STORE = SETTINGS_OBJECT + 0x28
SETTINGS_STORE_BYTES = 0x200 - 0x28
# fp L 3.02 standalone cold loader for FPLFAST.BIN with a 256 KiB read cap.
LEGACY_SETTINGS_LOADER_BYTES = 436
LEGACY_SETTINGS_LOADER_MAGIC = 0x64526F3E
LEGACY_SETTINGS_LOADER_CHECKSUM = 0x6AE0FAD3
STORE_BOOTSTRAP = 0xC072F700
STORE_FINISH = 0xC072F080
STORE_HELPER_BYTES = 0x100
# The combined cached loader is 436 bytes. Keep its warm handoff in the
# same parked span used by the camera-verified standalone Instant package,
# immediately after the unchanged cached loader and before the LUT arena.
COMBINED_LOADER_BYTES = 436
COMBINED_WARM_ENTRY = PARKED_LOADER + COMBINED_LOADER_BYTES
AUTORUN_TABLE = 0xC2F30F24
AUTORUN_LINE = 0xC03DA9C0
AUTORUN_POP = 0xC0420FA8


def arm_branch(site: int, destination: int, *, link: bool) -> int:
    displacement = destination - site - 8
    if (site | destination) & 3 or not -(1 << 25) <= displacement < (1 << 25):
        raise ValueError("ARM branch target is not reachable")
    return (0xEB000000 if link else 0xEA000000) | ((displacement >> 2) & 0xFFFFFF)


def verify_combined_handoff(loader: bytes, handoff: bytes) -> None:
    """Validate the retained code's layout and fresh-result contract, without executing it."""
    def mov_half(value, *, high):
        return ((0xE340C000 if high else 0xE300C000) |
                ((value & 0xF000) << 4) | (value & 0xFFF))

    expected = (
        0xE92D4013, 0xE1A0400D, 0xE3CDD007,
        mov_half(PARKED_SOURCE & 0xFFFF, high=False),
        mov_half(PARKED_SOURCE >> 16, high=True),
        0xE3A02002, 0xE58C2000, 0xE50C2020,  # source 2, invalidate old init result
        arm_branch(COMBINED_WARM_ENTRY + 32, PARKED_LOADER, link=True),
        0xE1A0D004,
        mov_half(PARKED_RECORD & 0xFFFF, high=False),
        mov_half(PARKED_RECORD >> 16, high=True),
        0xE59C2010, 0xE3520001, 0xE8BD4013, 0x03A00000, 0x012FFF1E,
        arm_branch(COMBINED_WARM_ENTRY + 68, AUTORUN_ENTRY, link=False),
    )
    if (len(loader) != COMBINED_LOADER_BYTES or
            PARKED_LOADER + len(loader) != COMBINED_WARM_ENTRY or
            COMBINED_WARM_ENTRY + len(handoff) != PARKED_END or
            len(handoff) != 4 * len(expected) or
            unpack_from('<18I', handoff) != expected):
        raise ValueError('Combined handoff does not match the retained fresh-result contract')


def verify_parked_profile(firmware: bytes) -> None:
    if sha256(firmware).hexdigest() != FP_L_MAIN_SHA256:
        raise ValueError("Expected Sigma fp L firmware 3.02 MAIN")
    call = AUTORUN_CALL - MAIN_BASE
    entry = AUTORUN_ENTRY - MAIN_BASE
    expected_call = (0xE3020024, 0xE34C00BD, 0xE3A01001, AUTORUN_STOCK, 0xE3A02000, 0xEA000001)
    expected_entry = (0xE92D40F0, 0xE1A06000, 0xE1A07001)
    if (unpack_from("<6I", firmware, call - 12) != expected_call or
            unpack_from("<3I", firmware, entry) != expected_entry or
            arm_branch(AUTORUN_CALL, AUTORUN_ENTRY, link=True) != AUTORUN_STOCK):
        raise ValueError("fp L AutoRun dispatch differs from the verified binding")
    for start, end in ((PARKED_LOADER, PARKED_END), (PARKED_RECORD, PARKED_SOURCE + 4)):
        if any(firmware[start - MAIN_BASE:end - MAIN_BASE]):
            raise ValueError("Expected the parked loader and record spans to be empty in stock MAIN")


def verify_settings_profile(firmware: bytes) -> None:
    verify_parked_profile(firmware)
    fingerprints = (
        (SETTINGS_INIT, (0xE92D4010, 0xE30541FC, 0xE34C4307, 0xE2840E41)),
        (AUTORUN_LINE, (0xE92D4030, 0xE1A05000, 0xE1A04001, 0xE1A00004)),
        (AUTORUN_POP, (0xE300CF24, 0xE3002E38, 0xE34CC2F3, 0xE34C2042, 0xE59C021C)),
    )
    for address, expected in fingerprints:
        if unpack_from(f"<{len(expected)}I", firmware, address - MAIN_BASE) != expected:
            raise ValueError("fp L saved settings or AutoRun cleanup differs from the verified binding")
    for address in (STORE_BOOTSTRAP, STORE_FINISH):
        offset = address - MAIN_BASE
        if any(firmware[offset:offset + STORE_HELPER_BYTES]):
            raise ValueError("Expected the settings loader helper spans to be empty in stock MAIN")


def verify_combined_warm_span(firmware: bytes) -> None:
    if any(firmware[COMBINED_WARM_ENTRY - MAIN_BASE:PARKED_END - MAIN_BASE]):
        raise ValueError("Expected the combined warm handoff span to be empty in stock MAIN")
