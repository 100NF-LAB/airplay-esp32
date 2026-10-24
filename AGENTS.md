# 项目记忆与维护约定

适用于本仓库。项目决策记录于 2026-10-24；版本、分支、设备与发布状态可能变化，
执行任务前以当前文件和 Git 状态为准。后续用户明确指令优先于本文。

## 仓库与共同主线

- 正式工作目录：`E:\100NF\Code\airplay-esp32`。不要因终端仍位于旧目录而修改旧 fork。
- `origin`：`https://github.com/100NF-LAB/airplay-esp32`。
- `upstream`：`https://github.com/rbouteiller/airplay-esp32`。
- `main` 维护自己的产品共同主线，不要求与上游保持完全相同；上游由 `upstream/main` 跟踪。
- 两产品通过配置选择，不维护两个长期产品分支。`integrate/products` 已合入本地 `main`。
- 同步上游：`git fetch upstream --tags` → 从自己的 `main` 建立 `sync/upstream-日期`
  临时分支 → merge 选定上游版本 → 双产品及相关通用板回归 → 合回 `main`。
- 推送、产品标签、Release 和实机刷写按用户当次授权执行；本地构建不自动触发这些操作。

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
- Cube：I2S SCK8/BCK11/WS13/DO12/GND14；外接 ESP32 发送端 UART TX17/RX18；无屏。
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
- 保留现有 HTTP 路径和响应语义，包括 `/anyplay.js`、Cube 异步蓝牙操作及音频同步接口。
  UART HTTP 处理只读缓存或排队操作，不等待外设完成。
- `/api/system/info`、`/brand.js` 和生成的 `product-manifest.json` 必须与产品身份一致。
  产品 ID 或 `webui_schema` 不匹配时拒绝启用专属控件；兼容资源的版本差异仅提示。
- 保留现有 NVS 命名空间、键名、类型及已保存的 Wi-Fi、配对、设备名称和产品设置；
  已保存设备名优先于新默认名。DSPBOX 声道选项维持隐藏行为。
- 产品 OTA 按应用描述中的 `project_name` 精确匹配型号。拒绝跨产品、其他 ANYPLAY 型号、
  旧 `anyplay` 和旧通用身份。PSRAM 缓冲和流式回退均须在 `esp_ota_begin` 前完成校验；
  流式接收必须先收齐必要头部，拒绝时不能开始擦写。
- 保持现有分区：NVS `0x9000/0x10000`、NVS 密钥 `0x1C000/0x1000`、
  OTA0 `0x20000/0x300000`、OTA1 `0x320000/0x300000`、SPIFFS `0x620000/0x1E0000`。
- 首次迁移旧通用或 `anyplay` 身份设备，用分段包同时更新应用和 SPIFFS、保留 NVS，
  不整片擦除。`factory.bin` 用于新机初始化，会覆盖原有 NVS；后续应用 OTA 不更新 SPIFFS。

## 构建与发布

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
node --test tests/*.cjs
```

- C 主机测试通过 `CC`/PATH 和 `IDF_PATH/components/json/cJSON` 找编译器与 cJSON；
  可用 `--cc`、`--cjson` 指定。本机可用的编译器为
  `E:\Coding\esp32-a2dp-source\.cache\host-tools\tcc\tcc.exe`。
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

- 原工程 `E:\Coding\airplay-esp32-bt` 和 `E:\Coding\airplay-esp32` 保留用于追溯。
  迁移来源是 AnyPlay `c79c481`、DSPBOX `61143fe` 加 0.7.8 七文件工作区差异；
  完整提交及哈希以 [sources.json](docs/migration/sources.json) 为准。
- 不因产品更名而改写原始迁移补丁、历史验证记录或原始资源；历史名称用于追溯。
- [产品维护、升级与实机清单](docs/products/README.md)
- [首轮迁移软件验收](docs/migration/validation-2026-10-24.md)
- [Cube 身份与 main 合入验证](docs/migration/validation-anyplay-cube-2026-10-24.md)
