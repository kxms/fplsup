# Build the fpLSup card composer

The composer is static HTML, CSS, and JavaScript. Build it locally with Python, Clang, a local fp L 3.02 MAIN image, and the validated fpSup inputs:

```sh
python3 release/build_preview.py FPL_MAIN.bin dist --upstream FPSUP_CHECKOUT \
  --lut-offline SERVICES RUNTIME EMPTY_LIBRARY COLSHARE HOME_CARD MANAGER
```

The compiler uses your local firmware image to generate the original menu and restore data needed by the card. See [SIGMA fp L firmware](https://www.sigma-global.com/en/support/firmware/fpl/) for the official update.

The composer builds the display menu from the pinned fpSup remapper for each selection. Prepare the LUT inputs with the builders in `lut/`.

| Input | Builder |
| --- | --- |
| `SERVICES` | `build_loader_services.py` |
| `RUNTIME` | `prepare_upstream_runtime.py` with LUT `0.1.10test` and the upstream CinemaDNG gain rule |
| `EMPTY_LIBRARY` | `build_runtime_fixture.py`, with no cube options |
| `COLSHARE` | `build_upstream_colshare.py` |
| `HOME_CARD` | `build_fpl_upstream_loader.py` |
| `MANAGER` | fp L `COLOR.BIN` built by `build_manager_page.py` |

See [source attribution](../THIRD_PARTY_NOTICES.md) for the upstream revisions. Some LUT builders also need local Sigma fp 5.02 MAIN and fp L 3.02 DATA images. The stock file-view input to `build_upstream_colshare.py` comes from the matching pinned fpSup source tree.

To include the new LUT option, build a second pair with
`--independent-mode` passed to both `prepare_upstream_runtime.py` and
`build_upstream_colshare.py`. Use the second runtime to build its empty library,
then supply those six inputs under `--lut-adjustments-offline` in addition to the
regular `--lut-offline` inputs. The composer allows either LUT version or
neither and defaults to the original version.

The output contains the composer and its ZIP downloads. Serve only the output directory to preview it. Keep the local firmware, camera data, and intermediate builds outside the site. Offline checks verify the downloads.

To add Ultra HDR, also pass `--hdr-menu-inputs DONOR QS_DONOR INDEX ICONS`.
Use the local seven-choice quality resources, the single-overlay QS donor, the
fp L 3.02 page index and the NBR from `hdr/build_quality_icons.py`.
The builder rebases the HDR pages into the shared string pool for each display
selection. Use `--hdr-only` to build the HDR additions for an existing composer.
Pass `--hdr-fpsup-menu SERVICES HOME_CARD` to include HDR Strength.
Rebuild SERVICES with the current `lut/build_loader_services.py` and use the same
SERVICES and HOME_CARD for both LUT profiles when supplying LUT inputs.

Some feature combinations still need camera testing.

## Photo options

Build TOOLS with `display/build_tools_menu_candidate.py --shared-pool --photo-pool` and the selected display flags. Reuse MENU rebased against the full Tools pool.
Generate `SERVICES/photo-home.bin` with `lut/build_photo_pages.py` using the fpSup checkout,
fp MAIN, fp L MAIN, baseline home resource and output path. Set FEATURES to `hdr`, `hybrid` or `both`. Start with a fresh composer
that includes both LUT variants without legacy HDR. Keep BUILD outside the site.

```sh
python3 hdr/build_photo_zoom_card.py MAIN SERVICES HOME_CARD TOOLS MENU ICONS BUILD --features FEATURES
python3 release/add_photo_options.py SITE BUILD MENU ICONS FEATURES
```

The first command builds an update for cards with LUT installed. The second packages
both LUT variants with the selected controls and optional USB tools. Repeat for each
feature selection and all eight display subsets with separate BUILD directories.

### Long exposure in photo packages

The combined 3.02 photo build includes the M and Bulb limit changes for both LUT profiles. The resident checks the original instructions and getter before applying the changes. The card journal includes four additional restore entries (56 bytes). Builds without the combined photo module keep the previous journal. No diagnostic hot-load slot is needed.
