> 本文是原 AnyPlay 工程的历史迁移参考。当前构建与升级步骤见[产品维护指南](../../.agent/maintenance.md)；文中的历史实机结果不代表迁移后的固件已通过实机验收。

本报告提到的 `build*.log`、`output/validation/` 和发送板 `artifacts/` 等证据来自迁移前源工程，
未随本文全部归档到当前仓库。下文将这些引用标作原工程路径，保留历史事实，不视为当前构建的可用证据。

# 双板蓝牙输出验证记录

记录日期：2026-10-20。此报告分别记录主机测试、构建、实机烧录、在线HTTP/UART观察及音箱验收；一项通过不代表其余项目通过。两端既有未提交改动和S3音频延迟补偿均保留。

## 主机测试与构建

| 验证层级 | 结果 | 证据与范围 |
| --- | --- | --- |
| S3音量策略 | 通过 | `build-host-tests/test_bt_output_policy.exe`：音量映射、静音、交接、回退等实际策略代码；命令见tests/README.md（原工程：`tests/README.md`） |
| S3协调器 | 通过 | `build-host-tests/test_bt_uart.exe`：真实COBS/CRC、重试原帧、两端重启、配对优先级与deadline、op.get恢复、共享分页、配置长操作、快速启停、输入重试及音量协调 |
| WebUI逻辑 | 通过 | `node tests/test_bt_webui.cjs`：安全文本、协议字段、配对表单、设置、操作状态及轮询间隔；这是DOM模型测试，未替代实际浏览器完整交互验收 |
| 发送板主机测试 | 通过 | C封包、真实UART分派/去重、配置管理6组场景、AVRCP超时隔离与迟到响应保护、Python参考封包及7项CLI测试；见发送板`tests/README.md`及`docs/VALIDATION.md` |
| S3固件 | 通过 | build-bt-uart.log（原工程：`build-bt-uart.log`），ESP32-S3工程编译、链接和生成镜像 |
| S3 SPIFFS | 通过 | build-bt-spiffs.log（原工程：`build-bt-spiffs.log`），包含新版`data/www/index.html` |
| 发送板固件 | 通过 | `E:\Coding\esp32-a2dp-source\artifacts\build-uart-volume.log`，ESP-IDF6.1；无Wi-Fi/PSRAM启用宏，无Wi-Fi启动/HTTP服务符号 |
| 打包脚本与分发包 | 通过 | `scripts/package-bluetooth.ps1 -HardwareFlashed`已生成`output/bluetooth-uart-1.1.zip`；11项文件长度/SHA256、ZIP完整性及两份操作文档互链校验通过。脚本使用UTF-8 BOM，Windows PowerShell语法解析通过；最终长度/SHA256由包内manifest记录 |

上述宿主机模型不模拟物理UART噪声、FreeRTOS多核竞争、I2S/DMA时序、AVRCP音箱兼容或实际声学输出。

## 实机烧录与启动

| 设备 / 内容 | 结果 | 证据 |
| --- | --- | --- |
| ESP32-S3应用，COM12 | 烧录及写入Hash校验通过 | build-bt-flash.log（原工程：`build-bt-flash.log`），实际识别ESP32-S3 QFN56 rev0.2，应用写入`0x20000` |
| ESP32-S3 SPIFFS，COM12 | 烧录及写入Hash校验通过 | build-bt-flashfs.log（原工程：`build-bt-flashfs.log`），1966080字节写入`0x620000`；固件OTA本身不会更新此页面 |
| 原始ESP32发送板，COM3 | 烧录及写入Hash校验通过 | `E:\Coding\esp32-a2dp-source\artifacts\flash-uart-volume.log`；识别ESP32-D0WD-V3 rev3.0、4MB Flash，900384字节应用写入`0x10000` |
| S3启动 / 局域网 | 在线 | esp32s3-boot.log（原工程：`output/validation/esp32s3-boot.log`）：连接STA、取得`192.168.31.77`并启动AirPlay |
| 发送板启动 | 已取得启动日志 | esp32-boot.log（原工程：`output/validation/esp32-boot.log`）；设备运行新UART固件，最终以hello和HTTP缓存中的协议版本共同确认 |

烧录记录只证明当时写入并校验对应镜像；后续重构建是否重新烧录须另行记录。分发包的`manifest.json.flashed`由打包时显式`-HardwareFlashed`声明，不能从文件存在推断硬件更新。

## 在线HTTP与UART观察

测试地址为`http://192.168.31.77`。保留的HTTP冒烟结果（原工程：`output/validation/live-http-smoke.json`）和文档核对状态快照（原工程：`output/validation/bt-status-documentation.json`）属于实机接口证据；它们不证明有音乐播放。

| 项目 | 已观察结果 / 限制 |
| --- | --- |
| 页面与旧延迟接口 | `/`返回HTTP200及蓝牙卡片；早期`GET /api/audio/sync`返回200、offset0、范围−1000…1000。后续final-smoke只读到用户现场调整后的−200，未由本次验证写入；保留现场偏移，不把蓝牙延迟自动写入算法。尚未完整实测偏移持久化回归 |
| UART握手 | `/api/bt/status`返回enabled/online/ready=true及`A2DP-UART/1.1`；I2S格式核对format_ok=true |
| 当前音箱 | 状态快照为JBL PB Encore Essential，`68:52:10:73:8F:22`，conn_id1，SBC、44.1kHz双声道、MTU882；媒体idle，不能将连接成功记为实际发声 |
| 设备列表 | 发现/绑定查询均200并返回JBL缓存项；该证据未覆盖删除绑定后重新进行SSP/PIN/passkey的完整新配对流程 |
| 物理音量 | 快照中AVRCP已连接，声明绝对音量及通知支持；目标59、设备反馈59、pending=false、timed_out=false、physical模式。它证明至少一次设备音量控制反馈，尚未覆盖手机连续滑块、静音、按键、开关交接与失败回退的实机验收 |
| 设置异步接口 | 提交现有auto_connect/volume_sync=true返回202，随后operation6为done；aac_bitrate257000返回400 |
| 动作错误恢复 | 已连接时提交扫描返回202，最终operation7以BUSY失败，符合发送板扫描只允许断开时启动的限制；不能将202记为扫描成功 |
| 诊断缓存 | uart/system查询先返回data=null、refreshing=true，之后取得缓存；发送板system快照psram_bytes0、heap_free121116、heap_min113820。数值是单次快照，不代表长期最低内存结论 |
| 接线初期UART累计值 | S3累计frame_errors1089、retries103、rx_dropped0；发送板快照crc_errors/cobs_errors/overflows均0、framing_errors3。接线刚完成后已有历史错误计数，不能将累计值直接视为持续错误；随后短测和最终S3重启的增量/新周期结果见下文 |

`last_error`可以保留之前失败动作的字符串，不能单凭该字段判定当前连接失败。下面的短播放窗口已补充同一boot增量，但历史错误的来源和长期可靠性仍需进一步验证。

## JBL实际AirPlay输入短测

用户开始AirPlay后，状态变为desired_playing=true、stream_state=running、input_state=recent，音箱维持同一conn_id1/stream_id1。设备反馈音量由先前59跟随AirPlay目标变为34，physical模式、pending=false、timed_out=false。证据为jbl-short-playback.json（原工程：`output/validation/jbl-short-playback.json`）的start和end_refreshed；中间end的部分诊断缓存较旧，因此不使用它计算完整窗口增量。

| 观察项 | 同一连接/媒体窗口结果 |
| --- | --- |
| 时间与格式 | audio.input.captured_ms从552934到611178，约58.244秒；Philips I2S44.1kHz、16位双声道，SBC325237bps |
| 输入与发送 | input_bytes增加10274816字节；sent_packets增加5010，表示发送API受理，不证明音箱逐包收到 |
| 音频错误增量 | input_timeouts、input_overflows、encode_errors、oversize_packets、dropped_packets均0 |
| 传输错误增量 | queue_full、stack_drops、congestion_events、avdt_gaps_over_40ms均0 |
| UART增量 | S3累计frame_errors保持1089、retries保持103、rx_dropped保持0；发送板CRC/COBS/timeout/overflow/framing计数也没有增长 |
| 发送板运行内存 | end_refreshed的heap_free113068、heap_min101796、largest110592字节、音频任务stack_free4908字节，PSRAM0；这些是短测观察值 |

这次实机观察确认I2S输入、编码发送和一次AirPlay→音箱音量跟随链路运行，短窗口未增加上述软件计数。随后用户于2026-10-20确认：“已播放，声音及音量同步正常”。因此JBL的实际发声、当前播放听感和基础AirPlay→音箱音量同步已获人工确认；该反馈未提供播放时长，不替代30分钟持续播放或全部音量场景验收。接线初期累计UART错误在此窗口没有增长，也不代表已经确定其历史来源。

## 最终S3更新与恢复核对

最终小修固件重新在COM12写入并完成Hash校验，应用1486976字节，证据为更新后的build-bt-flash.log（原工程：`build-bt-flash.log`）。随后WebUI将发送板缺失RSSI的−127哨兵显示为未知，已重新buildfs/uploadfs并通过Hash校验，SPIFFS为1966080字节，见build-bt-flashfs.log（原工程：`build-bt-flashfs.log`）。最终固件/SPIFFS的SHA256以最后一次打包生成的manifest为准，不固定此前文件系统镜像的旧Hash。

S3重启后重新与仍运行的发送板握手并恢复AirPlay发送；最终只读状态快照（原工程：`output/validation/bt-status-final-documentation.json`）显示同一JBL连接conn_id1、媒体stream_id5/running、input_state=recent、format_ok/output_healthy=true、last_error为空。S3新运行周期的UART frame_errors0、retries1、rx_dropped0，AVRCP绝对音量和通知能力可用、physical模式、无pending或超时。此前1089/103属于旧S3运行周期的累计值，不代表最终固件仍持续报错。

目前已确认固定接线下UART握手、真实I2S/发送短测和S3重启恢复，并收到用户对JBL播放及基础音量同步正常的确认。尚待的是长期可靠性、发送板独立重启/双端重启全部场景及完整音箱验收。

更新后的final-smoke.json（原工程：`output/validation/final-smoke.json`）确认最后一次SPIFFS更新后实际GET `/`的41036字节与`data/www/index.html`完全一致，unknown_rssi_rendering=true，UART frame_errors仍0、retries仍1，JBL继续running且online=true。此时`/api/audio/sync`读到−200ms，属于用户现场调整；验证没有写入或重置该设置。

## 固件文件与写入地址核对

两端生成的`flasher_args.json`、S3分区表及打包脚本已静态核对一致。以下是本构建布局，升级其他分区布局时不可直接套用；芯片和实际Flash容量仍应在写入前核实。

| 包内文件 | 地址 | 构建Flash参数 |
| --- | --- | --- |
| `esp32s3/bootloader.bin` | `0x0` | ESP32-S3，DIO，80MHz，16MB |
| `esp32s3/partitions.bin` | `0x8000` | 同上 |
| `esp32s3/ota_data_initial.bin` | `0x19000` | 同上 |
| `esp32s3/firmware.bin` | `0x20000` | 同上，ota_0容量`0x300000` |
| `esp32s3/spiffs.bin` | `0x620000` | 同上，SPIFFS容量`0x1e0000` |
| `esp32/bootloader.bin` | `0x1000` | 原始ESP32，DIO，40MHz，4MB |
| `esp32/partitions.bin` | `0x8000` | 同上 |
| `esp32/firmware.bin` | `0x10000` | 同上，应用容量`0x300000` |

PlatformIO的正式应用/分区/文件系统产物名称分别为`firmware.bin`、`partitions.bin`、`spiffs.bin`；底层ESP-IDF生成元数据还使用`airplay2-receiver.bin`、`partition_table/partition-table.bin`、`storage.bin`，它们表示同一布局，不能仅按元数据文件名猜测包内路径。最终镜像长度和SHA256以打包时的manifest为准。

## 尚待完成的音箱与播放验收

| 项目 | 状态 / 需要记录 |
| --- | --- |
| 物理UART可靠性 | 已上线；约58秒播放窗口无错误/重试增量，最终S3重启后frame_errors0/retries1。长期可靠性、发送板独立/双端重启仍待验证 |
| JBL / Bose全流程 | 待完成；扫描、新配对确认/PIN/passkey、删除绑定、重连和手动断开抑制 |
| 真实AirPlay播放 | JBL实际发声及当前听感由用户确认正常，I2S/运行/发送短测通过；暂停/结束与快速启停、无输入三次重试及断线恢复仍待验收 |
| 音量全部场景 | JBL基础AirPlay→音箱音量同步由用户确认正常；静音/边界/快速变化、音箱按键、同步开关持久化与平滑交接、旧固件/能力不足/超时回退仍待验收 |
| 连续稳定性 | 待完成；JBL和Bose分别至少30分钟，记录输入溢出、编码/应用丢弃、拥塞、堆/栈和实际听感 |
| WebUI完整实机交互 | 待完成；真实浏览器、多标签/多设备共享缓存、后台轮询、配对倒计时恢复及旧功能完整回归 |

只有上述实机项目取得结果后，才能给出完整的蓝牙音箱播放验收结论。操作、升级与排障说明见[bluetooth-output.md](bluetooth-output.md)。

固件ZIP仅收录此报告与操作/协议文档，报告引用的完整日志位于源码仓库的`output/validation`、`build*.log`及发送板`artifacts`目录，未宣称它们已嵌入ZIP。

## 2026-10-21 JBL休眠问题诊断更新

用户确认保留蓝牙连接、AirPlay恢复超过30秒后JBL仍休眠无声。发送板实测原始I2S/编码前峰值均23182，非零块3393，距最近非零块9ms；同一conn_id1/stream_id4，无编码错误、应用丢弃或拥塞。由此排除该次故障为持续静音输入，仍不能据此断言音箱接收/解码正常。

已在发送板修正媒体暂停后RTP时间戳归零的问题，在COM3烧录/Hash校验通过；S3应用未改动。用户手动唤醒后确认修正版正常连接并出声，并说明JBL休眠时蓝牙连接丢失会直接关机。板上短暂停/恢复保持同一conn_id1，最后旧包时间戳3156992、首个新包3157504，相差512采样点，连续性检查通过；测试后已恢复AirPlay自动媒体管理。

随后真实休眠复测仍失败，用户确认恢复AirPlay后音箱仍休眠无声。同一boot `f5002fcbbb5eb7c0`/conn_id1/stream_id5，原始I2S与编码前峰值均22508，非零块2843、年龄12ms，音量33/127，SBC325237bps、MTU882，无新增编码错误/应用丢弃或拥塞。证据为发送板`artifacts/jbl-wake-rtp-failed.json`与`jbl-wake-rtp-capture.jsonl`。时间戳修正不是完整唤醒修复；下一步使用Xiaomi 14/Android16的完整HCI日志与发送板HCI抓包对照，尚不能认定AVRCP或链路低功耗是根因。

随后手机对照成功：用户确认保留连接的真实休眠后，手机播放约5–6秒唤醒JBL。HCI显示Start接受后手机发送Playing通知，并应答JBL三次GetPlayStatus查询。发送板旧实现的HCI则确认拒绝JBL播放状态订阅（Invalid Parameter）。已在发送板补齐AVRCP Target播放状态通知/查询，普通与HCI版构建通过、生成的真实SDK处理函数主机测试通过，HCI版已烧录；连接阶段已抓到正常Interim/Stopped响应，音量33/127设置成功。修正版真实休眠唤醒仍待用户验收，不能据协议修正宣称问题已解决。S3应用、AirPlay时序/−200ms延迟设置未更改；详见发送板`docs/WAKE_DIAGNOSTICS.md`。

用户随后确认修正版AirPlay正常出声，并暂停等候休眠。HCI确认Playing/Paused变化通知及JBL每次重新订阅后的Interim状态均正确，保持同一boot/conn_id1；11641包快照无报告丢包、串口CRC错误0。该阶段用户音量24/127，之后不恢复此旧值。

**随后真实休眠复测仍失败。** 用户反馈RGB闪烁但音箱仍休眠无声。发送板`artifacts/esp32-hci-avrcp-failed-wake.btsnoop`保存24770个完整记录、报告丢失0：Exit Sniff成功进入Active，JBL接受Start，Playing通知/重新订阅应答正确；第一轮14次GetPlayStatus均返回Playing，但时长和位置未知。手机成功样本返回递增进度，不过未知进度尚不能认定为根因。失败快照stream_id5有97次短时拥塞（累计约2秒、最大79ms），编码错误/应用丢弃/stack_drops为0，不能声称无线链路完全正常。

已从失败现场的实际HCI媒体包提取SBC并离线解码：首次恢复4083包、47.404秒，从1.376秒开始有非零音频，无解码错误日志。这排除了编码后的持续静音，仍不能证明JBL收到并发声。手机此前成功样本为AAC；约21:41已准备手机SBC/44.1kHz短播后暂停的对照，等待实际休眠复测。手机Joint Stereo与ESP32 Stereo仍是参数差异。本轮未修改S3固件或时序算法，−200ms设置已再次只读核对。

随后用户确认手机SBC也能在真实休眠后自动唤醒。已保存11806包完整日志，仍为原连接/SBC配置；JBL接受Start并收到Playing通知，三次GetPlayStatus应答位置124643/125142/125644ms、时长253000ms。由此排除SBC协议本身不支持唤醒，仍未证明未知进度或声道模式是根因。发送板下一轮诊断仅改为优先Joint Stereo、保留Stereo端点，曲目进度保持未知；S3应用与时序未改。部署/听感结果见发送板`artifacts/wake-joint-stereo-validation.json`及`docs/WAKE_DIAGNOSTICS.md`。

Joint Stereo诊断版随后已在COM3烧录并通过Hash校验，发送板新boot=`80d9918668468afd`。S3重新握手、显式连接JBL后，HCI确认JBL接受44.1kHz/Joint Stereo配置；绝对音量26/127反馈正常，261包连接快照报告丢失0。已开始独立持续抓包，等待用户确认AirPlay正常出声及下一轮真实休眠结果。此阶段没有重新烧录S3、修改其音量设置或−200ms时序补偿。

用户随后确认Joint Stereo短播正常出声，已暂停等候休眠。API播放时约327993bps、音量随AirPlay变化，暂停后同一conn_id1、connected/idle、desired_playing=false。1337包完整快照显示Playing/Paused通知及重新订阅应答正常，Suspend约在北京时间22:19:49被接受。此次实际播放约6秒，不计作长期播放或休眠唤醒验收；抓包持续运行，下一步仅恢复AirPlay验证真实休眠唤醒。S3的−200ms补偿再次只读核对不变。

WebUI已通过文件上传接口更新电平与RTP时间戳的中文标签，41517字节，与源码逐字节读回一致；SPIFFS镜像已重新构建，未另行整片刷写。用户的−200ms延迟设置保持。构建/写入/诊断证据和准确版本见发送板`docs/WAKE_DIAGNOSTICS.md`，新包另收录`WAKE_DIAGNOSTICS.md`；旧的基础播放确认不代表休眠问题已解决。

Joint Stereo真实休眠复测仍失败，用户确认恢复AirPlay后无声。6825包失败快照报告丢失0；Start、Playing及重新订阅应答正常，GetPlayStatus时间未知。恢复后的SBC离线解码22.071秒，0.138秒起非零，峰值28554、无解码错误。单改声道模式未解决唤醒，详见发送板 `artifacts/esp32-hci-joint-stereo-failed-wake.*`。

当前实现下一项诊断：AirPlay实际元数据进度经可选 `A2DP-UART/1.2` 发送至蓝牙板，用于GetPlayStatus应答。S3 UART协调器约1Hz发送，暂停冻结、会话结束清除、原帧重试不重复锚定；旧发送板无能力字段时不发送新命令。WebUI显示两端进度和缓存年龄，不更改时序算法或−200ms设置。主机测试已覆盖首次曲名晚到、暂停20分钟、过期ACK、新连接/发送板重启、旧固件门控及非法时间回退。新固件尚待部署与真实唤醒验收；不能把手机有效进度与成功唤醒的相关性当成根因证明。

随后进度版两端已构建、烧录及Hash校验通过，网页首页42029字节经上传接口更新并逐字节读回一致；SPIFFS整镜像已构建，未整片重写。S3应用SHA256=`549059a7f0d0a8079295a916558b7691197073dbe07f77e8baf9c89f982b933f`，SPIFFS=`865013ea2802788725ae92035defab084df2cdafb21c168dd32832ae6c8d4ff7`。发送板运行HCI版，boot=`a842f7bccc99b143`，conn_id1，UART1.2，Joint Stereo。

用户确认普通短播正常出声；真实AirPlay RTP元数据及发送板UART反馈已取得有效时长216882ms和位置。最后暂停时两端1200ms一致，约30秒后手机TEARDOWN触发两端清除，符合会话结束规则；尚未发生新版GetPlayStatus查询的空口验证。原−200ms设置只读核对保持，音量随用户操作。软件测试、构建与镜像清单见发送板 `artifacts/wake-progress-validation.json`，S3元数据日志 `output/validation/wake-progress-airplay.log`。保持连接抓包，真实休眠唤醒仍待验收；不能将本次数秒短播当作30秒或长期播放验收。普通发送板发布包不声明已烧录，实机当前使用HCI镜像。
