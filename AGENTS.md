# 项目记忆与维护约定

适用于本仓库。项目决策记录于 2026-10-24；版本、分支、设备与发布状态可能变化，
执行任务前以当前文件和 Git 状态为准。后续用户明确指令优先于本文。

## 项目公共记忆入口

公共资源、工作区目录、站点映射及跨仓库约定统一维护在 [项目记忆](../../AGENTS.md)（`E:\100NF\AGENTS.md`）。需要相关信息时先查项目记忆；本文件只维护本固件工程规则，不复制公共资源清单和其他工程的维护信息。

## 仓库与共同主线

- 固件工程位于工作区的 `Code/`，执行任务前确认工作目录与 Git 仓库根目录。
- 主控固件工程（本仓库）：`E:\100NF\Code\airplay-esp32`。
- 独立 ESP32 发送端工程：`E:\100NF\Code\esp32-a2dp-source`。
- 产品文档与网站的位置及维护入口见上方项目记忆。
- `origin`：`https://github.com/100NF-LAB/airplay-esp32`。
- `upstream`：`https://github.com/rbouteiller/airplay-esp32`。
- `main` 维护自己的产品共同主线，不要求与上游保持完全相同；上游由 `upstream/main` 跟踪。
- 两产品通过配置选择，不维护两个长期产品分支。`integrate/products` 已合入本地 `main`。
- 同步上游：`git fetch upstream --tags` → 从自己的 `main` 建立 `sync/upstream-日期`
  临时分支 → merge 选定上游版本 → 双产品及相关通用板回归 → 合回 `main`。
- 推送、产品标签、Release 和实机刷写按用户当次授权执行；本地构建不自动触发这些操作。

## 产品文档分层

- `docs/products/README.md` 仅作产品索引，按系列 / 型号分别维护简要说明：
  `docs/products/anyplay/anyplay-cube/README.md` 和 `docs/products/dspbox/dspbox-pro/README.md`。
  每个型号保留一份，介绍功能、WebUI、本地访问、引脚及基本升级注意事项；新增型号另建目录。
- 共用架构、接口/NVS 契约、构建发布、测试验收和维护约定放在 `docs/products/.agent/`；
  ANYPLAY 专属技术资料放在 `docs/products/anyplay/.agent/`，DSPBOX 专属技术资料放在
  `docs/products/dspbox/.agent/`。Agent 从 `docs/products/.agent/README.md` 查找详细资料。
  `.agent` 是隐藏目录，检索时使用 `rg --hidden`，不要因默认搜索未列出而忽略其中的约定。
- 新增或更新文档时先区分读者：用户文档说明能做什么、如何使用及必要的接线信息；
  Agent 文档记录设计原因、源码位置、接口语义、边界条件和验证方法。
  各型号用户文档不堆放详细架构、设计方案或维护手册。
- Cube 文档以 ESP32-S3 为主机、原始 ESP32 为蓝牙发送板；两块芯片分别列引脚表，
  输入 / 输出方向相对所在表的芯片，明确对端 GPIO、当前配置与规划接线，不能混用同号 GPIO。
  当前 PDM 麦克风使用 S3 I2S0 RX、音频输出使用 I2S1，GPIO 接线不变。
  两组板间 UART 分别为 S3 UART1 ↔ ESP32 UART2 控制口，以及
  S3 UART2 ↔ ESP32 UART0 下载 / 日志接线。麦克风自动校准已实现，声学效果待音箱验收；
  代刷与日志桥接尚未实现，GPIO9/10 当前不由固件驱动。
- 整理文档时保留技术细节和历史记录，修正迁移后的相对链接及仓库内引用；
  不为文档移动修改代码、固件包或已有验证产物。

## 产品身份

| 项目 | ANYPLAY Cube | DSPBOX Pro |
| --- | --- | --- |
| 产品 ID / OTA `project_name` | `anyplay-cube` | `dspbox-pro` |
| 机器型号 | `ANYPLAY_Cube` | `DSPBOX_Pro` |
| 显示名 / 新设备默认名称 | ANYPLAY Cube | DSPBOX Pro |
| 产品选择 | `PRODUCT_ANYPLAY_CUBE` | `PRODUCT_DSPBOX_PRO` |
| 默认配置 / 版本 | `products/anyplay-cube/` | `products/dspbox-pro/` |
| 专属后端 | `main/products/anyplay_cube/` | `main/products/dspbox_pro/` |
| 发布标签 | `anyplay-cube-vX.Y.Z` | `dspbox-pro-vX.Y.Z` |

- ANYPLAY 是系列名称。未来每个型号必须拥有独立产品 ID、OTA 项目名、配置和发布标签，
  不得复用 Cube 的身份。`AnyPlay` / `anyplay` 是迁移早期名称，不再作为当前产品 ID。
- 版本只从 `products/<产品 ID>/version.txt` 读取；根目录 `version.txt` 保留上游版本。
  不从 CHANGELOG 标题推导产品版本。初始产品版本为 Cube 0.1.0、DSPBOX Pro 0.7.8。
- `generic` 保留上游通用配置，项目名为 `airplay2-receiver`，不自动启用产品后端。

## 硬件与代码边界

- 两款主控均为 ESP32-S3：DIO、80 MHz、16 MB Flash、Octal PSRAM。
- Cube 主机：I2S MCLK8/BCLK11/WS13/DOUT12；GPIO14 输出低电平，不代替板上电源 GND；
  UART1 TX18/RX17 接 ESP32 发送板 UART2 RX16/TX17；RGB 数据 GPIO48 串联五灯；无屏。
  主机与发送板分别列出的完整引脚及规划接线见 [Cube 简要说明](docs/products/anyplay/anyplay-cube/README.md)。
- DSPBOX：S/PDIF GPIO15；BP1048 UART TX17/RX18、RGB_SEL47；
  SH1106 OLED SDA40/SCL41，保留中文字库、开机图和原始设计资源。
- 两种 UART 后端互斥；`DAC_CONTROLS_VOLUME` 仅用于 DSPBOX。
  Cube 保留物理音量同步、软件音量回退、静音交接和音频同步偏移；
  DSPBOX 保留模式联动、音量保护及休眠唤醒。
- 产品初始化、音量、静音、播放、元数据和进度通过 `main/products/product_runtime.*`
  的公共钩子衔接；各产品协议和状态机保持独立。当前不拆成独立 IDF component，
  避免与 settings、RTSP、播放控制形成循环依赖。
- DSPBOX 增强显示单独编译，保留上游通用显示实现。实验板型不自动加入正式发布矩阵。

## WebUI、设置与 OTA

- 共用 `data/www/` 的标签页、主题及中英双语界面，按产品能力加载专属模块和注册路由。
- WebUI schema 3 使用桌面侧栏、手机/平板底栏及浅色/深色/跟随系统主题；
  `/ui.js`、`theme.css` 与各页面一起打包，主题偏好保存在浏览器，不新增主题 NVS 设置。
- 已确认的[界面与文案规范](docs/products/.agent/webui-standard.md)：桌面型号/版本位于侧栏图标下，
  外观/语言位于侧栏下部，移动端位于顶栏。音频独立成页，本地访问归通用，仅保留主机名
  编辑、保存和恢复默认。Cube 无屏；软件 EQ 在 Cube 的音频页显示，USB Host 入口仅在编译启用时显示，
  DSPBOX 隐藏空蓝牙页，屏幕设置归通用。
  下拉菜单展开状态也必须主题化，保留键盘操作；普通界面不展示内部枚举或调试播放操作。
- 访问主机名独立于 AirPlay 名称。正式产品默认 `<产品 ID>-<STA MAC 后四位>.local`，
  MAC 固定使用 Wi-Fi STA 地址、小写且保留前导零；不使用活动接口 MAC 或用户设备名。
  自定义覆盖存于 `airplay/hostname`，1–31 个 ASCII 字母/数字/连字符、首尾字母或数字。
  保存后用户主动重启生效；恢复默认仅删除该覆盖键。修改前提示标签二维码将无法进入。
- `/api/system/info.info.network_access` 和 `/api/device/hostname` 提供主机名状态与修改；
  基础 mDNS/HTTP 服务独立于 AirPlay 音频初始化。`.local` 仍依赖客户端及网络支持 mDNS，
  同名冲突须显示实际生效名称，不能把保存成功等同于默认标签入口可用。
- 保留现有 HTTP 路径和响应语义，包括 `/anyplay.js`、Cube 异步蓝牙操作及音频同步接口。
  UART HTTP 处理只读缓存或排队操作，不等待外设完成。
- `/api/system/info`、`/brand.js` 和生成的 `product-manifest.json` 必须与产品身份一致。
  产品 ID 或 `webui_schema` 不匹配时拒绝启用专属控件；兼容资源的版本差异仅提示。
- 保留现有 NVS 命名空间、键名、类型及已保存的 Wi-Fi、配对、设备名称和产品设置；
  已保存设备名优先于新默认名。DSPBOX 声道选项维持隐藏行为。
- Cube 通用页提供“设备名称跟随蓝牙音箱名称”，默认关闭，使用新增 u8 键
  `airplay/name_follow`。启用后只采用当前已连接音箱的有效名称，后台保存到原
  `airplay/device_name` 并更新 AirPlay 服务名称；不改 `.local`、不重启、不重连音频。
  关闭后保留最后同步的名称并恢复手动编辑。策略与名称分别保存，不假设 NVS 多键原子提交。
- 两产品可选择 AirPlay 图标，默认 HomePod mini，型号统一用于 mDNS 与两种 `/info`。
  Cube 的断连 `⚠️ `、低电量 `🪫 ` 名称提醒默认开启，低电量默认包含 warning/critical，
  可改为仅 critical；运行前缀不写回基础名称或主机名。防休眠默认关闭，开启后空闲持续传输零 PCM。
  电池通过可选 `avrcp_battery` 读取五档状态，不提供百分比；旧发送端及不支持音箱不误报。
  接口、存储、Unicode 和验收边界见 [AirPlay 身份与蓝牙状态提醒](docs/products/.agent/airplay-identity.md)。
- UART 1.2 的可选 `avrcp_metadata` 能力允许传递标题、歌手、专辑（各最多 96 UTF-8 字节）；
  缺失字段保留，空字符串或 null 清空。旧发送端不接收这些扩展字段。无曲目信息时，发送端
  AVRCP 返回默认标题/歌手 AirPlay 和当前播放段计时，未知总时长保持未知；真实信息优先。
  相关修复需要同步更新独立发送端。查询成功和构建通过不等于真实音箱休眠唤醒验收。
- 两产品的日期时间与夜间模式位于通用页。首次 WebUI 访问从浏览器获取 IANA 时区，
  后续访问不覆盖；独立 SNTP 首次联网及每小时校时，不能调整 AirPlay 单调时钟。
  夜间默认关闭、22:00–07:00、音量上限 60%、指示灯上限 20%，两项可为 0。
  尚未可信校时时不执行；结束后解除上限但不自动升音量，指示灯恢复原设置。
- Cube 软件 EQ 最多 15 段，标准/高级共用参数，高级只展开列表；原声初始仅启用
  100 Hz/Q1/0 dB 峰值段。实时试听与持久保存分开，单浏览器 30 秒租约超时恢复。
  EQ 在 S3 重采样后、音量前处理；浮点滤波状态归音频任务，原声保持透明旁路。
- Cube USB Host 由 `CONFIG_ANYPLAY_CUBE_USB_HOST` 独立控制，因兼容性问题默认 `n`。
  关闭时不编译 Host 适配器/输出路由、不初始化 Host 控制器和 PHY、不注册 USB 输出 API，
  WebUI 隐藏入口并停止请求；蓝牙 I2S、软件 EQ、夜间限制继续工作。
  关闭优先于已保存的 `airplay/usb_route`，不删除该设置；此开关不切断外部 VBUS 供电。
  修改默认配置后用 `--fresh` 重建，避免旧生成配置仍启用 Host。
  启用时使用固定 `usb_host_uac` 1.5.0，首版限直连 UAC1 同步/自适应
  双声道 16-bit、44.1/48 kHz，不支持 UAC2/异步反馈/Hub。兼容设备接入自动切换，
  拔出回蓝牙；蓝牙 I2S 固定 44.1 kHz。Host 占 GPIO19/20，使用外供电 OTG，
  关闭 Cube USB Serial/JTAG 副控制台，保留 UART0。不能把上游 USB Device 当成 Host。
- 产品 OTA 按应用描述中的 `project_name` 精确匹配型号。拒绝跨产品、其他 ANYPLAY 型号、
  旧 `anyplay` 和旧通用身份。PSRAM 缓冲和流式回退均须在 `esp_ota_begin` 前完成校验；
  流式接收必须先收齐必要头部，拒绝时不能开始擦写。
- 保持现有分区：NVS `0x9000/0x10000`、NVS 密钥 `0x1C000/0x1000`、
  OTA0 `0x20000/0x300000`、OTA1 `0x320000/0x300000`、SPIFFS `0x620000/0x1E0000`。
- 首次迁移旧通用或 `anyplay` 身份设备，用分段包同时更新应用和 SPIFFS、保留 NVS，
  不整片擦除。`factory.bin` 用于新机初始化，会覆盖原有 NVS；后续应用 OTA 不更新 SPIFFS。

## 构建与发布

- 日常编译/刷机入口为 `python scripts/firmware.py`；无参数进入交互菜单，带参数可选
  `--product`、`--action build|build-flash|flash`、`--port`、`--baud`、`--fresh`。
  自动加载已安装的 IDF 5.5.5，可用 `--idf-path` / `--idf-tools-path` 覆盖；执行结束打印
  可复用命令。`--dry-run` 不编译或连接设备，`--list-ports` 仅枚举串口。
- 脚本刷机从产品成功构建记录中核验源码/配置/镜像哈希和产品身份，指定端口确认 S3 与
  至少 16 MB Flash 后才写入应用及配套 SPIFFS 等分段文件，保留 NVS。旧构建没有
  `flash_artifacts` 时需先重新编译；创建/测试工具不等于授权真实刷机。

- 两款主控正式构建固定 **ESP-IDF 5.5.5**，Python 3.10+。独立 ESP32 发送端仍使用
  自己的 ESP-IDF 6.1；不要混用两套环境。
- 初始化固定子模块：`git submodule update --init --recursive`。
  本机主控环境如下，其他机器使用自己的安装位置：

```powershell
$env:IDF_TOOLS_PATH = 'C:\Espressif'
. C:\esp\v5.5.5\esp-idf\export.ps1
python scripts/product.py build anyplay-cube --fresh
python scripts/product.py package anyplay-cube
python scripts/product.py build dspbox-pro --fresh
python scripts/product.py package dspbox-pro
```

- 各产品使用独立的 `build/products/<产品 ID>/sdkconfig` 和资源暂存目录，不能共用根 sdkconfig。
  开发可增量构建；正式打包须先提交代码，再从 `--fresh` 的干净默认配置构建。
- 依赖锁和子模块必须固定，不能依赖旧工程的忽略文件。若构建更新依赖锁，先审查、提交，
  再重建。源码指纹包含非忽略的文档与未提交文件；构建后改动会使重新打包被拒绝。
- `dist/<产品 ID>-<版本>/` 和同名 ZIP 包含 OTA、SPIFFS、分段文件、工厂镜像及清单。
  清单记录真实源码提交、脏状态、配置、工具链、烧录地址和 SHA256，不能伪造来源。
- Cube 主控记录发送端兼容协议 `A2DP-UART/1.2`。组合包仅接受显式发送端清单，
  含版本、干净的完整提交和匹配哈希；不能用旧 HEAD 代表未提交的发送端工作区。
- 保留上游 CI 与通用输出后端检查。产品发布流程按型号标签触发，要求版本匹配且提交属于
  `main` 历史；不要使用上游 `v*` 标签发布产品。

## 验证与证据

```powershell
python scripts/test_host.py
python -m unittest discover -s tests -p 'test_*.py'
node --test tests/test_*.cjs
```

- C 主机测试通过 `CC`/PATH 和 `IDF_PATH/components/json/cJSON` 找编译器与 cJSON；
  可用 `--cc`、`--cjson` 指定。本机可用的编译器为
  `E:\100NF\Code\esp32-a2dp-source\.cache\host-tools\tcc\tcc.exe`。
- 公共逻辑、产品选择或构建框架变化须验证双产品构建与隔离；影响通用输出或显示时，
  同时验证相关 generic 后端，保留 I2S/S/PDIF/USB 和通用显示接口兼容。
- WebUI 改动运行相关 Node 测试；需要布局检查时可用 `node tests/render_product_webui.js`，
  它使用隔离的本地模拟服务。主机测试、模拟浏览器、构建和镜像检查不等于实机播放验收。
- 按影响范围验证。纯文档改动不需要重建已交付固件；保留包中原始源码提交与哈希，
  不能为了匹配后续文档提交而改写固件清单。重新打包时仍须重新构建。
- 格式使用仓库固定的 clang-format 22.1.4。Windows 空白检查使用
  `git -c core.whitespace=cr-at-eol diff --check`，提交前检查对应 `--cached` 内容。
- 中文文件按 UTF-8 写入并用 `Get-Content -Encoding UTF8` 回读；避免将含中文的 Python
  源码通过旧 PowerShell 管道传递，以免写成问号。
- 截至 2026-10-24 的迁移验收，双产品构建、主机和模拟 WebUI 检查已通过；
  实机刷写/播放、NVS 持久化与 OLED 项目待设备验收，远端发布状态应重新查询。

## 来源与详细记录

- 迁移来源是 AnyPlay `c79c481`、DSPBOX `61143fe` 加 0.7.8 七文件工作区差异；
  完整提交及哈希以 [sources.json](docs/migration/sources.json) 为准。
  来源快照中的目录是迁移时的历史位置；当前工作路径以上述 `E:\100NF\Code` 工程目录为准，
  不要求历史目录仍然存在。
- 不因产品更名而改写原始迁移补丁、历史验证记录或原始资源；历史名称用于追溯。
- [产品索引](docs/products/README.md)
- [ANYPLAY Cube 使用与接线](docs/products/anyplay/anyplay-cube/README.md)
- [DSPBOX Pro 使用与接线](docs/products/dspbox/dspbox-pro/README.md)
- [Agent 技术资料索引](docs/products/.agent/README.md)
- [产品维护、升级与实机清单](docs/products/.agent/maintenance.md)
- [首轮迁移软件验收](docs/migration/validation-2026-10-24.md)
- [Cube 身份与 main 合入验证](docs/migration/validation-anyplay-cube-2026-10-24.md)
