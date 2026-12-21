#!/usr/bin/env python3
"""Build the single-owner HDR/photo-zoom update for an installed LUT card.

Build locally without accessing the camera or writing to the card.
"""
import argparse
import json
from pathlib import Path
import struct
import subprocess
import sys
import zipfile

ROOT = Path(__file__).resolve().parents[1]


def run(*arguments):
    subprocess.run([str(x) for x in arguments], cwd=ROOT, check=True)


def build(main, services, home_card, tools, menu, icons, output, features='both', components_only=False):
    output = output.resolve()
    if output.exists():
        raise ValueError('Choose a new output directory')
    output.mkdir(parents=True)
    display, capture, card = (output / name for name in ('display', 'capture', 'card'))
    run(sys.executable, 'hdr/build_hdr_plugin.py', '--out', capture,
        '--quality-modes', '--geometry-diagnostic', '--photo-zoom')
    run(sys.executable, 'display/build_module.py', display, '--menu-candidate', tools, '--limit-to-menu',
        '--hdr-menu-assets', menu, '--hdr-menu-main', main,
        '--hybrid-zoom-62k', '--hybrid-zoom-settings', *(['--hybrid-only'] if features == 'hybrid' else []))
    run(sys.executable, 'usb/build_card.py', main, card, '--release-profile', '--display-hooks',
        '--instant-start', '--settings-fast-start', '--display-boot', display / 'display.fpm',
        '--hdr-boot', capture / 'fpl_hdr.fpm', '--hdr-menu-asset', menu / 'quality-pages.hqr',
        '--hdr-menu-icons', icons, '--hdr-fpsup-menu', services, home_card,
        '--zoom-fpsup-menu', services, home_card, '--zoom-retain-card-lut', '--photo-features', features,
        *(['--components-only'] if components_only else []))

    receipt = json.loads((card / 'card-build.json').read_text())
    component = json.loads((card / 'component.json').read_text())
    resident = json.loads((card / 'resident-build/build.json').read_text())
    if receipt['startup_variant'] != 'combined' or receipt['layout']['journal_bytes'] != 1644:
        raise ValueError('Both starts and all existing HDR/LCD restore entries are required')
    # The presenter pointer must be restored on both warm and cold restarts.
    image = (card / 'FPLBOTH.BIN').read_bytes()
    end = 16 + 8 * struct.unpack_from('<I', image, 4)[0]
    pos = end
    saved = []
    for address, length in struct.iter_unpack('<II', image[16:end]):
        if address == 0xc2e058c4:
            saved.append(image[pos:pos+length])
        pos += length
    if saved != [struct.pack('<I', 0xc059ad60)]:
        raise ValueError('Missing or incorrect live-view focal presenter restore entry')
    if not all(resident.get(key) for key in
               ('photo_zoom_capture', 'native_zoom_lcd', 'hdr_geometry_diagnostic',
                'hdr_strength_menu', 'zoom_menu')):
        raise ValueError('The single joint capture module and shared settings are required')
    if resident.get('photo_features') != features:
        raise ValueError('Unexpected photo controls')
    payload = (card / 'resident-build/resident-owned.bin').read_bytes()
    for token, enabled in ((b'FPLHDR.CFG', features != 'hybrid'),
                           (b'HDR JPEG Quality', features != 'hybrid'),
                           (b'FPLZOOM.CFG', features != 'hdr'),
                           (b'Focal Length Display', features != 'hdr')):
        if (token in payload) != enabled:
            raise ValueError(f'Unexpected feature settings for {features}: {token!r}')
    if resident['continuous_test_worker']:
        raise ValueError('No experiment worker may be embedded in the camera card')
    if not resident['lut_loader_services']['autostart']:
        raise ValueError('The installed LUT pair must remain active')
    for name in component['files']:
        if (name.endswith(('.cube', '.CFG', 'LUT_v0.1.10test.BIN', 'COL-Share_v0.0.1test.BIN'))
                or '/LUTDATA/' in name):
            raise ValueError('The update must not replace LUTs, caches or preferences')
    if 'FPLBOTH.BIN' not in component['files']:
        raise ValueError('Combined start payload is missing')
    if components_only:
        if b'ctrl sleep ' in (card / 'fast-autorun.txt').read_bytes():
            raise ValueError('Unexpected startup delay')
        print(card / 'fast-receipt.json')
        return
    for name in ('standard.zip', 'fast.zip'):
        with zipfile.ZipFile(card / name) as archive:
            if archive.testzip():
                raise ValueError('Corrupt card archive')

    with zipfile.ZipFile(card / 'fast.zip') as archive:
        if b'ctrl sleep ' in archive.read('AutoRun.txt'):
            raise ValueError('Unexpected startup delay')
    print(card / 'fast.zip')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('main', 'services', 'home_card', 'tools', 'menu', 'icons', 'output'):
        parser.add_argument(name, type=lambda path: Path(path).resolve())
    parser.add_argument('--features', choices=('hdr', 'hybrid', 'both'), default='both')
    parser.add_argument("--components-only", action="store_true")
    args = parser.parse_args()
    try:
        build(**vars(args))
    except (OSError, ValueError, subprocess.CalledProcessError) as exc:
        parser.exit(1, f'Joint HDR/photo zoom build failed: {exc}\n')
