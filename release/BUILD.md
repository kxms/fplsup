# Build the fpLSup card composer

The full site uses six compiled cores for 240 base selections. Eleven optional modules are built once from crop/, eyefocus/, camerainfo/ and testing/. Their BINs and instructions are appended in the browser. The photo page is extended by features/build_menu_page.py. Three ordinary cores cover Instant Start, Fast Start and both together. Three photo cores cover HDR, Hybrid Zoom and both together. Photo cores always support both startup modes.

The browser verifies the pinned base ZIP and compressed parts, checks the raw SHA-256 of optional modules, and generates the final ZIP with an updated `SHA256.json`. No card ZIPs are stored on the site.

## Inputs

Run from the project root with Python 3, Clang, a local SIGMA fp L 3.02 MAIN image and the pinned upstream inputs. Prepare the following inputs with the builders in `lut/`.

| Input | Builder |
| --- | --- |
| `SERVICES` | `build_loader_services.py --optional-lut` |
| `RUNTIME` | `prepare_upstream_runtime.py` with LUT `0.1.10test` and the upstream CinemaDNG gain rule |
| `EMPTY_LIBRARY` | `build_runtime_fixture.py`, with no cube options |
| `COLSHARE` | `build_upstream_colshare.py` |
| `HOME_CARD` | `build_fpl_upstream_loader.py` |
| `MANAGER` | fp L `COLOR.BIN` built by `build_manager_page.py` |

See [source attribution](../THIRD_PARTY_NOTICES.md) for the upstream revisions. Some LUT builders also need local Sigma fp 5.02 MAIN and fp L 3.02 DATA images. The stock file-view input to `build_upstream_colshare.py` comes from the matching pinned fpSup source tree.

Build both LUT profiles. For the adjustable profile use `--independent-mode` with both the runtime and COL-Share builders, then build its own empty library. Both profiles use the same ordinary SERVICES directory. The ordinary loader accepts the exact four-byte marker `OFF1` in `FPLLUT.CFG` to skip LUT and home setup. The other profiles still require a valid LUT pair.

Rebuild both service objects when changing feature capacity. The SD reader accepts up to 32 independent features (64 KiB per block, 256 KiB total including 64 bytes of alignment allowance per block). The home menu, COL-Share and LUT have separate reservations.

Build PHOTO_SERVICES separately without `--optional-lut`. Generate `PHOTO_SERVICES/photo-home.bin` with `lut/build_photo_pages.py`. Use the HDR menu rebased against the full shared Tools pool and the matching NBR quality icons. Keep all inputs outside the output directory.

## Build

```sh
python3 release/build_preview.py FPL_MAIN.bin dist --upstream FPSUP_CHECKOUT \
  --lut-offline SERVICES RUNTIME EMPTY_LIBRARY COLSHARE HOME_CARD MANAGER \
  --lut-adjustments-offline SERVICES ADJ_RUNTIME ADJ_LIBRARY ADJ_COLSHARE HOME_CARD MANAGER \
  --photo PHOTO_SERVICES HOME_CARD HDR_MENU ICONS
```

Omit `--photo` for the 144 ordinary recipes. The builder generates the full Tools menu once, with edits for every subset. The loader activates the rows supplied by the BINs on the card. A photo-only update needs one full Tools build per changed photo core. Use `hdr/build_photo_zoom_card.py --components-only` followed by `release/add_photo_options.py SITE BUILD HDR_MENU ICONS FEATURES` to refresh all 32 recipes for that core.

## Verify and stage

Serve the output over HTTPS or localhost. Serve `.deflate` parts as opaque binary files without a Content-Encoding override. The browser regression requires Google Chrome and Node.js. It downloads all 240 selections and 16 optional-module packages to a temporary directory, checks the ZIPs with Python, and removes the downloads.

```sh
work=$(mktemp -d)
npm install --prefix "$work" playwright-core
cp release/test_dynamic.mjs "$work/"
node "$work/test_dynamic.mjs" dist release/verify_downloads.py
```

For a release, include the corresponding source archive referenced by `index.html`, the license and third-party notices. Use a clean staging directory. Keep source firmware, card backups, logs and test downloads outside it. Upload referenced components before switching the manifest. Preserve parts needed by cached manifests during deployment.

Build the [bilingual manual](../display/menu_preview/README.md) with the new
photo packages. On the downloads site, keep the card composer at
`tools/card-composer/` and install the web guide at the root. Before generating
checksums, copy both PDF editions alongside the composer and check that the
version in its source link matches the archive.

```sh
cp "$OUT/fpLSup.html" "$PAGES/index.html"
cp "$OUT/output/pdf/fpLSup-zh.pdf" "$OUT/output/pdf/fpLSup-en.pdf" dist/
```

Hardware checks include cold and warm restarts with LUT disabled and enabled, USB photo transfer, developer USB mode, menu changes when a module is removed or renamed, and focal length display while turning the zoom ring.
