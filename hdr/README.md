# On-Camera Ultra HDR JPEG (`hdr/`)

In-camera ISO 21496-1 + Ultra HDR JPEG generator for **SIGMA fp L (firmware 3.02)**.

Hooks the native still-processing / DNG-development pipeline (`0xc04276ec` 14-bit Bayer submit, `0xc042ea78` JPEG encoder, `0xc0698a68` scatter-gather file writer) to:
1. Extract 14-bit MSB-first packed linear Bayer RAW highlights (`raw_fmt=1`, `9536×6344`).
2. Compare against the camera's full-res YUYV SDR frame (`9520×6328`) with midtone exposure anchoring, smoothstep highlight weighting (`0.18..0.50`), NEON 5-tap binomial smoothing, adaptive 99.9th-percentile quantization range (`[0.5, 4.0]` EV), and a SIGMA BF-derived scene-adaptive APL headroom limiter (`EV_cap = clamp(0.8 * ((2 - p)^2 - 2*q), 0.50, 2.60)` EV from linear SDR bright fraction `p = P(Y > 0.178)` and clipped-within-bright fraction `q = P(Y > 0.847 | Y > 0.178)`), capping emitted `GainMapMax` / `HDRCapacityMax` metadata (floored at `0.50` EV) while preserving full `[0..255]` gain-map highlight gradation.
3. Encode a `595×396` (`scale=16`, or `scale=8` below 4000 px) baseline grayscale gain-map JPEG via ARMv7 NEON AAN FDCT.
4. Splice XMP (`hdrgm:` + `Container:Directory`), ISO 21496-1 APP2, CIPA DC-007 MPF, and the secondary gain-map JPEG cleanly into the writer's 5-node scatter-gather list.

Runs hot DSP loops and bulk DRAM access through the firmware's cached MMU mirror (`+0x80000000`), adding **~0.37–0.40 s** on camera for 61 MP stills and in-camera DNG develop.

## Build & Host Verification

```bash
# Build FPM1 plugin (fpl_hdr.fpm)
python3 hdr/build_hdr_plugin.py

# Run freestanding C + NEON benchmark and unit tests
cc -O2 -Wall -Wextra -Ihdr hdr/test_uhdr.c hdr/uhdr_gainmap.c hdr/uhdr_jpeg_enc.c hdr/uhdr_mux.c -lm -o hdr/build/test_uhdr
./hdr/build/test_uhdr

# Verify ImageIO / CoreImage HDR rendering on macOS
clang -O2 -fobjc-arc -framework Foundation -framework ImageIO -framework CoreImage -framework CoreGraphics \
  -Ihdr hdr/verify_imageio.m hdr/uhdr_gainmap.c hdr/uhdr_jpeg_enc.c hdr/uhdr_mux.c -lm -o hdr/build/verify_imageio
./hdr/build/verify_imageio samples/SDIM0072.JPG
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
