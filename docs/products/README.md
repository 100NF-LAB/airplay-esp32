# 产品文档

按系列和型号分别查阅功能、WebUI、引脚及升级说明。

| 系列 | 型号 | 说明 |
| --- | --- | --- |
| ANYPLAY | [ANYPLAY Cube](anyplay/anyplay-cube/README.md) | ESP32-S3 主机接收 AirPlay，独立 ESP32 发送板连接蓝牙音箱 |
| DSPBOX | [DSPBOX Pro](dspbox/dspbox-pro/README.md) | ESP32-S3 接收 AirPlay，通过 S/PDIF 与 UART 接入 BP1048 音频系统 |

## 目录约定

```text
products/
├── README.md                         # 产品索引
├── .agent/                           # 共用架构、WebUI 规范、构建与维护
├── anyplay/
│   ├── anyplay-cube/README.md         # Cube 使用与接线
│   └── .agent/                       # ANYPLAY 技术资料与硬件规划
└── dspbox/
    ├── dspbox-pro/README.md           # Pro 使用与接线
    └── .agent/                       # DSPBOX 技术资料与历史记录
```

每个型号保留一份简要说明；详细架构、协议与验证资料见 [Agent 索引](.agent/README.md)。
新增型号使用自己的目录，已有型号的引脚与升级身份不混用。
