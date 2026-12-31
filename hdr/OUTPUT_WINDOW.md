# HDR 裁切接口 / HDR crop interface v1

独立模块只需包含 [output_window.h](output_window.h)，调用 `fpl_hdr_plan_window()` 即可预检。无需向 HDR 注册比例、模块名或固件地址。接口只做计算，不会改相机设置。模块仍需让原厂拍摄管线输出对应的画面和 JPEG 裁切窗口，HDR 从同一次曝光的实际参数读取。

Include the header in a C11 module. No HDR registration, linked library or camera access is needed for planning. The helper has no side effects on the camera. Your module controls the crop through the native still pipeline. Loader v4 HDR reads the resolved Bayer window, developed YUYV canvas and primary JPEG descriptor for the same shot.

## 最小示例 / Example

```c
#include "output_window.h"

bool plan_crop(uint32_t canvas_w, uint32_t canvas_h,
               uint32_t x, uint32_t y, uint32_t w, uint32_t h,
               struct fpl_hdr_output *result)
{
    const struct fpl_hdr_window frame = {
        .canvas_width = canvas_w, .canvas_height = canvas_h,
        .x = x, .y = y, .width = w, .height = h,
    };
    return fpl_hdr_plan_window(&frame, result);
}
```

从项目根目录编译时加 `-Ihdr`。可用 `FPL_HDR_OUTPUT_WINDOW_VERSION` 检查接口版本。失败时返回 `false`，输出保持原值，仅在成功后使用结果。

Pass `-Ihdr` from the project root. Check `FPL_HDR_OUTPUT_WINDOW_VERSION` at compile time. A failed call returns `false` and leaves the output unchanged. Consume results only on success.

| 画面 / Pipeline | canvas_w, canvas_h | x, y, w, h | map_w × map_h |
| --- | --- | --- | --- |
| 原图 / Full canvas | 9520, 6328 | 0, 0, 9520, 6328 | 2384 × 1584 |
| ISP 已裁 / Already cropped upstream | 8128, 5400 | 0, 0, 8128, 5400 | 2032 × 1352 |
| 编码时裁 / JPEG-only panorama | 9520, 6328 | 0, 1408, 9520, 3512 | 2384 × 872 |
| 偏心、奇数边 / Off-center, odd size | 6240, 4144 | 123, 75, 4571, 2997 | 1136 × 752 |

## 坐标与限制 / Contract

- 画布使用显影后的 YUYV 实际宽高。左上角为 (0, 0)，沿右、下方向增加。窗口宽高是像素数。已在 ISP 应用的裁切或混合变焦无需再次换算。
- Use the developed YUYV canvas before JPEG cropping, in stored orientation. Width must be even, 160–9520. Height can be 120–6328. Use pixel counts from the top left, positive right and down. Any nonempty integer rectangle inside the canvas is valid, including odd offsets, odd extents and 1×1. Do not reapply upstream zoom or sensor margins.
- `grid_w/grid_h` 表示整幅采样网格。`map_w/map_h` 是最终增益图尺寸。16×8 对齐只作用于增益图，不改变主 JPEG 的范围或宽高。
- The grid covers the canvas. Only the gain map is aligned to 16×8 blocks, with one block minimum. `x0/y0` are the first sample center and `dx/dy` the increments in unsigned Q16 grid units measured from the grid's upper left edge. A full canvas starts at (0.5, 0.5) with unit steps. Most callers only need `map_w/map_h`.
- 预检通过只表示坐标有效。相机仍需支持对应的 RAW 读出、ISP 处理和 JPEG 编码。单独在写文件时裁照片，HDR 无法获知这个变化。新尺寸需实拍确认。
- Planning does not guarantee hardware support. Preserve the native primary output identity and exposure ownership. A crop applied privately after encoding is invisible to HDR. Unknown RAW layouts, missing geometry, invalid buffers or unavailable ISP resources can leave the native SDR JPEG in place. Validate new profiles on camera, checking the secondary gain map and edge alignment.

## 项目回归测试 / Repository regression

Run from the fpLSup source root. These tests exercise planning, both native output layouts, matching of RAW and JPEG windows, and in-place resampling against a floating-point reference.

```sh
cc -O2 -std=c11 -Wall -Wextra -Werror -fsanitize=address,undefined \
  -fno-sanitize-recover=all hdr/test_still_output.c hdr/still_output.c \
  hdr/photo_capture_plan.c hdr/capture_geometry.c hdr/uhdr_gainmap.c \
  -lm -o /tmp/fpl-test-window
/tmp/fpl-test-window
```
