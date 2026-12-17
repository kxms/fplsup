# On-Camera Ultra HDR JPEG (`hdr/`)

In-camera ISO 21496-1 + Ultra HDR JPEG generator for **SIGMA fp L (firmware 3.02)**.

Hooks the native still-processing / DNG-development pipeline (`0xc04276ec` 14-bit Bayer submit, `0xc042ea78` JPEG encoder, `0xc0698a68` scatter-gather file writer) to:
1. On the validated full-frame 9.5K path, read black-corrected Bayer quads at inverse-mapped coordinates directly into the 2384×1584 grid. The CPU uses the same exposure's ISP tables while the native RAW is available. This replaces the intermediate unwarped grid and its subsequent bilinear resampling. Other sizes keep the two-pass path.
2. Downscale the camera's full-res YUYV SDR frame (`9520×6328` -> `2384×1584`) via the **ISP hardware YUV resizer** (`0xc01b2508`), then compute the gain map in-place using Q14/Q8 fixed-point math (`256`-entry `log2` LUT, 16-pixel NEON shadow-skip), midtone exposure anchoring, smoothstep highlight weighting (`0.18..0.50`), adaptive 99.9th-percentile quantization range (`[0.5, 4.0]` EV), a SIGMA BF-derived scene-adaptive APL headroom limiter (`EV_cap = clamp(0.8 * ((2 - p)^2 - 2*q), 0.50, 2.60)` EV from linear SDR bright fraction `p = P(Y > 0.178)` and clipped-within-bright fraction `q = P(Y > 0.847 | Y > 0.178)`), fused NEON Q8 quantization, and separable NEON 5×5 binomial smoothing into neutral-chroma (`Cb=Cr=128`) YUYV 4:2:2.
3. Encode the `2384×1584` gain map via the **ISP hardware JPEG encoder** (`0xc01a7108`, Q=90, `512 KB` buffer cap, trimming trailing DMA `0x00` padding after `FF D9`), with automatic fallback to the `scale=32` / ISP-resized preview (`640×424`) + NEON AAN FDCT path for small frames or low DRAM headroom.
4. Splice XMP (`hdrgm:` + `Container:Directory`), ISO 21496-1 APP2, CIPA DC-007 MPF, and the secondary gain-map JPEG cleanly into the writer's 5-node scatter-gather list.

Runs hot DSP loops and bulk DRAM access through the firmware's cached MMU mirror (`+0x80000000`), adding **~0.87 s** on camera for 61 MP stills at `2384×1584` (`~366 ms` Bayer unpack, `~107 ms` HW resize, `~366 ms` NEON gain-map + 5×5 smooth, `~29 ms` HW JPEG).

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
./hdr/build/verify_imageio samples/photo.jpg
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
