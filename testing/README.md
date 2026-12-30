# Community testing · 社区测试

[Select test modules in the composer](https://kxms.github.io/fplsup-downloads/tools/card-composer/#testing)

These opt-in builds come from Stefan Weiberg (@suntorytimed). The seven PRs remain open. The links below identify the source snapshots, independent of later changes to a pull request. All use the shared v4 files in `features/`.

| Module | Build | Source | Feedback |
| --- | --- | --- | --- |
| [flicker, banding and row noise reduction](flicker/README.md) | `FLICKER.BIN` | [773e122b](https://github.com/kxms/fplsup/commit/773e122b1541e23f39778e0e3f98282863f6b9a6) | [PR #4](https://github.com/kxms/fplsup/pull/4) |
| [phase-detection AF-C tracking and an eye crosshair](autofocus/README.md) | `AF-C.BIN` | [d40729b0](https://github.com/kxms/fplsup/commit/d40729b036e33f948105152f8603182c3af536b6) | [PR #5](https://github.com/kxms/fplsup/pull/5) |
| [film grain for JPEGs](grain/README.md) | `GRAIN.BIN` | [b1f13954](https://github.com/kxms/fplsup/commit/b1f13954304ccdfd7d6d1b3cec412d23df63c1e2) | [PR #6](https://github.com/kxms/fplsup/pull/6) |
| [color filters for Monochrome](monofilter/README.md) | `MONO.BIN` | [9e1d6c4a](https://github.com/kxms/fplsup/commit/9e1d6c4a053e085d9cc416f4979c790164299e80) | [PR #7](https://github.com/kxms/fplsup/pull/7) |
| [halation for JPEGs](halation/README.md) | `HALO.BIN` | [ca5b59a8](https://github.com/kxms/fplsup/commit/ca5b59a889492141f57fbb568788e0ef47ecd268) | [PR #8](https://github.com/kxms/fplsup/pull/8) |
| [double exposure](doubleexp/README.md) | `DOUBLE.BIN` | [3be6e9ed](https://github.com/kxms/fplsup/commit/3be6e9eda4a5427e4266298546b0a00b64653d51) | [PR #9](https://github.com/kxms/fplsup/pull/9) |
| [Highlight Guard for P, A and S](highlight/README.md) | `HIGHLGT.BIN` | [152c4f00](https://github.com/kxms/fplsup/commit/152c4f0041892556e8b2d138d3418054c6a3168e) | [PR #10](https://github.com/kxms/fplsup/pull/10) |

Use the bin from your downloaded `SD/fpSup/` folder with its matching loader and UI. Keep your LUTs and settings. When updating, remove any previous copies of feature BINs, including renamed copies. The loader accepts up to 32 feature modules within a shared 256 KiB allocation budget. To disable a test, remove its BIN with the camera off, then restart.

请使用同一下载包中的启动文件、菜单和模块。更新时移走旧功能 BIN 和改名副本，保留 LUT 和配置。最多加载 32 个独立功能模块，共用 256 KiB 分配额度。关闭相机后从卡上移走对应 BIN，重新开机即可停用。

When reporting results, include the lens, shooting mode, file format, enabled modules, steps and observed result. Avoid sharing personal details in sample photos.

## Local builds

The original PR instructions use paths relative to their branches. Here the module directories are under `testing/`. For example, from the fpLSup root with Unicorn installed, run

```sh
python3 features/build_standalone.py testing/grain dist/GRAIN.BIN
PYTHONPATH=features python3 testing/grain/test_grain.py MAIN.bin dist/GRAIN.BIN
```

For the menu test use the original photo UI input before adding the subpage. The composer supplies the subpage in photo packages and flat settings in ordinary LUT packages.
