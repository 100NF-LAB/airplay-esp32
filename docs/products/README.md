# ANYPLAY Cube 与 DSPBOX Pro

两款 ESP32-S3 主控共享 `main`，通过产品配置编译。`origin` 是
`100NF-LAB/airplay-esp32`，`upstream` 是 `rbouteiller/airplay-esp32`。
源工程提交和 DSPBOX 0.7.8 未提交改动的快照见
[迁移来源](../migration/sources.json)。源工程目录继续保留。
迁移首轮（更名前）的固件来源、校验值和软件验证范围见
[2026-10-24 迁移验收记录](../migration/validation-2026-10-24.md)。
当前产品身份与最新本地包见
[ANYPLAY Cube 型号身份与 main 合入验证](../migration/validation-anyplay-cube-2026-10-24.md)。
重新打包后的源码提交、名称和校验值以对应包内的 `manifest.json` 为准。

| 项目 | ANYPLAY Cube | DSPBOX Pro |
| --- | --- | --- |
| 产品 ID / 应用项目名 | `anyplay-cube` | `dspbox-pro` |
| 机器型号 / 显示名 | `ANYPLAY_Cube` / ANYPLAY Cube | `DSPBOX_Pro` / DSPBOX Pro |
| 初始产品版本 | 0.1.0 | 0.7.8 |
| 输出 | I2S，44.1 kHz | S/PDIF GPIO15，44.1 kHz |
| 外接控制器 | 独立 ESP32 A2DP 发送端 | BP1048 |
| 控制 UART TX / RX | GPIO17 / GPIO18 | GPIO17 / GPIO18 |
| 显示 | 无 | SH1106 OLED，SDA40 / SCL41 |

两款均为 DIO、80 MHz、16 MB Flash、Octal PSRAM。使用原分区表：
OTA0 `0x20000/0x300000`、OTA1 `0x320000/0x300000`、SPIFFS
`0x620000/0x1E0000`。DSPBOX RGB_SEL 为 GPIO47。ANYPLAY Cube I2S 接线详见
[发送端协议与接线](anyplay/bluetooth-output.md)，BP1048 文档见
[UART 协议](dspbox-pro/uart_protocol.md)。

ANYPLAY Cube 原名 AnyPlay。每个 ANYPLAY 型号使用独立产品 ID、应用项目名和
发布标签前缀；Cube 统一使用 `anyplay-cube`，为后续型号保留独立的 OTA 身份。
新设备默认名称为 `ANYPLAY Cube`，配网热点为 `ANYPLAY_Cube-Setup`；
已保存在 NVS 中的设备名称继续保留。

## 构建

正式产品构建固定 **ESP-IDF v5.5.5**，Python 3.10 或更高版本。先按官方安装流程
安装对应工具并导出环境，再在仓库根目录执行。首次克隆需初始化子模块：

```powershell
git submodule update --init --recursive
# 本机安装位置；其他机器使用其自己的 ESP-IDF 5.5.5 安装位置。
$env:IDF_TOOLS_PATH = 'C:\Espressif'
. C:\esp\v5.5.5\esp-idf\export.ps1

python scripts/product.py build anyplay-cube --fresh
python scripts/product.py package anyplay-cube
python scripts/product.py build dspbox-pro --fresh
python scripts/product.py package dspbox-pro
```

Linux/macOS 在 ESP-IDF 目录运行 `. ./export.sh` 后，使用相同 Python 命令。
产品构建目录为 `build/products/<产品 ID>`，生成的 sdkconfig 也在该目录。
默认值依次来自公共配置、ESP32-S3 配置、`products/<产品 ID>/sdkconfig.defaults`。
开发时可省略 `--fresh` 增量构建；正式打包要求本次构建从干净默认配置开始。

`products/<产品 ID>/version.txt` 是产品版本的唯一来源。根目录 `version.txt`
保留上游版本；WebUI 分别显示产品版本与 AirPlay 上游版本。
修改默认值后使用 `--fresh`，避免旧 sdkconfig 覆盖新默认值。

构建记录包含真实源码指纹（包括尚未提交的源码）、Git 提交、组件锁文件及子模块。
打包会拒绝构建后源码或配置发生变化的情况。发布前先提交代码，再干净构建、打包。
若升级 ESP-IDF 或组件依赖导致锁文件更新，先审查并提交锁文件，再重新正式构建。

## 固件包与升级

输出为 `dist/<产品 ID>-<版本>/`、同名 ZIP 和 ZIP SHA256。包内包括：

- `<产品 ID>-ota.bin`：同产品后续应用 OTA；不会更新 SPIFFS。
- `storage.bin`：匹配的 WebUI/文件系统镜像。
- `images/` 与 `upgrade-flash-args.txt`：分段升级，保留 NVS，并初始化 OTA 启动选择。
- `factory.bin`：新机工厂合并镜像，包含填充区，会覆盖原有 NVS。
- `manifest.json`：源码、工具链、产品信息、配置、地址、大小及 SHA256。

首次迁移旧设备使用分段升级包，同时写入应用和 SPIFFS。确认设备端口及芯片后，
在解压包目录运行（将 `PORT` 替换为实际端口）：

```powershell
python -m esptool --chip esp32s3 --port PORT write_flash '@upgrade-flash-args.txt'
```

不要整片擦除。分段包跳过 NVS 区，保留 Wi-Fi、设备名称、音量和配对设置。
已有自定义设备名优先于产品默认名称。

迁移后应用 OTA 在擦写前校验固件产品身份；ANYPLAY Cube 与 DSPBOX Pro 不能互刷，
旧 `airplay2-receiver` 通用镜像和迁移初期的 `anyplay` 身份镜像也会被拒绝。
已使用旧 `anyplay` 身份固件的设备，首次改用 Cube 时通过分段烧录同时更新应用
和 SPIFFS，保留 NVS；旧产品 OTA 身份与 Cube 不互相兼容。
网页根据产品 ID 和 `webui_schema` 校验资源兼容性；单纯版本差异只在系统信息中提示，
不阻止兼容的应用 OTA。页面协议或资源更新时同步升级 SPIFFS。

## ANYPLAY Cube 发送端

原始 ESP32 发送端保持独立工程，继续使用其自己的 ESP-IDF 6.1。
主控包记录兼容协议 `A2DP-UART/1.2`，不自动打包外部工作目录中的固件。
确需双板组合包时：

```powershell
python scripts/product.py package anyplay-cube --transmitter-manifest PATH_TO_MANIFEST
```

外部清单须提供 `protocol`、`version`、`source.commit`（完整 40 位提交）、
`source.dirty=false`，以及 `artifacts` 数组中的相对 `file` 与 `sha256`。
文件必须在清单目录内且哈希匹配。来源有未提交修改时，先在发送端工程完成版本固定；
不能用旧 HEAD 表示当前工作区。

## 开发、验证与同步上游

```powershell
python scripts/test_host.py
python -m unittest discover -s tests -p 'test_*.py'
node --test tests/*.cjs
```

C 主机测试需要本机 C 编译器及 cJSON。默认通过 `CC`/PATH 和
`IDF_PATH/components/json/cJSON` 查找；可使用 `--cc`、`--cjson` 显式指定。
测试覆盖 ANYPLAY Cube UART/音量、DSPBOX 模式切换限音、OTA 写入前校验及产品界面隔离。
它们不替代实机音频、升级持久化与 OLED 验收。

公共逻辑修改必须构建两个产品。UART 后端编译期互斥；ANYPLAY Cube 的音量交接与 DSPBOX
满幅 S/PDIF/外设音量路径分别保留。通用上游板使用 generic 产品，继续由原 CI 验证。
DSPBOX 增强显示单独编译，不替换上游通用 OLED 实现。

每次同步先获取上游，在临时分支合并，再通过双产品及通用板检查：

```powershell
git fetch upstream --tags
git switch main
git switch -c sync/upstream-YYYYMMDD
git merge upstream/main
```

解决冲突后运行测试、双产品干净构建及所需硬件回归，再将同步分支合入 `main`。
产品版本按各自发布节奏更新，标签为 `anyplay-cube-vX.Y.Z` 和 `dspbox-pro-vX.Y.Z`；
发布工作流要求标签版本与产品版本文件一致，且提交位于 `main` 历史中。
上游 `v*` 标签继续用于上游流程，不能用作两款产品的发布标签。

## 实机验收记录模板

每次记录产品、固件提交/哈希、硬件版本、发送端版本（如有）及测试结果。
本次迁移未自动执行刷写；以下项目需由实际设备测试后填写。

| 项目 | ANYPLAY Cube | DSPBOX Pro |
| --- | --- | --- |
| 从旧固件升级后 NVS/配对/设备名保留 | 待验收 | 待验收 |
| 启动、配网、AirPlay 播放/暂停/重连 | 待验收 | 待验收 |
| 音量、静音、重启持久化 | 待验收 | 待验收 |
| 发送端重启、AVRCP 回退、持续播放 | 待验收 | 不适用 |
| BP1048 模式切换限音、休眠唤醒 | 不适用 | 待验收 |
| OLED 开机图、中文、音量与休眠 | 不适用 | 待验收 |

历史测试来源见 [AnyPlay 迁移前验证记录](anyplay/bluetooth-validation.md)。
