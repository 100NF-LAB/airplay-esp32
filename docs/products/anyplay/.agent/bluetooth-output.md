> 本文供 Agent 查阅双板设计与原 AnyPlay 工程迁移参考。当前构建与升级步骤见[产品维护指南](../../.agent/maintenance.md)；文中的历史实机结果不代表迁移后的固件已通过实机验收。

> 下文保留迁移前的 TX17/RX18 接线和功能快照。2026-11-04 开发板已改为 S3 TX18/RX17，
> PDM 麦克风、I2S1 输出和五灯已实现；当前接线与校准边界见[接入记录](board-bringup-2026-11-04.md)。

当前产品约定：主控工程位于 `E:\100NF\Code\airplay-esp32`，发送端位于 `E:\100NF\Code\esp32-a2dp-source`。
`BT_UART_ENABLED` 仅用于 Cube，通用板不自动启用；当前页面布局以[WebUI 规范](../../.agent/webui-standard.md)为准。
下文保留迁移前的路径、调试操作与历史记录，不能据此扩大当前产品功能或实机验收范围。

# ESP32-S3 外接蓝牙音频发送板

ESP32-S3 负责 Wi-Fi、AirPlay、WebUI 和播放管理；另一块原始 ESP32 负责接收 I2S、编码 SBC/AAC-LC 并以 A2DP Source 发送。发送板固件来自 `E:\Coding\esp32-a2dp-source`，不启用 Wi-Fi 或 PSRAM。ESP32-S3 本身不支持 Bluetooth Classic，音箱扫描和配对均通过 UART 请求发送板完成。

此功能与既有 AirPlay 音频延迟补偿共存。蓝牙输出不会自动改写 `/api/audio/sync` 的偏移值，也不会修改 AirPlay 时钟/锚点算法。

## 接线与配置

下表使用芯片 GPIO 编号，电平为 3.3 V TTL。音频与控制分开传输，两板必须共地。
输入 / 输出方向相对于各表的芯片；完整接线（含 RGB、主机控制台和扩展预留）见
[Cube 用户文档](../anyplay-cube/README.md)。

### ESP32-S3 主机

| 信号 | S3 引脚 / 方向 | 接线对象 |
| --- | --- | --- |
| I2S BCLK | GPIO11 输出 | ESP32 GPIO26 |
| I2S WS/LRCLK | GPIO13 输出 | ESP32 GPIO25 |
| I2S PCM | GPIO12 输出 | ESP32 GPIO34 |
| UART 主控命令 | UART1 TX GPIO17 输出 | ESP32 UART2 RX GPIO16 |
| UART 响应/事件 | UART1 RX GPIO18 输入 | ESP32 UART2 TX GPIO17 |
| MCLK | GPIO8 输出 | 发送板不接 |

### ESP32 蓝牙发送板

| 信号 | ESP32 引脚 / 方向 | 接线对象 |
| --- | --- | --- |
| I2S BCLK | GPIO26 输入 | S3 GPIO11 |
| I2S WS/LRCLK | GPIO25 输入 | S3 GPIO13 |
| I2S PCM | GPIO34 输入 | S3 GPIO12 |
| UART 接收命令 | UART2 RX GPIO16 输入 | S3 UART1 TX GPIO17 |
| UART 响应/事件 | UART2 TX GPIO17 输出 | S3 UART1 RX GPIO18 |

### 接口约束

默认音频是 Philips I2S、44.1 kHz、16 位双声道。S3 输出 BCLK/WS，发送板作为 I2S 从机；两端采样率和槽宽必须一致。发送板支持 44.1/48 kHz、16/32 位槽，32 位槽只取高16位，不重采样。S3 的 S/PDIF、USB 输出后端不适用本接线。

UART 使用115200、8N1、无流控，采用 A2DP-UART 的 COBS+CRC16 JSON封包，不接受逐行明文JSON。发送板 COM3 是 UART0 下载/日志端口，与 GPIO16/17 控制口不同。USB-TTL 客户端与 S3不能同时驱动发送板RX。两板分别供电时只共地，不连接两个5V电源输出。

Cube 后续规划新增 LMD2718T271-OA5 PDM 麦克风和 S3 代刷发送板，新增接线见[硬件扩展规划](hardware-plan.md)。
现有 S3 UART1 ↔ ESP32 UART2 控制链路保持；代刷另由 S3 UART2 接发送板 UART0，并控制 BOOT 与 EN。
安全量产后的应用 OTA 与 ROM 代刷分别设计；麦克风、日志采集及发送板升级均尚未由当前主控固件实现。

`menuconfig → Airplay ESP Configuration → External Bluetooth audio transmitter`：

| 配置 | 默认值 / 要求 |
| --- | --- |
| `CONFIG_BT_UART_ENABLED` | Generic ESP32-S3默认开启；要求ESP32-S3、I2S输出、未开启`DAC_CONTROLS_VOLUME` |
| `CONFIG_BT_UART_TX_GPIO` | 17 |
| `CONFIG_BT_UART_RX_GPIO` | 18 |

初始化会检查UART与I2S、显示屏和已配置外设的引脚冲突。可选ST7789的默认SPI MOSI17/CLK18与本控制UART冲突；使用显示屏时需改线并同步修改配置，或关闭显示屏。发送板也需要核对GPIO16/17未被PSRAM或板载外设占用。

## WebUI操作和默认行为

打开S3原有WebUI，在“蓝牙输出”卡片查看发送板在线状态。首次没有保存的音箱时不会自动挑选设备：使音箱进入可发现模式，点击“扫描设备”，再对目标点击连接/配对。扫描约10.24秒，可提前停止；绑定列表与发现列表独立显示。连接可能弹出SSP数字确认、PIN或passkey输入；按页面倒计时及时回复，刷新页面后仍可恢复未过期请求。

连接成功后保存最后成功使用的音箱。默认开启“自动连接”，重启或意外断线后按1、2、5、10、30秒退避重连。点击“断开连接”会抑制本次运行的自动重连；显式连接或重启后恢复。关闭自动连接开关会持久保存。删除绑定会删除发送板记录；若删除的是最后使用的设备，S3也会清除对应记录。

媒体默认跟随AirPlay播放、暂停和结束。暂停停止A2DP媒体但保留蓝牙连接；静音PCM本身不作为暂停依据。“开始媒体”“暂停媒体”用于手动调试，“重试 / 恢复自动播放”解除手动媒体覆盖并重新协调最新AirPlay状态。格式不匹配、认证拒绝、配对超时等故障需要处理原因后再重试；缺少I2S输入最多按1、2、5秒重试三次。

编码可选SBC、AAC或Auto；AAC目标范围64–256 kbps，上限256 kbps。保存编码设置会先停止媒体并断开，分阶段修改、应用、保存并读回发送板配置，期间暂停普通轮询和自动连接。异步操作完成后才以最终结果为准。

## AirPlay与音箱音量

“AirPlay同步音箱音量”默认开启，开关持久保存。它是单向控制：AirPlay的−30…0映射到音箱AVRCP绝对音量0…127，静音对应0。同步有效时，S3绕过普通数字音量衰减，发送板保持0dB数字增益；独立静音保护仍有效。连接、同步开关切换和故障回退先渐变静音，交接后恢复输出。

页面分别显示AirPlay目标与音箱设备反馈的实际音量，音箱可能将目标量化到附近档位。音箱按键只更新实际音量显示，不反向改变手机音量，也不会因按键操作重复覆盖音箱音量。若要重新同步目标，可再调整一次AirPlay音量。

真实音箱音量控制需要发送板升级到`A2DP-UART/1.1`，并在hello中声明`avrcp_absolute_volume`。旧1.0固件仍可使用基本蓝牙控制，但音量会回退S3数字路径。设备能力不足、断开或SET失败也回退数字音量，页面显示回退原因。

发送板每次只允许一个SET在途，等待设备反馈最长2秒；S3以100ms合并快速滑块变化。SET超时后，本次AVRCP连接停用进一步SET，避免没有交易编号的迟到响应被误认为新设置成功；断开重连后重新探测。当前IDF6.1的公开回调忽略音量通知INTERIM，且没有GetAbsoluteVolume API，因此首次收到SET响应或CHANGED之前，实际音量为未知（null），不是0。

## HTTP接口

查询读取S3缓存，不会在HTTP线程等待UART。多个浏览器共用发现/绑定分页缓存，不各自创建发送板快照。蓝牙不新增WebSocket；页面可见时每秒短轮询，隐藏时每5秒；诊断仅展开时刷新。

| 方法 / 路径 | 用途 |
| --- | --- |
| GET `/api/bt/status` | enabled/online/ready、连接/媒体、配对、目标/实际音量、回退原因、缓存年龄及主控UART计数 |
| GET `/api/bt/devices?type=discovered` | 已缓存发现列表，含items、age_ms、refreshing |
| GET `/api/bt/devices?type=bonded` | 已缓存绑定列表 |
| GET `/api/bt/diagnostics?section=link` | 指定诊断缓存；返回data、age_ms、refreshing |
| GET `/api/bt/settings` | auto_connect、volume_sync、last_peer、codec、aac_bitrate |
| POST `/api/bt/settings` | 修改非空设置对象；提交返回202及operation_id |
| POST `/api/bt/action` | 提交`action`和可选`args`对象，返回202及operation_id |
| GET `/api/bt/operation?id=123` | S3操作状态queued/pending/done/failed及result/error；过期或未知返回404 |
| GET/POST `/api/device/name-follow` | Cube 设备名称跟随策略；POST 接受 `{"enabled":true}` 或 `{"enabled":false}` |

诊断section支持`summary`、`link`、`sbc`、`audio.input`、`audio.encoder`、`audio.packet`、`transport.queue`、`transport.timing`、`system`、`uart`。提交成功表示进入主控队列，不能将HTTP202理解为已经完成配对或发声；轮询operation至done/failed，并结合最新状态判断。

设置示例：

```json
{"auto_connect":true,"volume_sync":true}
```

```json
{"codec":"sbc","aac_bitrate":256000}
```

动作示例：

```json
{"action":"bt.scan.start","args":{"duration_units":8}}
```

```json
{"action":"bt.connect","args":{"address":"68:52:10:73:8F:22"}}
```

```json
{"action":"bt.pair.reply","args":{"pair_id":1,"accept":true}}
```

其余动作是`bt.scan.stop`、`bt.disconnect`、`bt.bond.remove`（address）、`stream.start`、`stream.stop`、`retry`。PIN配对在回复args中增加数字字符串pin；passkey使用恰好6位数字字符串passkey。拒绝配对使用accept=false，不带PIN/passkey。pair_id仅对当前发送板boot有效，配对剩余时间由主控换算，不直接比较两块板的uptime。

## 构建和升级

S3固件与WebUI文件系统需同时更新；仅通过固件OTA不会更新SPIFFS中的页面。
当前共用仓库固定 ESP-IDF 5.5.5，统一入口同时构建两者：

```powershell
Set-Location E:\100NF\Code\airplay-esp32
python scripts/firmware.py --product anyplay-cube --action build --fresh
```

输出位于 `build/products/anyplay-cube/`。确认实际 S3 端口后，可用同一入口写入配套分段文件
并保留 NVS；将下列占位值替换成实际端口：

```powershell
python scripts/firmware.py --product anyplay-cube --action flash --port COM实际端口
```

发送板在自身仓库使用ESP-IDF6.1构建：

```powershell
Set-Location E:\100NF\Code\esp32-a2dp-source
powershell -NoProfile -ExecutionPolicy Bypass -File .\scripts\idf.ps1 build
```

发送板应用位于`build-uart/esp32_a2dp_source.bin`，默认COM3；下载前必须核对实际原始ESP32。其协议、下载地址和验证记录见发送板`docs/UART_PROTOCOL.md`、`docs/VALIDATION.md`及`build-uart/flash_args`。最新进度诊断版同时更新两端后，页面应显示UART1.2和发送板在线。

1.2通过可选能力 `avrcp_playback_position` 向发送板传递AirPlay的实际位置/时长，用于应答音箱的AVRCP GetPlayStatus。展开诊断可比较源端进度、发送板缓存及年龄；未知值显示“未知”。暂停冻结进度，会话结束清除；不会把蓝牙时间写入AirPlay时序算法。新页面需要同步更新SPIFFS或上传 `data/www/index.html`；只有应用升级不会更新网页。旧1.1发送板仍可播放和同步音量，但不接收曲目进度。

可选能力 `avrcp_metadata` 允许 `bt.track.set` 附带 `title`、`artist`、`album`，各最多
96 个 UTF-8 字节；缺失字段保留，null 或空字符串清空。主控只向声明此能力的发送端附带
这些字段。发送端正常应答 GetElementAttributes；标题和歌手缺失时回退为 `AirPlay`，
无实际进度时使用当前播放段计时，未知总时长仍保持未知。此修复在独立发送端，需要一起升级。

名称跟随默认关闭，设置位于通用页名称附近。开启后，主控只使用当前已连接音箱的有效名称，
保存到原 `airplay/device_name` 并更新 AirPlay 服务名称；访问主机名不变。策略单独保存到
新增 u8 键 `airplay/name_follow`。关闭后保留最后名称并允许手动编辑。新发送端在连接后
主动查询音箱名称；旧发送端可使用主控中地址精确匹配的绑定/发现名称，没有名称时继续等待。

该扩展尚须真实休眠验收，不能承诺唤醒JBL。JBL休眠时失去蓝牙连接可能直接关机，调试烧录前先暂停AirPlay、手动唤醒并保持音箱开机，再升级。正常发声确认后暂停、等实际休眠、只恢复AirPlay做对照，期间保留同一蓝牙连接。

## 排查与验收

| 现象 | 检查方向 |
| --- | --- |
| 发送板离线 | 核对共地、TX17→RX16、RX18←TX17，115200/8N1及发送板新版UART固件；查看host_uart帧错误/重试和引脚冲突日志 |
| 找不到音箱 | 音箱进入可发现模式，断开其手机/电脑连接；发送板先断开再扫描 |
| 连接失败或配对倒计时结束 | 确认SSP数字/PIN，查看操作error；处理后显式连接或重试，不无限重放过期配对回复 |
| 已连接但无声 | 区分蓝牙连接与媒体running；检查AirPlay状态、I2S主从/引脚/采样率/槽宽、静音及输入字节是否增加 |
| 音箱音量未知/数字回退 | 检查协议1.1、AVRCP能力、volume_reason与timed_out；未知值不等于静音，超时隔离须重连后才能重试 |
| 播放卡顿 | 同时看输入溢出、编码错误、应用丢弃、拥塞和UART缓存年龄；使用SBC做基线并比较JBL/Bose。sent_packets只代表API受理，不能证明远端收到或发声 |
| AAC超包 | AAC平均码率不约束单帧峰值；当前发送板仍未实现超大AAC帧分片，可能降码率或本地丢弃。256kbps目标不保证所有音箱/曲目都能按此稳定播放 |
| MTU偏低/RSSI异常 | MTU是连接时协商的包上限，不是随信号实时变化的速率；RSSI偏差是相对指标，不能当绝对dBm。信号/干扰可影响重传与拥塞，需要结合计数及听感判断 |
| 升级后看不到卡片 | 检查SPIFFS是否同步更新，再强制刷新页面 |

软件构建/主机测试与以下板上验收应分别记录。完成实测前不能把构建成功当作音箱验收通过。

| 板上项目 | 记录内容 |
| --- | --- |
| 接线与启动 | 两端芯片、串口、UART版本、在线握手、I2S格式；两端重启后的缓存/配对恢复 |
| JBL/Bose发现和配对 | 分别扫描、确认/PIN输入、连接、删除绑定、再次配对及页面刷新后的请求恢复 |
| 自动化 | 上次设备重连、手动断开抑制、自动连接开关持久化、快速播放/暂停/结束、断线恢复 |
| 音量 | AirPlay静音/最小/最大、连续滑块、音箱按键、开关交接、能力不足和超时回退；确认交接没有突发满幅输出 |
| 运行稳定性 | 每台音箱至少30分钟播放，记录输入/丢弃/拥塞增量、内存最低值、恢复行为和实际听感 |
| WebUI回归 | 多浏览器列表、配对倒计时、诊断展开、设置保存、原Wi-Fi/日志/延迟补偿功能及SPIFFS升级 |

两板固件与S3 SPIFFS已完成实机烧录，UART已握手上线，JBL取得设备音量反馈和约58秒实际AirPlay输入/编码发送短测，实际播放和基础AirPlay音量同步已由用户确认正常；最终S3更新重启后已恢复运行，UART帧错误0。Bose、完整配对/音量场景及每台音箱至少30分钟播放仍待验收。分层结果与证据见[bluetooth-validation.md](bluetooth-validation.md)，后续实测后继续补记。
