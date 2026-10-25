# 产品技术资料索引

本目录供 Agent 和维护者查阅。用户入口为[产品简要说明](../README.md)；
仓库级约定以 [AGENTS.md](../../../AGENTS.md) 为准。

## 共用设计与维护

| 文档 | 内容 |
| --- | --- |
| [架构、构建、升级与维护](maintenance.md) | 产品身份、主线与上游同步、WebUI/主机名及名称跟随接口、NVS、构建、打包、OTA 和实机验收模板 |
| [WebUI 与文案规范](webui-standard.md) | 页面归属、响应式布局、主题、控件、反馈、中英文文案和界面验收 |
| [日期时间、夜间模式与音频扩展](time-night-eq-usb.md) | SNTP/时区、限音与亮度策略、软件 EQ、USB Host 开关和接口、性能与硬件验收边界 |

## 产品专属资料

| 文档 | 内容与使用范围 |
| --- | --- |
| [ANYPLAY 蓝牙输出](../anyplay/.agent/bluetooth-output.md) | 双板接线、UART 协调、音量回退、HTTP API、名称跟随、元数据和排查；含迁移前参考内容 |
| [ANYPLAY 历史验证](../anyplay/.agent/bluetooth-validation.md) | 迁移前的烧录、播放、休眠诊断及证据边界，不代表当前 Cube 固件验收 |
| [DSPBOX BP1048 串口协议](dspbox-pro/uart_protocol.md) | 原始协议资料；具体实现支持以当前后端源码为准 |
| [DSPBOX 历史变更](dspbox-pro/CHANGELOG.md) | 源工程历史记录；当前产品版本从 `products/dspbox-pro/version.txt` 读取 |

USB 的上游 Device 与 Cube Host 角色差异另见 [USB audio](../../features/usb-audio.md)。
当前 Cube 默认关闭 Host，网页不显示 USB 控件；不得因历史设计描述或保存的自动切换偏好而默认启用。

## 编辑与查证

- 用户文档仅保留外层 `README.md`，新增架构、接口与测试细节写入对应 `.agent` 目录。
- 当前行为优先核对 `products/` 默认配置和 `main/` 实现；历史名称、提交、路径和实测结果不改写为当前事实。
- 文档迁移要更新引用。历史证据未随源工程迁入时，保留原工程路径并说明，不伪造当前可用的文件链接。
- 固件包、日志及哈希清单保持原始内容；仅整理文档不重建或重新标记已交付产物。
