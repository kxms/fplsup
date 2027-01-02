# Community testing · 社区测试

[Select test modules in the composer](https://kxms.github.io/fplsup-downloads/tools/card-composer/#testing)

These opt-in builds come from Stefan Weiberg (@suntorytimed). Eight modules are available for testing. The links below identify the source snapshots, independent of later changes to a pull request. All use the shared v4 files in `features/`.

| Module | Build | Source | Feedback |
| --- | --- | --- | --- |
| [flicker, banding and row noise reduction](flicker/README.md) | `FLICKER.BIN` | [482cb2d0](https://github.com/suntorytimed/fplsup/commit/482cb2d0cccfaed63531d270304c432f4840e94b) | [PR #4](https://github.com/kxms/fplsup/pull/4) |
| [phase-detection AF-C tracking](autofocus/README.md) | `AF-C.BIN` | [7bdef3d4](https://github.com/suntorytimed/fplsup/commit/7bdef3d4089c7f173dff346397d1627937c54bf0) | [PR #5](https://github.com/kxms/fplsup/pull/5) |
| [film grain for JPEGs](grain/README.md) | `GRAIN.BIN` | [fed9aa10](https://github.com/suntorytimed/fplsup/commit/fed9aa100abaf617972af9630e478a40295ccb8f) | [PR #6](https://github.com/kxms/fplsup/pull/6) |
| [color filters for Monochrome](monofilter/README.md) | `MONO.BIN` | [01e9f73a](https://github.com/suntorytimed/fplsup/commit/01e9f73a0c226400ebf7526002c10837dfabd6a0) | [PR #7](https://github.com/kxms/fplsup/pull/7) |
| [halation for JPEGs](halation/README.md) | `HALO.BIN` | [0ff625b6](https://github.com/suntorytimed/fplsup/commit/0ff625b64a8f96eec8b5a5df5bea11ea115928b0) | [PR #8](https://github.com/kxms/fplsup/pull/8) |
| [double exposure](doubleexp/README.md) | `DOUBLE.BIN` | [5566ce91](https://github.com/suntorytimed/fplsup/commit/5566ce9111e6f959835001ef7fb53a310781dbc8) | [PR #9](https://github.com/kxms/fplsup/pull/9) |
| [Highlight Guard for P, A and S](highlight/README.md) | `HIGHLGT.BIN` | [2f8a4465](https://github.com/suntorytimed/fplsup/commit/2f8a4465be876f3b109630b1a29be8d464408dea) | [PR #10](https://github.com/kxms/fplsup/pull/10) |
| [Trap Focus](trapfocus/README.md) | `TRAP.BIN` | [1928b430](https://github.com/suntorytimed/fplsup/commit/1928b43096e44c5f0c0eb8a329e9788bf1e1c73c) | [PR #15](https://github.com/kxms/fplsup/pull/15) |

Use the bin from your downloaded `SD/fpSup/` folder with its matching loader and UI. Keep your LUTs and settings. When updating, remove any previous copies of feature BINs, including renamed copies. The loader accepts up to 32 feature modules within a shared 256 KiB allocation budget. To disable a test, remove its BIN with the camera off, then restart.

请使用同一下载包中的启动文件、菜单和模块。更新时移走旧功能 BIN 和改名副本，保留 LUT 和配置。最多加载 32 个独立功能模块，共用 256 KiB 分配额度。关闭相机后从卡上移走对应 BIN，重新开机即可停用。

The eye crosshair now comes from Eye Focus (`EYE.BIN`). Remove older AF-C copies before installing it. Trap Focus can release the shutter automatically. Use single drive and switch it off when finished.

眼部十字标记现由「眼部对焦辅助」提供，安装前请移走旧版 AF-C。陷阱对焦会自动触发快门，请选单张模式，用完关闭。

When reporting results, include the lens, shooting mode, file format, enabled modules, steps and observed result. Avoid sharing personal details in sample photos.

## Local builds

The original PR instructions use paths relative to their branches. Here the module directories are under `testing/`. For example, from the fpLSup root with Unicorn installed, run

```sh
python3 features/build_standalone.py testing/grain dist/GRAIN.BIN
PYTHONPATH=features python3 testing/grain/test_grain.py MAIN.bin dist/GRAIN.BIN
```

For the menu test use the original photo UI input before adding the subpage. The composer supplies the subpage in photo packages and flat settings in ordinary LUT packages.
