# Cube 五灯与麦克风声学校准

日期：2026-11-04。用户确认实物为 COM16（ESP32-S3）、COM17（ESP32-WROOM），
两端串口探测均为 16 MB Flash；S3 为 8 MB 嵌入式 Octal PSRAM。
构建及刷写结果另以本次实际日志为准，不将算法测试视为声学验收。

## 当前接线

- S3 UART1 **TX18 → WROOM RX2/GPIO16，RX17 ← WROOM TX2/GPIO17**。
  这是用户在本次接线确认中的明确变更，早期文档的 TX17/RX18 为历史接法。
- S3 GPIO11/13/12 → WROOM GPIO26/25/34：BCLK/WS/PCM 数据。
  S3 I2S1 主机，44.1 kHz / 16-bit / stereo；WROOM I2S0 从机。
- LMD2718T271-OA5 为 PDM：CLK4、DATA6，S3 I2S0 PDM-to-PCM。
  仅校准时采集 16 kHz、16-bit 双槽，兼容麦克风静态 L/R 选择；空闲关闭时钟。
  供电、L/R 和时钟允许范围仍需原厂手册确认，不从音频检测通过推导电气兼容性。
- GPIO15 → EN、GPIO16 → BOOT：开漏释放，不在启动时复位或进入下载模式。
  GPIO9/10 → WROOM RX0/TX0 已接线；固件不驱动 TX9，避免与 COM17 下载器争用。
  S3 代理下载与日志桥接尚未实现，本轮通过两端 USB 分别刷写。
- GPIO48 串联五颗 WS2812：LOGO、BT、WIFI、MIC、POWER。

## 状态灯

`indicator_colors.c` 是纯函数；`indicators.c` 每秒读 Wi-Fi 与 UART 缓存，
`led.c` 用同一任务以 30 Hz 组合并提交五颗灯的完整帧；LOGO/状态切换只修改受锁保护的颜色缓冲，
不直接刷新灯带。清空 LOGO 只写 pixel 0，不清除其余四灯；音频侧取锁失败则跳过，
不等待物理发送。RMT 启用 DMA、256 个符号缓冲，单帧 120 数据位及复位/结束可完整预编码。
微秒定时器每 33333 us 通知发送任务，通知及过期定时事件合并，任务落后时不连续补发旧帧。
不使用 100 Hz RTOS 时钟对 33 ms 简单取整。软件发送失败记录日志；随机闪烁是否消失须实机观察。
回归 `tests/test_cube_rgb.c` 编译真实 RGB 实现，以外设桩验证单一发送入口、完整帧 DMA 配置、
延迟/静音帧、状态灯隔离、休眠和通知合并；由 `scripts/test_host.py` 一并运行。

呼吸周期 2000 ms（0.5 Hz）或 1000 ms（1 Hz），使用余弦亮度曲线。
Wi-Fi RSSI：≥−60 dBm 绿、≥−75 dBm 黄、其余红。
Classic BT `rssi_delta` 相对控制器 golden range：≥0 绿、≥−10 黄、其余红；
不能当作 dBm。未知读数蓝色常亮，离线/未连接熄灭，搜索与连接优先显示蓝色呼吸。
NVS 原 `airplay/led_bright` u8 保留，Cube 上用于 LOGO 最高亮度，默认 255/100%，旧值优先。
新增 `airplay/ind_bright` u8 专用于 pixel 1–4，缺省为 38/255（界面显示 15%）。
`GET /api/led/brightness` 继续返回 `brightness`，Cube 额外返回 `indicator_brightness`；
POST 每次用 `brightness` 或 `indicator_brightness` 修改对应一项，互不覆盖，各自保存失败不更新运行值。
共用 WebUI 两个独立保存区，DSPBOX/generic 保持原单项。夜间亮度上限分别取 min(user, cap)，
不写回用户设置；关 LOGO 不关状态灯，关状态灯不关 LOGO，休眠时两者均关闭。

LOGO 延迟由现有 `audio_sync` 设置的绝对值决定（范围 0–1000 ms），不增加 NVS 键。
`logo_delay.c` 用 64 帧环形队列保存分析时刻加延迟的单调时钟期限、能量和低频比例；
音频侧约 30 Hz 入队，发送任务每帧取出最新到期帧，与四颗状态灯一起以 30 Hz 刷新。
音频任务只短暂持有队列自旋锁，不等待延迟到期或灯带发送；灯带锁冲突时跳过该帧。
延迟绝对值改变或 LOGO 模式改变会清空旧帧，仅改变偏移符号且绝对值相同则保留队列。
0 ms 在下一个刷新帧显示。静音帧也排队；暂停、断开、关灯等模式切换清除旧律动，下一帧生效。
渲染时应用当前亮度及夜间上限，状态灯不加音频偏移。定时精度受约 30 Hz 分析和 33.3 ms 刷新周期影响，
实际声光同步仍需蓝牙音箱验收，不能以构建或队列测试替代。队列回归见 `tests/test_logo_delay.c`。

LOGO 音频分析取自 EQ 后、音量处理前；HSV 的 V 为音乐能量 norm × 有效 LOGO 亮度，
保留音乐本身的明暗律动，移除播放音量百分比的额外缩放，真实静音频段仍熄灭。
第 2–5 颗直接使用独立指示灯亮度，不再乘 0.5；呼吸峰值同样直接使用该设置。

## 发送端蓝牙名称

`bt_uart.c` 读取 S3 的 `ESP_MAC_WIFI_STA`，生成 `ANYPLAY-Cube-%02X%02X`，
本板 S3 `b8:1f:3f:aa:72:d4` 对应 `ANYPLAY-Cube-72D4`，不使用 WROOM 自己的 MAC。
握手和配置缓存就绪后、自动连接音箱前检查发送板 `config.device_name`；不匹配时复用
UART 1.2 的 config.get/set/apply/save 事务，仅 patch `device_name`，读回 active 与 saved 验证。
如发现 staged 与 active 不同，跳过本轮自动改名，避免应用其他客户端的未提交配置。
每次握手复位仅尝试一次；名称匹配时不重配置、不重复写 NVS。名称改动需要空闲重配置，
首次同步可能断开旧连接，再按原自动连接策略恢复；配对记录、I2S、编码及音量配置保留。
`/api/bt/status.local_name` 只读缓存提供实际已应用名称。现有 WROOM 固件已支持此配置流程，
无需硬编码 S3 MAC 或修改发送端默认配置；独立发送端工程保持原样。
主机覆盖 MAC 来源、patch、apply/save 读回、无重复写入及 staged 冲突，见 `tests/test_bt_uart.c`。

## 校准接口与时序

`GET /api/audio/calibration` 返回 active、state、error、offset_ms、三次 measurements。
`POST` 空正文或 `{}` 启动异步任务，返回 202；音频未就绪、AirPlay 已连接、
静音、蓝牙未连接或输出 USB 时返回 409。已有手动 `/api/audio/sync` 接口保持原语义。

测试信号通过现有 I2S 音频任务注入，保持单写者；绕过 EQ/重采样以保留模板，
继续经过正常音量、静音、物理音量交接和夜间限音。并发 AirPlay 接入/有效 PCM 会取消。
先启动并预热 A2DP，再采集五秒双槽录音，间隔播放三次 64 ms、700–3000 Hz Hann 加窗 chirp。
峰值源信号 4096（约 −18 dBFS），不主动调高已保存的音箱音量。

录音首个 DMA 完成中断时间减去 160 帧/16 kHz（10 ms）作为采集零点；
发送时间使用既有输出队列游标估算第一样本离开 I2S 的时间，排除主机 DMA 队列延迟。
在 0–1000 ms 外部延迟范围搜索双槽归一化正交相关；接受阈值 0.35，
拒绝低 RMS、削波、强竞争回声、RX 队列溢出、连接 ID 改变与三次跨度大于 15 ms。
成功保存三次延迟中位数的负整数到原同步偏移设置；失败不写 NVS。
结果包含声传播、PDM 滤波延迟以及 I2S DMA 时间量化误差，不能声称亚毫秒绝对精度。

相关源码：`calibration.c`、`calibration_math.c`、`audio/audio_output.c`、
`data/www/anyplay.js`。相关主机回归：`tests/test_cube_hardware.c`。
