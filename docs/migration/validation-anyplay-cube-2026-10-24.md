# ANYPLAY Cube 型号身份与 main 合入验证

日期：2026-10-24（Asia/Shanghai）。迁移分支已通过合并提交 `12a76a0` 合入
本地 `main`。随后按型号拆分 ANYPLAY 身份，代码提交为
`f828de57886cb3a124faca493ba273d64e3ceb77`。
两款最终包均从该干净提交构建；本文及指南链接在打包后通过文档提交补充。

| 项目 | ANYPLAY Cube | DSPBOX Pro |
| --- | --- | --- |
| 产品 ID / OTA 应用项目名 | `anyplay-cube` | `dspbox-pro` |
| 机器型号 | `ANYPLAY_Cube` | `DSPBOX_Pro` |
| 产品版本 | 0.1.0 | 0.7.8 |
| 正式默认配置目录 | `products/anyplay-cube/` | `products/dspbox-pro/` |
| 发布标签 | `anyplay-cube-vX.Y.Z` | `dspbox-pro-vX.Y.Z` |

ANYPLAY 后续型号应各自增加产品 ID、OTA 项目名和发布标签，不能复用 Cube 的身份。
Cube 使用独立的 `PRODUCT_ANYPLAY_CUBE` 配置选项，后端位于
`main/products/anyplay_cube/`。既有 HTTP API 和 `/anyplay.js` 路径继续保留。
新设备默认名称为 `ANYPLAY Cube`，已保存在 NVS 中的名称继续保留。

## 软件检查

- 两款主控均使用 ESP-IDF 5.5.5 从干净默认配置构建并打包成功。
  实际应用描述分别核验为 `anyplay-cube/0.1.0` 与 `dspbox-pro/0.7.8`。
- 4 个 C 主机程序、8 项 Python 测试、2 个 Node WebUI 套件通过。
  OTA 缓冲与低内存流式路径均拒绝旧 `anyplay` 身份和模拟的其他 ANYPLAY 型号，
  拒绝时尚未调用 `esp_ota_begin` 或写入 Flash。
- 浏览器模拟设备检查覆盖两产品、中英双语、桌面与手机，保存 16 张截图；
  产品模块加载、品牌显示与能力隔离通过。
- 150 个项目 C/H 文件通过 clang-format 22.1.4，迁移整体 Git 空白检查通过，
  6 个工作流 YAML 解析通过。
- 两个包各 12 项文件的大小与 SHA256、ZIP 内容与校验值、源码指纹、
  应用身份、产品配置、SPIFFS 与构建产物一致性、工厂镜像分段和空白 NVS 边界通过。

## 最终包

| ZIP | 字节数 | SHA256 |
| --- | ---: | --- |
| `dist/anyplay-cube-0.1.0.zip` | 3,329,006 | `2da00d46d15b06383cf9f288e14b625e4e36e4356ba8ea080e0ab88361689e64` |
| `dist/dspbox-pro-0.7.8.zip` | 3,922,676 | `900472640c381d70efd7b1506dd95ce81108231a9adeb0870d443aff83f6795c` |

包内 `manifest.json` 提供全部产物校验值、配置、源码与烧录地址，旁有 ZIP 的
`.sha256` 文件。源指纹为
`30cd1091a6e1735720859a224df929c8b8a2b537297a92314190bf2b8322bfba`。
本机检查记录位于 `output/validation/cube-*.log`、
`output/validation/cube-package-verification.json` 和 `output/validation/web/`。
旧 AnyPlay 本地产物已移至 `dist/archive/legacy-anyplay/`；
首轮迁移的两个旧 ZIP 另保存在 `dist/archive/bdd37c8/`。
`dist/`、`build/` 与 `output/` 为本机生成目录，不随 Git 提交传输。

已使用旧 `anyplay` 身份固件的设备，首次进入 Cube 身份时，使用分段包同时烧录
应用和 SPIFFS，保留 NVS。旧身份与 Cube 不能互相执行应用 OTA。
后续使用同产品的 `anyplay-cube-ota.bin` 升级。
具体操作见[产品维护指南](../products/.agent/maintenance.md)。

本次只完成本地合并和软件验证，尚未推送、创建发布标签、运行远端 CI 或刷写设备。
实机验收项目继续按维护指南单独记录。
