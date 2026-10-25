# 双产品迁移软件验收记录

日期：2026-10-24（Asia/Shanghai）。目标仓库：`E:\100NF\Code\airplay-esp32`，
集成分支：`integrate/products`。

两款产品已完成干净构建、打包及下列软件检查。本记录不代表实机验收。
最终包统一来自干净提交 **`bdd37c86dd6f98f7a0cdb79e66f3ad25d4b64578`**。
本记录和维护指南链接在打包后以文档提交补充；交付固件的源码以包内清单为准。

## 来源与构建环境

- 共同基线：`811d5f8af750096683dcec7c95d1cbc08c2f7601`。
- AnyPlay 来源：`c79c4817aec2512598cee95685e7c860f8bb7890`。
- DSPBOX Pro 来源：`61143fef26c9bbda129310cf98c5a491919829d1`，以及
  [来源清单](sources.json)记录的七个未提交文件；原始差异已归档为
  [0.7.8 补丁](dspbox-pro-0.7.8-working.patch)。
- 结束前只读核验：两个原工程的提交和工作区状态保持原样，七个修改文件的
  SHA256 全部匹配来源清单；DSPBOX 的 11 个原始资源文件与迁入版本逐字节相同。
- `origin`：`https://github.com/100NF-LAB/airplay-esp32`；
  `upstream`：`https://github.com/rbouteiller/airplay-esp32`。
- ESP-IDF：v5.5.5，提交 `b774170ff46c393eeb5e495ea37936038d3f4f4f`，
  本机位置 `C:\esp\v5.5.5\esp-idf`。
- Xtensa GCC：14.2.0，`esp-14.2.0_20260121`；IDF Python：3.13；
  工具根目录 `C:\Espressif`。
- 两个包的源码输入指纹一致：
  `1d192f89901ff86cafbd88f8d0f86598acdd2ca971a1f2a9243ae24c7f23fa95`。
- 组件锁 SHA256：`88ab738936a80291a9ad89e2e81031bda73073fe08c0d5d527b767dabdfb2be3`；
  u8g2 固定 `764ee93150d23779ea9d8a7e8cae73efb60749d4`，其 c-periphery 子模块固定
  `2379567960b9f72ccfb8f9db7271092612e89bdf`。

## 构建及测试结果

| 检查 | 结果与范围 |
| --- | --- |
| AnyPlay 0.1.0 干净构建、打包 | 通过；应用 1,504,960 字节，OTA 分区剩余约 52% |
| DSPBOX Pro 0.7.8 干净构建、打包 | 通过；应用 1,785,216 字节，OTA 分区剩余约 43% |
| 交替构建 | AnyPlay → DSPBOX Pro → AnyPlay 通过；两套 sdkconfig、资源身份及 DSPBOX 产物哈希保持一致，AnyPlay 重建应用和 SPIFFS 与已打包文件逐字节一致 |
| 通用输出后端 | ESP32-S3 generic 的 I2S、S/PDIF、USB 均编译、链接成功 |
| C 主机测试 | 4 个程序通过：AnyPlay 音量策略、UART 协调器、DSPBOX 模式切换限音、实际 OTA 实现 |
| Python 主机测试 | 8 项通过，覆盖配置/资源隔离、分区保护、固件身份及发送端产物来源约束 |
| Node WebUI 测试 | 2 个套件通过，覆盖原 AnyPlay 异步操作与共享界面的产品能力隔离 |
| CMake 产品约束 | 3 个有效配置接受，11 个无效配置拒绝；包含错误输出、UART、显示与音量后端组合 |
| 通用显示接口 | 禁用显示、OLED、ST7789 的主机编译/链接检查通过 |
| 格式与工作流 | 150 个项目 C/H 文件通过 clang-format 22.1.4；迁移整体通过 Git 空白检查；6 个工作流 YAML 解析通过 |
| 产物独立复核 | 两个包各 12 项文件的大小/SHA256、ZIP 内容/哈希、应用身份、配置、分区、资源与源码指纹均通过 |

最终产品构建仍有上游 `main/buttons.c` 在禁用按键时的未使用回调警告
（`click_timer_cb`）；构建成功。此次迁移发现的禁用 GPIO 负移位和 UART
无效长度比较警告已修复。

OTA 主机测试直接编译生产 `main/network/ota.c`，模拟 HTTP 和 Flash API。
PSRAM 缓冲与低内存流式路径均接受同产品镜像，拒绝跨产品、旧通用身份、
无效或截断头部；覆盖逐字节分段接收及超时重试。身份/头部拒绝时，断言
`esp_ota_begin`、写入和启动分区设置的调用次数均为零。

## WebUI 检查

使用本机隔离的 Playwright/Chromium 预览服务，覆盖两产品、中文/英文、
桌面 1440×1000/手机 390×844，保存了 General/Bluetooth 页共 16 张截图。
检查通过：品牌和版本、语言切换、能力隔离、模拟接口调用、界面资源身份、
同协议旧资源与新应用兼容，以及错误产品/协议资源拒绝。
没有未捕获页面错误或错误产品 API 请求，所检查的 General 页面没有横向溢出。

这是模拟设备接口下的浏览器验证；真实 Wi-Fi 配网、ESP32 HTTP 服务、UART
及音频行为仍需设备验收。截图与调用结果位于本机 `output/validation/web/`。

## 交付产物

| 文件 | 字节数 | SHA256 |
| --- | ---: | --- |
| `dist/anyplay-0.1.0.zip` | 3,328,032 | `2417601ad817187f77e9f59031899f22566f32ac139ae17ebabfa67bbcbe75c7` |
| `dist/dspbox-pro-0.7.8.zip` | 3,922,003 | `a9c99e82f6746b9ce481fdbd67a7c2e07ceacc1ae24ba31df5b6e58acdac4d9c` |

每包包含产品 OTA BIN、SPIFFS、分段烧录文件、工厂合并镜像、sdkconfig、
组件锁与 `manifest.json`；ZIP 旁另有 `.sha256` 文件。
两包 SPIFFS 均为 1,966,080 字节，工厂镜像均为 8,388,608 字节。
应用描述分别核验为 `anyplay/0.1.0` 与 `dspbox-pro/0.7.8`，上游版本均为 `0.2.1`。

实际配置均为 ESP32-S3、DIO、80 MHz、16 MB Flash、Octal PSRAM。
OTA0 `0x20000`、OTA1 `0x320000`、SPIFFS `0x620000` 保持原布局。
分段升级跳过 NVS 与 NVS 密钥区；工厂镜像的这些位置是填充区，写入会覆盖旧设置。
首次迁移应按[维护指南](../products/.agent/maintenance.md)使用应用和 SPIFFS 配套的分段包。

AnyPlay 包记录发送端协议 `A2DP-UART/1.2`；此次没有附带发送端固件。
发送端继续在独立的 ESP-IDF 6.1 工程维护。

## 证据与复现

本机 `output/validation/` 保留最终构建、主机测试、交替构建与浏览器日志，
以及 `independent-anyplay-package.json`、`independent-dspbox-pro-package.json`、
`final-artifact-hashes.json`、`alternating-build-hashes.json`。
`output/`、`build/` 和 `dist/` 均为忽略目录，不随 Git 提交传输。

在已导出的 ESP-IDF 5.5.5 环境中运行：

```powershell
python scripts/product.py build anyplay --fresh
python scripts/product.py package anyplay
python scripts/product.py build dspbox-pro --fresh
python scripts/product.py package dspbox-pro
python scripts/test_host.py --cc E:\Coding\esp32-a2dp-source\.cache\host-tools\tcc\tcc.exe --cjson C:\esp\v5.5.5\esp-idf\components\json\cJSON
python -m unittest discover -s tests -p 'test_*.py'
node --test tests/*.cjs
```

其他机器使用本机编译器/cJSON 路径，或按维护指南使用默认环境查找。
固件时间戳与本地路径可能使重新构建的哈希不同；以新包的完整清单为准。

## 待执行项目

- 实机：旧设备分段迁移后的 NVS/配对/名称保留、配网、AirPlay、重连、静音、
  AnyPlay 发送端重启/音量回退/持续播放、DSPBOX 模式限音/休眠唤醒/OLED。
  详细项目沿用[实机验收表](../products/.agent/maintenance.md#实机验收记录模板)，当前全部待验收。
- 远端：尚未推送集成分支、合入 `main`、创建产品标签或发布 Release；
  GitHub Actions（含 Linux clang-tidy 与完整上游板型矩阵）尚未在远端执行。
- 当前完成的是本地软件迁移验收，没有刷写设备。
