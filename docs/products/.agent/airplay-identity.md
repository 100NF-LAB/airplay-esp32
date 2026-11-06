# AirPlay 身份、蓝牙防休眠与电量

记录日期：2026-11-05。用户入口为 [Cube](../anyplay/anyplay-cube/README.md) 和
[DSPBOX](../dspbox/dspbox-pro/README.md)。构建、主机和模拟浏览器测试不代表 iOS 或音箱实机验收。

## 名称与型号

`main/services/airplay_identity.*` 统一提供 mDNS、XML 和二进制 `/info` 的型号及显示名称。
两产品新增 `GET/POST /api/device/airplay`；GET 返回 `success/icon/model/name/advertised`，
Cube 额外返回 `disconnected_warning/battery_warning/battery_warning_level`。
POST 接受设置字段的非空子集；`name/model/advertised` 为只读。
型号与提醒策略合存于 `airplay/ap_identity` 版本化 blob，原 `device_name`、`name_follow` 及主机名键保留。

| icon | model |
| --- | --- |
| homepod | AudioAccessory1,1 |
| homepod_mini（默认） | AudioAccessory5,1 |
| homepod_2 | AudioAccessory6,1 |
| apple_tv | AppleTV14,1 |
| airport_express | AirPort10,115 |
| mac_mini | Macmini9,1 |
| imac | iMac21,1 |
| macbook_pro | MacBookPro18,1 |
| speaker | ShairportSync |

型号只影响公告与信息响应，不修改 OTA 身份、协议功能位或配对身份。实际图标映射和缓存由 iOS 决定。
generic 继续默认 HomePod mini，不提供设置 API 或蓝牙提醒。

Cube 的两个提醒默认开启，`battery_warning_level` 默认 `warning`（warning 或 critical），
另一选项 `critical` 只接受严重不足。断连前缀 `⚠️ ` 优先；电池前缀 `🪫 ` 只在当前连接的有效低电量状态生效。
动态前缀不写 NVS，不添加到 HTTP 服务名称，不修改 `.local`。基础名编辑与名称跟随始终使用原始名称。
公告显示名最多 50 个 UTF-8 字节，为 RAOP `MAC@` 预留 13 字节，在完整码点边界截断基础名。
二进制 plist 对非 ASCII 名称使用 UTF-16BE，包括 emoji 的代理对。

共享后台任务负责公告更新；UART 仅投递非阻塞状态邮箱。失败后重试，不移除服务或重启音频。
`/api/system/info` 保留基础 `device_name`，新增 `airplay_name/airplay_model`。

## 防休眠与电池缓存

Cube 原 `GET/POST /api/bt/settings` 增加 `keep_awake`，默认 false，存于 `bt_output/awake` u8。
沿用异步设置操作及查询结果；存储成功后才更新防休眠运行值。
协调器的媒体运行意图包含真实播放或防休眠，保留输出健康检查、格式验证、故障抑制及手动断开。
原 I2S 单写者在空闲时填充全零 PCM，绕过重采样和 EQ，校准优先；正常播放意图、LOGO 和 USB 路由保持独立。
纯静音是否能阻止目标音箱休眠需要实机验证。

发送端继续 UART 1.2，通过可选 `avrcp_battery` feature、`bt.battery.get` 和
`bt.battery.changed` 提供 `conn_id/supported/state/updated_ms`。
`state` 为 null 或 `normal/warning/critical/external/full_charge`，`updated_ms` 为十进制毫秒字符串或 null。
AVRCP 不提供百分比，不能把五档状态换算成百分比阈值。
S3 每 30 秒后台读回并接收变化事件，HTTP 仅使用缓存；断连、连接改变或旧响应不会沿用上一音箱读数。
`/api/bt/status.battery` 暴露电池缓存，`keep_awake_active` 区分空闲保活与真实播放。
旧发送端不发送新查询，不影响基本音频功能；新发送端对不支持电池通知的音箱返回 supported=false。

发送端 ESP-IDF 6.1 的 AVRCP 构建局部适配允许 BatteryStatusChanged，并仅为电池转发初始 INTERIM；
CHANGED 后重新订阅。音量通知行为和安装 SDK 保持原样。订阅有有限重试，失败不停止音频。
发送端实现与协议以独立工程 `E:\100NF\Code\esp32-a2dp-source` 为准。

## 验证

主机回归覆盖型号映射、UTF-8 边界、plist 实际解码、名称跟随、保存失败、公告重试，
以及防休眠开关、零 PCM、校准优先、输出切换、手动断开和旧连接电池事件。
WebUI 验证产品能力隔离、中英双语、主题、未保存编辑和失败重试。
编译使用主控 IDF 5.5.5、发送端 IDF 6.1。实机另验 iOS 图标/名称刷新、静音期间音箱休眠策略，
以及支持 AVRCP 电池通知的音箱；未知状态不得当作低电量，模拟测试不算读取真实音箱。
