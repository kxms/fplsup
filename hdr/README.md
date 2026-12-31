# On-Camera Ultra HDR JPEG (`hdr/`)

In-camera ISO 21496-1 + Ultra HDR JPEG generator for **SIGMA fp L (firmware 3.02)**.

Hooks the native still-processing / DNG-development pipeline (`0xc04276ec` 14-bit Bayer submit, `0xc042ea78` JPEG encoder, `0xc0698a68` scatter-gather file writer) to:
1. Loader v4 matches the native Bayer source and primary JPEG for one exposure. Sample the source into the developed canvas grid using that shot's ISP distortion tables. Retain two-pass alignment when fused sampling is unavailable.
2. Downscale the camera's full-res YUYV SDR frame (`9520×6328` -> `2384×1584`) via the **ISP hardware YUV resizer** (`0xc01b2508`), apply the final JPEG window to both aligned grids, then compute the gain map in-place using Q14/Q8 fixed-point math (`256`-entry `log2` LUT, 16-pixel NEON shadow-skip), midtone exposure anchoring, smoothstep highlight weighting (`0.18..0.50`), adaptive 99.9th-percentile quantization range (`[0.5, 4.0]` EV), a SIGMA BF-derived scene-adaptive APL headroom limiter (`EV_cap = clamp(0.8 * ((2 - p)^2 - 2*q), 0.50, 2.60)` EV from linear SDR bright fraction `p = P(Y > 0.178)` and clipped-within-bright fraction `q = P(Y > 0.847 | Y > 0.178)`), fused NEON Q8 quantization, and separable NEON 5×5 binomial smoothing into neutral-chroma (`Cb=Cr=128`) YUYV 4:2:2.
3. Encode the resulting gain map via the **ISP hardware JPEG encoder** (`0xc01a7108`). If geometry or buffer validation fails, keep the native JPEG.
4. Splice XMP (`hdrgm:` + `Container:Directory`), ISO 21496-1 APP2, CIPA DC-007 MPF, and the secondary gain-map JPEG cleanly into the writer's 5-node scatter-gather list.

Runs hot DSP loops and bulk DRAM access through the firmware's cached MMU mirror (`+0x80000000`), adding **~0.87 s** on camera for 61 MP stills at `2384×1584` (`~366 ms` Bayer unpack, `~107 ms` HW resize, `~366 ms` NEON gain-map + 5×5 smooth, `~29 ms` HW JPEG).

## Loader v4 crop integration

See [HDR crop interface v1](OUTPUT_WINDOW.md) for a standalone C header, coordinate examples and host regression tests. New aspect ratios use the actual canvas and JPEG window without registering presets in HDR.

## Build & Host Verification

```bash
# Build the capture engine used in the v4 photo pipeline
python3 hdr/build_hdr_plugin.py --quality-modes --geometry-diagnostic --photo-zoom

# Run the crop and capture tests with bounds and undefined-behavior checks
cc -O2 -std=c11 -Wall -Wextra -Werror -fsanitize=address,undefined \
  -fno-sanitize-recover=all hdr/test_still_output.c hdr/still_output.c \
  hdr/photo_capture_plan.c hdr/capture_geometry.c hdr/uhdr_gainmap.c \
  -lm -o /tmp/fpl-test-window
/tmp/fpl-test-window
```

## Composable Card Build (`compose` / `build_preview.py`)

Include directly in an SD-card resident build via `--hdr-boot`:

```bash
python3 usb/build_card.py /path/to/FPL_302_MAIN.bin /tmp/card-uhdr \
  --release-profile --instant-start --settings-fast-start --hdr-boot hdr/build/fpl_hdr.fpm
```

Or via `release/build_preview.py --selection` (`"hdr": true` in the `fplsup-302-v1` selection JSON), alongside LUT Manager, Display Tools, and USB developer tools.

## Hot-Loading Over USB (Camera Control Mode)

```bash
cc -O2 -Wall -Wextra $(pkg-config --cflags --libs libusb-1.0) hdr/fpl_hdr_ctl.c -o hdr/build/fpl_hdr_ctl
./hdr/build/fpl_hdr_ctl --load hdr/build/fpl_hdr.fpm
./hdr/build/fpl_hdr_ctl --diag hdr/build/fpl_hdr.fpm
./hdr/build/fpl_hdr_ctl --stop-and-reclaim
```

## Fused sampler check

Run from the repository root with a host C compiler.

```sh
cc -O2 -fsanitize=address,undefined hdr/test_fused_bayer.c hdr/fused_bayer.c -o /tmp/test_fused_bayer
/tmp/test_fused_bayer
```

The sampler checks RAW12, RAW14 and RAW16 packing, black subtraction, inverse scale, edge clamping and invalid coefficients. Camera acceptance for the combined long exposure build is pending. Compare high-contrast edges and corners as the sampling kernel differs from the previous two-pass implementation.
