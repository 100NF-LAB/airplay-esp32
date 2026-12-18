# DSPBOX Pro

[返回产品目录](../../README.md)

DSPBOX Pro 默认使用 ESP32-S3，也提供 ESP32-C5 开发方案。主控通过 Wi-Fi 接收 AirPlay 音频，经 S/PDIF 接入 BP1048 音频系统，
通过 UART 联动音源、音量与播放状态，并使用 SH1106 OLED 显示曲目信息。

## 功能与首次使用

- AirPlay 音频接收、BP1048 音量及音源联动、切换音源时的音量保护。
- SH1106 OLED 显示中文曲目信息、音量和播放状态，支持息屏设置。
- 设备名称、本地访问地址、指示灯、日期时间及夜间模式设置。
- 不提供 Cube 的蓝牙音箱管理、S3 软件 EQ 或 USB Host 输出控件。

1. 完成音频及控制接线；首次开机或未配置网络时，连接 `DSPBOX_Pro-Setup` 热点，默认无密码。
2. 打开自动弹出的配网页面；未弹出时访问 `http://192.168.4.1/`，选择 **2.4 GHz Wi-Fi** 并保存。
3. 手机或电脑回到同一局域网，访问 `http://dspbox-pro-xxxx.local/`。
4. 在 iPhone、iPad 或 Mac 的 AirPlay 输出列表中选择 DSPBOX Pro。

`xxxx` 是 S3 Wi-Fi STA MAC 的最后四位小写十六进制，保留前导零，例如 `0ab0`。
`.local` 需要客户端及网络支持 mDNS；无法访问时，可从路由器设备列表查询 IP 后访问。

## WebUI

| 页面 | 主要设置 |
| --- | --- |
| 网络 | Wi-Fi 扫描、连接与网络状态 |
| 音频 | 音源切换音量保护 |
| 通用 | AirPlay 名称、图标、本地主机名、屏幕、指示灯、日期时间与夜间模式 |
| 系统 | 设备信息、固件更新、重启与日志 |

支持中英双语和浅色、深色、跟随系统三种外观。电脑使用侧栏，手机和平板使用底部导航。
参数修改后点击对应设置区的保存按钮。

“AirPlay 图标”可选择 HomePod、HomePod mini、HomePod 第二代、Apple TV、AirPort Express、
Mac mini、iMac、MacBook Pro 或通用扬声器，默认 HomePod mini。保存后无需重启；
iOS 可能缓存图标，重新打开 AirPlay 输出列表或重新连接后查看。部分选项可能使用相同图标。

联网后自动校时，此后每小时同步；首次打开网页时采用手机或电脑的时区，也可手动修改。
夜间模式默认关闭，默认时段 **22:00–07:00**，最大音量 **60%**、指示灯最大亮度 **20%**，
两项均可调整至 0–100%。尚未校时时不执行限制；夜间结束后恢复指示灯亮度，已降低的音量不会自动调高。
OLED 使用独立的屏幕设置，不受夜间指示灯亮度上限控制。

AirPlay 名称与访问主机名互不影响。修改主机名前会提示：
**“修改后将无法通过产品标签上的二维码扫码进入”**。新地址在重启后生效；
选择“恢复默认”并重启后，可重新使用默认地址及对应标签二维码。

## ESP32-S3 主控引脚

下表为当前默认接线，均为 **ESP32-S3 GPIO 编号**，不是开发板插针序号。
主控使用 16 MB Flash、Octal PSRAM；UART 为 3.3 V TTL、115200/8N1，各模块使用板上 GND 共地。

| 功能 | S3 引脚 | 方向 | 连接对象 / 说明 |
| --- | --- | --- | --- |
| S/PDIF 数据 | GPIO15 | 输出 | BP1048 音频输入电路，44.1 kHz |
| 控制 UART1 TX | GPIO17 | 输出 | BP1048 RX |
| 控制 UART1 RX | GPIO18 | 输入 | BP1048 TX |
| OLED I²C SDA | GPIO40 | 双向 | SH1106 SDA |
| OLED I²C SCL | GPIO41 | 时钟输出 | SH1106 SCL |
| RGB 数据 | GPIO48 | 输出 | RGB 选择电路的 S3 数据输入 |
| RGB 控制权选择 | GPIO47 / RGB_SEL | 输出 | 选择电路：低为 BP1048，高为 S3 |
| 电源地 | 板上 GND | — | BP1048、OLED 及 RGB 电路共地 |

GPIO15 是芯片数字信号，须经过相应接口电路，不能直接视为同轴或光纤接口。
RGB 通过选择电路切换控制权，不把 BP1048 与 S3 的数据输出直接短接；OLED 和灯珠供电按实际模块规格连接。
原生 USB GPIO19/20 不作为本产品的音频输出。

## ESP32-C5 主控开发接线

使用 [ESP32-C5-WROOM-1-N16R8](https://www.espressif.com/sites/default/files/documentation/esp32-c5-wroom-1_wroom-1u_datasheet_en.pdf)
自制底板，16 MB Flash、8 MB Quad PSRAM。使用 3.3 V 电平和共同的 GND，方向相对 C5。

| 功能 | C5 GPIO | 方向 | 对端 |
|---|---|---|---|
| S/PDIF | 9 | 输出 | BP1048 数字音频输入电路，44.1 kHz |
| UART1 TX / RX | 23 / 24 | 输出 / 输入 | BP1048 RX / TX，115200/8N1 |
| OLED SDA / SCL | 0 / 1 | 双向 / 输出 | SH1106，0x3C，上拉到 3.3 V |
| RGB 数据 | 6 | 输出 | RGB 选择电路的主控数据输入 |
| RGB_SEL | 2 | 输出 | 低为 BP1048，高为 C5 |
| UART0 TX / RX | 11 / 12 | 输出 / 输入 | 调试器 RX / TX |
| USB D− / D+ | 13 / 14 | 双向 | USB Serial/JTAG 下载及日志 |

GPIO0/1 用于 OLED，不接外部 32 kHz 晶振。GPIO15 留给 PSRAM。GPIO27、28 保持上拉，
按住 GPIO28 拉低并复位可进入下载模式。上板后需验证 BP1048 音量保护、切换休眠及 OLED 唤醒。

## 固件更新

选择 **`dspbox-pro`** 固件，不能与 ANYPLAY Cube 互刷。
网页资源有更新时同步更新应用和配套 SPIFFS；单独应用 OTA 不更新网页。
已有设备使用配套分段升级包保留 Wi-Fi、设备名和产品设置；`factory.bin` 用于新机初始化，会覆盖已有设置。

在仓库根目录运行 `python scripts/firmware.py`，按菜单选择 DSPBOX Pro、操作与实际端口。
S3 主控使用 ESP-IDF 5.5.5。BP1048 固件单独升级。

C5 主控使用 ESP-IDF 6.1 开发配置，运行
`python scripts/firmware.py --product dspbox-pro --chip esp32c5 --action build --fresh`。
应用及 SPIFFS 在 `build/products/dspbox-pro-esp32c5/`。升级请选择同型号、同芯片镜像。
