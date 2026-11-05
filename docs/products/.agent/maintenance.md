# ANYPLAY Cube 与 DSPBOX Pro 架构、构建及维护

面向 Agent 和维护者。日常使用分别见 [ANYPLAY Cube](../anyplay/anyplay-cube/README.md)
和 [DSPBOX Pro](../dspbox/dspbox-pro/README.md)，技术资料入口见[索引](README.md)。

两款 ESP32-S3 主控共享 `main`，通过产品配置编译。`origin` 是
`100NF-LAB/airplay-esp32`，`upstream` 是 `rbouteiller/airplay-esp32`。
源工程提交和 DSPBOX 0.7.8 未提交改动的快照见
[迁移来源](../../migration/sources.json)。源工程目录继续保留。
迁移首轮（更名前）的固件来源、校验值和软件验证范围见
[2026-10-24 迁移验收记录](../../migration/validation-2026-10-24.md)。
当前产品身份与最新本地包见
[ANYPLAY Cube 型号身份与 main 合入验证](../../migration/validation-anyplay-cube-2026-10-24.md)。
重新打包后的源码提交、名称和校验值以对应包内的 `manifest.json` 为准。

| 项目 | ANYPLAY Cube | DSPBOX Pro |
| --- | --- | --- |
| 产品 ID / 应用项目名 | `anyplay-cube` | `dspbox-pro` |
| 机器型号 / 显示名 | `ANYPLAY_Cube` / ANYPLAY Cube | `DSPBOX_Pro` / DSPBOX Pro |
| 初始产品版本 | 0.1.0 | 0.7.8 |
| 输出 | I2S，44.1 kHz | S/PDIF GPIO15，44.1 kHz |
| 外接控制器 | 独立 ESP32 A2DP 发送端 | BP1048 |
| 控制 UART TX / RX | GPIO18 / GPIO17 | GPIO17 / GPIO18 |
| 显示 | 无 | SH1106 OLED，SDA40 / SCL41 |

两款均为 DIO、80 MHz、16 MB Flash、Octal PSRAM。使用原分区表：
OTA0 `0x20000/0x300000`、OTA1 `0x320000/0x300000`、SPIFFS
`0x620000/0x1E0000`。DSPBOX RGB_SEL 为 GPIO47。ANYPLAY Cube I2S 接线详见
[发送端协议与接线](../anyplay/.agent/bluetooth-output.md)，BP1048 文档见
[UART 协议](../dspbox/.agent/uart_protocol.md)。

Cube 的 RGB 数据脚继承 [ESP32-S3 默认配置](../../../config/sdkconfig.defaults.esp32s3)
中的 `CONFIG_LED_RGB_GPIO=48`；[产品配置](../../../products/anyplay-cube/sdkconfig.defaults)未覆盖该值。
[LED 驱动](../../../main/led.c)通过 RMT DMA 驱动五颗 WS2812，以 30 Hz 统一刷新，Cube 不使用 DSPBOX 的 `RGB_SEL`。
独立单色状态灯和错误灯默认均禁用（`CONFIG_LED_STATUS_GPIO=-1`、`CONFIG_LED_ERROR_GPIO=-1`）。
[灯效默认项](../../../main/Kconfig.projbuild)为播放时 VU、暂停时蓝色常亮（`0x000033`）、待机时熄灭；
第一颗 LOGO 状态由 RTSP 事件更新，律动延迟跟随播放时间偏移的绝对值；第 2–5 颗分别显示 BT、WIFI、MIC、POWER。
LOGO 与状态灯分别保存最高亮度，新设备默认为 100% 和 15%，夜间上限分别限制两者且不覆盖用户设置。
当前接线、状态灯及校准边界见[接入记录](../anyplay/.agent/board-bringup-2026-11-04.md)。
GPIO48 是数据输出，GPIO47 仅在 DSPBOX 用于选择 RGB 控制权。

ANYPLAY Cube 原名 AnyPlay。每个 ANYPLAY 型号使用独立产品 ID、应用项目名和
发布标签前缀；Cube 统一使用 `anyplay-cube`，为后续型号保留独立的 OTA 身份。
新设备默认名称为 `ANYPLAY Cube`，配网热点为 `ANYPLAY_Cube-Setup`；
已保存在 NVS 中的设备名称继续保留。

## 本地访问与响应式界面

两款产品共用响应式 WebUI，维护规则见[界面与文案规范](webui-standard.md)。
Cube 提供网络、蓝牙、音频、通用、系统五个入口；DSPBOX 隐藏没有连接管理功能的蓝牙页。
Cube 的编码、音量同步和播放时间偏移集中于音频页，DSPBOX 的屏幕设置归通用页。
Cube 提供 S3 软件均衡器；USB Host 因兼容性问题默认关闭，仅在编译启用后显示自动切换入口。
编译开关为 `products/anyplay-cube/sdkconfig.defaults` 中的 `CONFIG_ANYPLAY_CUBE_USB_HOST`，修改后使用 `--fresh` 重建。
DSPBOX 不显示这两个入口。
两款通用页提供日期时间和夜间模式，详见[功能说明与验收边界](time-night-eq-usb.md)。
上游通用板已有的硬件均衡器按能力保留。
桌面侧栏顶部依次显示图标、型号和版本，底部提供外观与语言；手机和平板将外观与语言放在
顶栏，底栏仅用于页面导航。浅色、深色、跟随系统三种外观在主页面、日志和通用均衡器页面保持一致。
下拉框与展开选项共用主题，支持键盘选择；设备参数按设置区保存，未保存编辑离开前须确认。
外观偏好保存在当前浏览器；IP、`.local` 和修改后的主机名属于不同站点，分别保存偏好。

接入同一局域网后，默认入口为 `http://<产品 ID>-<Wi-Fi STA MAC 后四位>.local/`，
MAC 使用小写十六进制并保留前导零。例如 `e0:72:a1:d4:0a:b0` 的 Cube 默认入口是
`http://anyplay-cube-0ab0.local/`。标签二维码应编码这个完整的 HTTP URL。
设备通过 mDNS 提供解析；客户端和网络须允许 mDNS，同一子网内的客户端隔离也可能
阻止访问。配网热点门户和 IP 入口继续可用。末四位不是全局唯一标识；遇到同名设备时，
页面显示 mDNS 实际生效的地址及冲突提示，不把预设标签地址误报为可用。

通用页的本地访问只显示主机名编辑框、保存与恢复默认按钮。AirPlay 显示名称与
访问主机名互不影响。主机名限 1–31 个 ASCII 字母、数字或连字符，首尾须为字母或
数字；大写统一转为小写，不包含 `.local` 后缀。
修改前须确认“修改后将无法通过产品标签上的二维码扫码进入”。保存后由用户主动重启，
新地址在确认对话框中显示，保存后显示“重启后生效”；恢复默认并重启后可重新使用标签二维码。
如果忘记自定义地址，可通过路由器设备列表中的 IP 或现有配网入口进入设置。

新增 NVS 字符串 `airplay/hostname` 仅保存主机名覆盖值。恢复默认仅删除该键，不更改
`device_name`、Wi-Fi、配对或音量设置。首次升级没有该键的设备采用新默认地址，
原有 AirPlay 名称保留；旧的名称派生地址不再保留为别名。

接口契约：`GET /api/system/info` 的 `info.network_access` 包含
`default_hostname`、`configured_hostname`、`active_hostname`、`restart_required`、
`mdns_available`、`hostname_conflict`。`POST /api/device/hostname` 接受
`{"hostname":"living-room"}` 或 `{"reset":true}`，两者互斥；成功返回
`{"success":true,"network_access":{...}}`。非法请求返回 HTTP 400，存储失败返回 HTTP 500，
失败响应包含 `success:false` 和 `error`。保存不自动重启，也不立即切换 mDNS/DHCP。

这次页面协议为 **webui_schema 3**，升级时须同步更新应用与 SPIFFS；单独应用 OTA
不会更新网页。产品或协议不匹配时，页面提示资源不匹配并禁用依赖新接口的功能。
新资源 `/ui.js` 完全来自设备，不需要互联网、CDN 或二维码在线服务。

## Cube 名称跟随与蓝牙音乐信息

通用页的设备名称附近新增“设备名称跟随蓝牙音箱名称”，默认关闭。勾选并保存后，
连接音箱会将 AirPlay 名称更新为该音箱的名称，无需重启。等待连接或尚未取得有效名称时，
保留当前名称；不会把蓝牙 MAC 地址作为设备名。关闭此设置后保留最后同步的名称，
可以继续手动修改。名称跟随不改变 `.local` 地址、Wi-Fi、配对或音量设置。

Cube 专属能力 `name_follow` 对应 `GET/POST /api/device/name-follow`，POST 接受
`{"enabled":true}` 或 `{"enabled":false}`。状态包含 `enabled`、`name`、`speaker_name`、
`connected`、`synced`、`advertised`、`sync_error` 和 `restart_required:false`。
保存启用策略后，名称同步在后台执行；`synced` 表示已保存为当前音箱名，`advertised`
表示服务改名请求已被 mDNS 接受，不保证客户端缓存已经刷新。NVS 新增 u8 键
`airplay/name_follow`，原字符串键 `airplay/device_name` 继续使用。写入失败返回错误，
策略与名称分别保存。DSPBOX 和通用配置不注册该专属接口。

无音乐信息的 AirPlay 音频仍由实际播放状态启动音频。独立 ESP32 发送端补齐 AVRCP
GetElementAttributes 应答，缺少标题或歌手时返回 `AirPlay`；没有实际进度时使用当前播放段
的经过时间。暂停冻结计时，重新开始播放从零计时，停止清零。真实曲目信息和进度优先，
未知总时长保持未知，不伪造曲目长度。UART 的可选 `avrcp_metadata` 能力让主控传递标题、
歌手和专辑；普通暂停、seek 不强制清除仍有效的曲目信息，也不改变音频同步偏移。

完整功能需更新 Cube 主控应用、配套 SPIFFS 和独立发送端。只有发送端升级时，旧主控
仍可使用无信息回退；只有主控升级时，旧发送端不会获得 AVRCP 修复。真实休眠唤醒须在
保持蓝牙连接的前提下，对有音乐信息和无音乐信息音频分别验收；若同一会话换内容却不发送
任何元数据或会话边界，固件无法可靠识别曲目变化。

## 构建

日常开发可在仓库根目录运行统一入口（Python 3.10+）：

```powershell
python scripts/firmware.py
```

无参数进入菜单，选择型号、仅编译/编译后刷机/仅刷入已有构建、增量/干净编译，以及
刷机串口和波特率。完成或执行失败后都会显示同一组选项的可复用一行命令；Windows
输出 PowerShell 命令，Linux/macOS 输出 shell 命令。带参数运行时不弹出菜单：

```powershell
# 编译并刷入指定端口，默认增量编译、460800 波特率
python scripts/firmware.py --product anyplay-cube --action build-flash --port COM12
# 干净构建 DSPBOX Pro，不连接设备
python scripts/firmware.py --product dspbox-pro --action build --fresh
# 刷入同一工作区的最新成功构建，不重新编译
python scripts/firmware.py --product anyplay-cube --action flash --port COM12 --baud 115200
# 查看串口（仅枚举，不打开设备）
python scripts/firmware.py --list-ports
# 预演选项，不编译、不连接设备；去掉 --dry-run 才会真正执行
python scripts/firmware.py --product anyplay-cube --action build-flash --port COM12 --dry-run
```

入口复用 `scripts/product.py` 的构建与分区校验，自动寻找已安装的 ESP-IDF 5.5.5，
并通过官方 `idf_tools.py export --format key-value` 配置子进程环境，不需要先手动 export。
优先使用指定目录或兼容的 `IDF_PATH`，也会检查本机 `C:\esp\v5.5.5\esp-idf`、
`C:\Espressif\frameworks\esp-idf-v5.5.5` 及用户 `~/esp/` 下的常见位置。
工具目录使用 `--idf-tools-path`、`IDF_TOOLS_PATH` 或本机默认目录。
其他安装位置显式指定：

```powershell
python scripts/firmware.py --interactive --idf-path C:\esp\v5.5.5\esp-idf --idf-tools-path C:\Espressif
```

刷机前要求成功构建记录与当前源码、配置、依赖锁一致，并校验全部镜像 SHA256、应用产品
身份和分区布局；随后在指定端口检查 ESP32-S3 与至少 16 MB Flash，才执行分段写入。
型号由用户选择，芯片检查不能识别两款产品的外围电路。写入包含应用、配套 SPIFFS、
bootloader、分区表与 OTA 初始选择，避开 NVS/NVS 密钥，不执行整片擦除。
`flash` 仅接受本工作区的已核验构建；旧构建缺少新哈希记录，或源码/文档/配置已变化时，
先运行 `build` 或 `build-flash`。可指定未枚举到的端口，但不会自动猜选串口。
新脚本开发测试不代表用户已授权实际设备刷写。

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
| 手机/PC 同一局域网 `.local` 解析与访问 | 待验收 | 待验收 |
| 主机名保存、重启生效、恢复标签默认入口 | 待验收 | 待验收 |
| 修改 AirPlay 名称不影响访问地址 | 待验收 | 待验收 |
| 断网重连后的 mDNS 与 AirPlay 发现 | 待验收 | 待验收 |

历史测试来源见 [AnyPlay 迁移前验证记录](../anyplay/.agent/bluetooth-validation.md)。
