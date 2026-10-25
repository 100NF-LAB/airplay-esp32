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

The repository currently has no USB Device speaker-input implementation. Descriptions of PC-to-S3 audio input, HID playback controls or `main/usb` from other upstream revisions do not describe the present source tree.
