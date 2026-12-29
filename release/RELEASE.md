# fpLSup v0.1.0-preview.13

- XPan (65:24) and 1.17× center crop are available under Photo features. HDR now follows the developed image and JPEG crop. On fp L 3.02 we verified HDR JPEGs at 9520×5352, 9520×6328, 9520×3512 and 8128×5400. The two new crops still need checks at smaller sizes and with DNG+H.
- [Testing](https://kxms.github.io/fplsup-downloads/tools/card-composer/#testing) offers seven optional modules by @suntorytimed. Our checks cover builds and emulation. Please try one at a time and use the linked PRs for feedback.

- 「照片功能」新增 XPan（65:24）和 1.17× 中央裁切。HDR 根据实际显影尺寸和 JPEG 裁切范围生成增益图。已在 fp L 3.02 实拍验证 9.5K 下的 16:9、3:2、XPan 和 1.17× HDR JPEG。小尺寸和 DNG+H 组合仍待验证。
- 「测试」提供 @suntorytimed 的七个独立模块，默认关闭。我们完成了编译和模拟测试，欢迎逐个试用，在对应 PR 反馈。

Before updating, back up your card. Remove previous feature BINs, including renamed copies such as `Test.BIN`. Keep your LUT library and settings. Only use trusted modules. CRC checks detect corruption but cannot authenticate code.

更新前请备份卡，移走旧功能 BIN，包括改名的 `Test.BIN`，保留 LUT 库和设置。只安装可信来源的模块，CRC 校验无法验证代码来源。

The 500-second M/B limit in photo packages remains experimental. See the [instructions](README.en.md) before use.

照片包的 M 挡和 B 门 500 秒上限仍属实验功能，请先阅读[说明](README.zh-CN.md)。
