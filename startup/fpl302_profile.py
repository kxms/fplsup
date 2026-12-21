"""fp L 3.02 cold-loader restore profile shared by the resident and packager."""

BOOT = 0xc03fa090
ECHO = 0xc03d9bb8
SLOT = 0xc0bd2544

# Ordered stock sections preserve the existing observer and USB journal ABI.
RESTORE_SITES = (
    (0xc0d03a24, 4),
    (0xc003178c, 4),
    (0xc01e3f84, 4),
    (0xc0bd288c, 4),
    (0xc055a8c0, 4),
    (0xc05255ec, 4),
    (0xc012cde8, 8),
    (0xc01f570c, 8),
    (0xc042c1b8, 8),
    (0xc042c838, 8),
    (0xc0433300, 8),
    (0xc0427758, 8),
    (0xc04276b0, 8),
    (0xc0427638, 8),
    (0xc042d9e8, 8),
    (0xc042e230, 8),
    (0xc04337b8, 8),
    (0xc03b0f48, 8),
    (0xc04276f4, 8),
    (0xc032f3e8, 8),
    (0xc0199724, 8),
    (0xc0103ea8, 8),
    (0xc02c1720, 8),
    (0xc019838c, 8),
    (0xc02c1ae0, 8),
    (0xc02c1b20, 8),
    (0xc068ef28, 8),
    (0xc068efac, 8),
    (0xc02d4a20, 8),
    (0xc02d4ad4, 8),
    (0xc02d4b28, 8),
    (0xc02c16a0, 8),
    (0xc0698a68, 8),
    (0xc032f3d0, 8),
    (0xc0424768, 8),
    (0xc04247c8, 8),
    (0xc03be6ac, 8),
    (0xc02d4d98, 8),
    (0xc02c1764, 8),
    (0xc02c17a4, 8),
    (0xc02d4f30, 8),
    (0xc037f1e4, 4),
    (0xc037ed84, 4),
    (0xc042ea78, 8),
    (0xc02c1878, 8),
    (0xc02d39a0, 8),
    (0xc02c17d0, 8),
    (0xc02c3e20, 8),
    (0xc0144c38, 8),
    (0xc037d1d0, 8),
    (0xc0148800, 8),
    (0xc013ede8, 8),
    (0xc0164df8, 8),
    (0xc04276ec, 8),
    (0xc0189720, 8),
    (0xc0194c78, 8),
    (0xc0149550, 8),
    (0xc01b4f38, 8),
    (0xc03fa090, 408),
    (0xc03d9bb8, 80),
    (0xc0bd2544, 4),
)

JOURNAL_BYTES = 4 + sum(8 + size for _, size in RESTORE_SITES)

# The screen-flip/preview bridge installs two resident-owned native entries.
# Keep these out of the default card profile until that optional resident is
# selected; its matching boot journal must include both original prologues.
DISPLAY_RESTORE_SITES = (
    (0xc02ed140, 8),  # fp L 3.02 picture message handoff
    (0xc050f408, 8),  # fp L 3.02 TouchOperationObserver method
)
DISPLAY_JOURNAL_BYTES = JOURNAL_BYTES + sum(8 + size for _, size in DISPLAY_RESTORE_SITES)

COLOR_RESTORE_SITES = (
    (0xc06be268, 8),
    (0xc06be2b8, 8),  # Fixed COLOR display value
    (0xc06be388, 8),  # Adjustable COLOR display value
    (0xc06be338, 8),  # COLOR key preview row conversion
    (0xc007332c, 8),
    (0xc0106a00, 8),  # YGAM Thumb writer entry
    # CKNEE enable/refresh words must restore before table pointers.
    (0xc0b6f7cc, 4),
    (0xc0b74f18, 4),
    (0xc0b757ac, 4),
    (0xc0b6e790, 8),
    (0xc0b748a4, 8),
    (0xc0b7514c, 8),
)


COLOR_FILE_VIEW_SITE = (0xc05e1dcc, 8)

HDR_GEOMETRY_RESTORE_SITES = (
    (0xc039b170, 8),
    (0xc068fc84, 8),
    (0xc068fd30, 8),
    (0xc042ea4c, 8),
    (0xc01a7760, 8),
    (0xc01b55b8, 8),
)


LCD_RESTORE_SITE = (0xc00dbcd8, 8)
EARLY_POFF_SITE = (0xc0023dd8, 8)


# Original instruction pairs, bulb timer constant and menu getter for M/B.
EXPOSURE_RESTORE_SITES = (
    (0xc031c660, 8), (0xc0214290, 8), (0xc0910c98, 4), (0xc0737658, 4),
)


FOCAL_PRESENTER_SITE = (0xc2e058c4, 4)


def restore_profile(display_hooks=False, color_hooks=False, color_file_views=False, lcd_restore=False,
                    *, hdr_geometry=False, extended_exposure=False):
    if extended_exposure and not (display_hooks and hdr_geometry and lcd_restore):
        raise ValueError("Extended exposure requires the combined photo profile")
    if lcd_restore and not display_hooks:
        raise ValueError("LCD restore requires the display resident")
    if hdr_geometry and not display_hooks:
        raise ValueError("HDR geometry restoration requires the display resident")
    if color_file_views and not color_hooks:
        raise ValueError("The fpSup file-view entry requires the COLOR journal")
    if color_hooks and not display_hooks:
        raise ValueError("The COLOR journal requires the display resident")
    if not display_hooks:
        return RESTORE_SITES, JOURNAL_BYTES
    base = tuple((0xc05255f0, size) if address == 0xc055a8c0 else (address, size)
                 for address, size in RESTORE_SITES)
    color_sites = COLOR_RESTORE_SITES if color_hooks else ()
    file_sites = (COLOR_FILE_VIEW_SITE,) if color_file_views else ()
    hdr_sites = HDR_GEOMETRY_RESTORE_SITES if hdr_geometry else ()
    sites = (base[:-3] + DISPLAY_RESTORE_SITES + ((LCD_RESTORE_SITE,) if lcd_restore else ()) +
             color_sites + file_sites + hdr_sites + ((EARLY_POFF_SITE,) if lcd_restore else ()) +
             (EXPOSURE_RESTORE_SITES + (FOCAL_PRESENTER_SITE,) if extended_exposure else ()) + base[-3:])
    return sites, 4 + sum(8 + size for _, size in sites)
