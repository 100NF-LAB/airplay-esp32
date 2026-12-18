# USB audio

USB Host and USB Device are different roles. Select the role that matches the equipment on the other end of the cable.

## ANYPLAY Cube: USB Host output

USB Host is **disabled by default** while device compatibility is being validated. The build switch is `CONFIG_ANYPLAY_CUBE_USB_HOST=n` in `products/anyplay-cube/sdkconfig.defaults`. To opt in, change it to `y` and rebuild with `python scripts/firmware.py --product anyplay-cube --action build --fresh`; an incremental build retains its generated sdkconfig.

When disabled, the application excludes the Host adapter and output router, does not initialize the Host controller/PHY or configure GPIO19/20 for Host operation, and does not register `/api/audio/output`. It reports `capabilities.usb_host=false`, so WebUI hides USB controls and makes no output API requests. Bluetooth I2S, software EQ and night limits remain available. The saved `airplay/usb_route` preference is preserved but cannot enable a feature excluded at build time. The secondary USB Serial/JTAG console stays disabled; UART0 remains available. This option does not switch off an externally supplied VBUS rail. The dependency lock remains pinned; unused driver libraries may still be compiled by ESP-IDF, but Host code is not linked into the disabled application.

The following behavior applies only to builds with Host enabled. Cube can send decoded AirPlay audio to a directly attached USB sound card or USB speaker. The S3 applies software EQ, volume and night limits before sending stereo PCM. Automatic USB selection defaults to on within such builds and can be disabled in Audio settings. A compatible, ready USB output takes priority over Bluetooth; disconnecting it or a transfer fault returns output to Bluetooth without deleting pairing or disconnecting the Bluetooth speaker.

The first supported device set is **UAC 1.0, stereo 16-bit PCM, synchronous or adaptive OUT with 1 ms endpoint intervals**, at **44.1 kHz or 48 kHz**. Cube prefers 44.1 kHz and resamples when the device requires 48 kHz. UAC 2.0, asynchronous/feedback endpoints, microphones, hubs and multi-device routing are outside this implementation. A device's UAC1 label alone is not a compatibility guarantee; its actual descriptors and a playback test determine compatibility.

Switching outputs fades the old output to zero, confirms its media/driver stop, waits a 120 ms drain guard, clears the I2S DMA ring with zero PCM and fades the new output in. Idle devices also select USB automatically; a new AirPlay session starts at the selected USB sample rate. A failed handover or USB transfer backs off for 30 seconds. Three faults on one USB connection latch the device off until reconnecting it or turning automatic USB selection off and on. If the pinned driver cannot confirm that an endpoint stopped, output stays muted until physical USB removal; it does not claim a successful Bluetooth handover. The interface reports the current output, USB device, negotiated sample rate and connection/error state. `GET /api/audio/output` returns these values; `POST /api/audio/output` accepts `{"auto_usb":true}` or `{"auto_usb":false}`. The preference is stored in a separate versioned `airplay/usb_route` NVS record.

The S3 internal USB PHY uses **GPIO19 D- / GPIO20 D+**. Host mode requires a connector and **5 V VBUS supply wired for Host operation**, including the correct USB-C role configuration when applicable. Firmware does not create a 5 V supply. An external powered OTG arrangement may be used only with wiring that prevents power-source backfeeding. Product PCB routing and power capacity must be checked before attaching an external sound card.

USB Host occupies the internal USB PHY. Cube disables the secondary USB Serial/JTAG console and keeps UART0 logs; use the UART bridge or OTA for normal updates. Entering ROM download mode is a separate USB role.

The pinned class driver is `espressif/usb_host_uac` 1.5.0 on ESP-IDF 5.5.5. Its TX callback reports buffer watermarks, not the exact acoustic playback cursor; USB timing uses an explicitly approximate queue-delay model. Production adapter host tests cover bounded write/lock failures, disconnect during write, deferred close, failed-stop handling, retry limits, fragmented API requests and failed-storage readback. Software builds and these tests do not establish real sound-card compatibility or uninterrupted playback. USB and Bluetooth playback, hot plugging, EQ and night limits require separate board acceptance.

## Upstream generic configuration: USB Device source

The existing `CONFIG_AUDIO_OUTPUT_USB` backend is retained for generic builds. It makes the ESP32 appear as a **USB microphone/audio input device** to a connected Host, such as a PC recording in Audacity. It uses `espressif/usb_device_uac` and TinyUSB. It does not make the S3 a Host and cannot directly drive an ordinary USB sound card or USB speaker that is itself a Device.

This backend uses the compiled `CONFIG_UAC_SAMPLE_RATE` (48 kHz by default), matching `CONFIG_OUTPUT_SAMPLE_RATE_HZ`. AirPlay input is resampled if required. Enable it using `config/sdkconfig.defaults.usb` on an OTG-capable chip. This generic role and Cube Host never initialize the USB PHY at the same time.

## Generic USB speaker and HID controls

Boards with a USB OTG port can present themselves to an attached computer as a **stereo USB
speaker**. Audio sent by the host plays through the same output path AirPlay uses, sharing
its channel mode, EQ and volume control.

!!! warning "Needs USB OTG and a device-role port"

    Only the ESP32-S2, S3 and P4 have a USB OTG peripheral. The D+/D- pins must also be
    routed to a connector wired for device role (CC pulldowns). The original ESP32 cannot
    do this at all.

The board enumerates as a composite device: a USB Audio Class speaker plus an HID
consumer-control interface that sends media keys back to the host.

## How it works

- AirPlay and USB audio are **mutually exclusive at runtime**, much like
  [Bluetooth](bluetooth.md)
- AirPlay is suspended as soon as the host starts streaming
- The output is handed back once the host stream has been idle for
  `CONFIG_USB_AUDIO_SINK_IDLE_MS`, 2000 ms by default
- Host volume and mute follow the computer's own slider — on the DAC where it has a volume
  control, and in software where it does not
- [Hardware buttons](buttons.md) send play/pause, track skip, volume and mute to the host
  over HID, since UAC itself carries no transport controls

## Sample rate

USB audio runs at **48 kHz**. `CONFIG_UAC_SAMPLE_RATE` must equal
`CONFIG_OUTPUT_SAMPLE_RATE_HZ`, because nothing resamples on this path and the descriptor
advertises a single fixed rate.

!!! danger "44100 Hz does not work"

    `usb_device_uac` derives its FIFO drain rate from `sample_rate / 1000`, an integer
    division. At 44100 that truncates 44.1 frames per millisecond to 44. The feedback
    endpoint uses `AUDIO_FEEDBACK_METHOD_FIFO_COUNT`, so that FIFO is the control variable
    and the host settles at 44000 frames/s while I2S consumes 44100. The resulting deficit
    of roughly 100 frames per second slowly drains the buffer and then glitches
    continuously. 48000 divides into 1 ms frames exactly.

TAS58xx boards default to 48 kHz for this reason, and because the driver's EQ coefficients
are computed for 48 kHz. AirPlay's 44.1 kHz stream is resampled on the way out.

## Build environments

| Environment | Board |
| --- | --- |
| `esp32s3-uac` | ESP32-S3 + PCM5102A |
| `esparagus-audio-brick-dual-uac` | [Esparagus Audio Brick Dual](../boards/esparagus-audio-brick-dual-dac.md) |
| `louder-esp32-s3-mini-uac` | [Louder-ESP32-Mini](../boards/louder-esp32.md#usb-audio) |

USB audio is enabled by layering `config/sdkconfig.defaults.uac` onto a board's defaults. To
add it to a [custom board](../boards/custom.md), put that file **last** in your
`SDKCONFIG_DEFAULTS` chain so it can override the sample rate.

## Device name

`CONFIG_USB_AUDIO_SINK_PRODUCT` sets the name the host displays. It is used both for the
product string and for the audio interface, which is what Windows Device Manager shows for
a composite function.

!!! tip "Windows caches the name"

    Windows stores descriptor strings per VID/PID/revision, so after changing the name it
    may keep showing the old one. Bump `bcdDevice` in `main/usb/usb_descriptors.c` to force
    a re-read.

## Caveats

- **macOS** and Windows want the rate feedback in different formats (10.14 and 16.16).
  The firmware guesses the host from the order it reads the descriptors in, which is
  logged as `USB mounted (host looks like …)`, and picks the format to suit, so one
  build plays on both. `CONFIG_UAC_SUPPORT_MACOS=y` forces the macOS format for every
  host if the guess is ever wrong.
- **No USB console.** TinyUSB claims the USB PHY, so USB-Serial-JTAG cannot also act as a
  console. Logs stay on UART0, and you must hold BOOT while resetting to reflash over USB.
  [OTA updates](../reference/ota.md) avoid the problem entirely.
