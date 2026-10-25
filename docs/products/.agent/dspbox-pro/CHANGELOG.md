# Changelog

Versioning: X.Y.Z. +0.1 for large feature updates, +0.0.1 for bug fixes /
tiny feature increments.

## 0.1 — ESP32-S3 S/PDIF output (initial)

- New `esp32s3-spdif` build environment: single-wire S/PDIF digital output on
  GPIO15 (amedes I2S bit-bang), 44.1 kHz native, with full channel-mode support
  (Stereo / Left / Right / Mono + NVS persistence).
- External BP1048 Bluetooth SoC controlled over UART (GPIO17 TX / GPIO18 RX):
  on AirPlay connect the SoC is switched to an S/PDIF input mode (optical 13 or
  coaxial 14, auto-detected from the modes it reports) and its volume is driven
  remotely; on AirPlay disconnect the SoC's previous mode (and volume) is
  restored after a 3 s idle delay so quick reconnects don't flap the mode.
- AirPlay volume commands adjust the SoC over UART, not the local S/PDIF level
  (`CONFIG_DAC_CONTROLS_VOLUME` keeps the S/PDIF bitstream at full scale).
- All BP1048 activity is logged on the default serial console (UART0, tag
  `bp1048`).

## 0.2 — SH1106 I2C OLED display (128x64)

- New `esp32s3-spdif-sh1106` build environment on top of the S/PDIF config:
  drives a 128x64 SH1106 OLED over I2C (SDA=GPIO40 / SCL=GPIO41) using the
  existing u8g2 backend (`components/display/display.c`). Shows AirPlay track
  metadata (title/artist/album), a playback progress bar, and connection
  state (standby / connected / playing / paused) with scrolling text.
- The `esp32s3-generic` board now brings up the display I2C bus (under
  `CONFIG_DISPLAY_ENABLED && CONFIG_DISPLAY_BUS_I2C`) and hands it to
  `display_init()`; other build environments are unaffected.
- Chinese (and other GB2312) track metadata renders via the WenQuanYi 13px
  font (`CONFIG_DISPLAY_CJK_FONT`, ~220 KB in flash); ASCII titles still draw
  but are no longer bold. Characters outside GB2312 are skipped.

## 0.2.1 — Volume overlay

- Adjusting AirPlay volume shows the percentage in the OLED top-right corner
  (reusing the `||` pause-indicator spot) for ~1 s after the last change, then
  it disappears. While paused and adjusting, the `||` yields to the volume
  number and returns once it clears.
- Volume changes are broadcast to the display via a new `RTSP_EVENT_VOLUME`
  (carrying a 0-100 linear percent that matches the sender's AirPlay slider),
  emitted from `rtsp_conn_set_volume()` so both local buttons and the remote
  slider trigger it. The display task is woken with a task notification so the
  overlay appears immediately even during the 1 s play-state refresh cadence.
  Mute toggle is out of scope (doesn't route through the volume path).

## 0.2.2 — OLED auto-blank on idle

- The OLED turns off (power-save) after 15 s idle while paused or
  disconnected (no AirPlay client), to save the panel and power. Connecting,
  playing, pausing, disconnecting, or adjusting volume wakes it immediately;
  the display task sleeps until woken while blanked.

## 0.2.3 — Display sleep setting

- The OLED sleep timeout is now configurable in the WebUI (Device Settings →
  Display Sleep): Never / 0s / 5s / 15s / 30s / 1min / 3min / 5min / 15min /
  30min / 1h, default 15 s. It persists to NVS and hot-reloads into the
  running display, so changes take effect immediately (e.g. switching to
  Never while blanked turns the OLED back on right away). The setting is
  exposed only on OLED/u8g2 builds; ST7789 and headless builds don't show it
  (the endpoint isn't registered, and the page hides the control).

## 0.3 — WebUI bilingual (Chinese/English)

- The WebUI now defaults to Chinese and can be toggled to English via a
  language switcher in the header of every page (index / EQ / logs /
  speedtest). The choice persists to NVS (`ui_lang`) and is shared across
  browsers: a first visit with no local preference adopts the persisted value.
- A shared `lang.js` (served at `/lang.js`) holds the full dictionary and the
  helpers (`t`, `setLang`, `applyI18n`, `reconcileLang`). It is included
  synchronously in `<head>` and hides the body until translations are applied,
  so the default-Chinese UI never flashes English first; if `lang.js` fails to
  load the page degrades to its raw English markup instead of a blank screen.
- New `/api/system/language` GET/POST endpoints read/write the language; the
  POST also forwards the value to the display layer so a future bilingual OLED
  renderer can adopt the same switch. The display stub is OLED-only and stores
  the value (loaded at boot) without re-rendering yet — the OLED UI-label
  localization is reserved for a follow-up.

## 0.3.1 — WiFi scan fix for LAN browsing

- "Scan Networks" now works when the WebUI is reached via the device's LAN IP.
  It previously disconnected STA to run the scan, which dropped the device off
  the very network the browser is on, so the scan completed but the HTTP
  response failed (`EHOSTUNREACH`) and the page showed "scan failed".
- `wifi_scan()` now scans while connected (the 25 s beacon timeout keeps the
  link through the ~1–2 s all-channel scan), so the response is delivered and
  the connection survives. A `s_scan_in_progress` guard still suppresses the
  auto-reconnect for any spurious disconnect mid-scan, with `wifi_scan()`
  reconnecting at the end only if a disconnect actually fired.

## 0.3.2 — WebUI: AirPlay and firmware version fields

- The System card's version display is split into two fields. "AirPlay
  Version" shows the upstream AirPlay-receiver project version from
  `version.txt` (read via the ESP app description — it tracks the main branch).
  "Firmware Version" shows this changelog's latest `## X.Y` or `## X.Y.Z`
  heading, extracted at CMake configure time and injected as a
  `FIRMWARE_VERSION` compile definition, so it auto-tracks the changelog with
  no separate bump step. The previous single "Firmware" field showed only the
  upstream version.

## 0.4 — Device model identity

- New Kconfig options `CONFIG_DEVICE_MODEL` (machine code, e.g.
  `DSPBOX_Pro`) and `CONFIG_DEVICE_MODEL_DISP` (human display name, e.g.
  `DSPBOX Pro`) let a product variant brand itself at compile time without
  touching code.
- The captive-portal AP SSID is now derived from the model (`<MODEL>-Setup`)
  so each product broadcasts its own setup network; the legacy fixed
  `CONFIG_DEFAULT_AP_SSID` is kept for compatibility but no longer drives the
  broadcast SSID by default.
- The default AirPlay device name is now the model display name, so each
  model advertises itself by its model name until the user renames it.
- The WebUI page title (h1) shows the model display name — it is
  language-independent and does not switch with the Chinese/English toggle —
  and the browser tab shows `Model - AirPlay device name` (e.g.
  `DSPBOX Pro - JBL Quantum Duo`), omitting the suffix when the device name
  equals the model. `/api/system/info` exposes `device_model` and
  `device_model_disp`.
- The OLED standby/boot screen shows the model display name.
- Per-env sdkconfig defaults set the values (the `esp32s3-spdif-sh1106` OLED
  variant ships as `DSPBOX Pro`).

## 0.5 — Boot/standby screen with WiFi status

- The OLED boot/standby screen shows the product model centered in bold
  (16px), a second 8px line with the firmware version left (`v0.5`) and the
  current STA IP right (shown once connected), and the live WiFi status at
  the bottom.
- The WiFi status reflects the state pushed by the wifi layer:
  `连接中 <SSID>` (connecting), `已连接 <SSID>` (connected), or
  `等待配网 <AP-SSID>` (AP up for provisioning). English variants are used
  when the CJK font isn't compiled in or the UI language is English. The IP
  is shown separately at the top so the status line reports the network name.
- The status line is centered when it fits the display and scrolls horizontally
  only when it overflows (e.g. the provisioning prompt with the AP SSID),
  reusing the existing seamless scroll mechanism.
- The screen stays visible (does not auto-blank) while connecting or
  awaiting provisioning so the user can read the status / AP SSID; it still
  blanks after the configured timeout once WiFi is up and idle.
- New `display_set_wifi_status()` / `display_set_wifi_ip()` APIs let the wifi
  layer push the state and IP without the display component depending on the
  wifi component; the firmware version is pushed from main via
  `display_set_firmware_version()` (the `FIRMWARE_VERSION` macro is private
  to the main component).
- The version/IP line uses the Helvetica 8 font: its `.` is a single pixel,
  whereas the 5x8 bitmap font's dot is a 3x3 star shape that reads as an
  asterisk at this size (visible in `v0.5` and the dotted IP address).
- Fixed the topmost pixel of CJK characters being shaved off when the status
  line scrolled (the scroll clip window now leaves a 1px margin above the
  font ascent).
## 0.6 — OLED splash + redesigned standby

- Boot splash: when `CONFIG_DISPLAY_SPLASH` is enabled (OLED 128x64 only),
  CMake runs `components/display/make_splash.py` on every build to convert the
  configured BMP (`CONFIG_DISPLAY_SPLASH_IMAGE`, default
  `assets/DSPBOX Pro.bmp`) into an embedded 1bpp XBM. Changing the BMP
  rebuilds the splash automatically — no manual encode step. The splash stays
  for `CONFIG_DISPLAY_SPLASH_DURATION_MS` (default 2 s); the firmware version
  (`vX.Y`) is drawn only in the bottom 8px of the splash, not on standby.
- Standby layout (128x64): centered title (16px) → 6px → WiFi status label
  (16px band; Chinese via wqy13) → 6px → 1px separator → bottom bar with
  WiFi name left and STA IP right (Helvetica 8). Status no longer embeds the
  SSID. The bottom bar keeps at least 16px between name and IP, truncating the
  WiFi name with `...` when needed.
- WebUI Device Settings → Standby Title chooses product model
  (`CONFIG_DEVICE_MODEL_DISP`) or AirPlay device name (NVS); persisted via
  `/api/display/title_mode`. The WebUI page header still shows the product
  model. Date/time title mode is deferred (no SNTP yet).
- `esp32s3-spdif-sh1106` enables the splash by default.

## 0.7 — BP1048 status poll, BT media OLED, volume ring

- BP1048 UART now polls system status (~100 ms) for current mode and music
  volume, and polls media overview (`0xEB`) ~250 ms while in Bluetooth / USB /
  TF modes so the OLED can show title, artist (parsed from `"Artist - Title"`),
  album, and play progress like AirPlay. GBK text is converted to UTF-8.
  Title/album version is only advanced after a successful UART read so timeouts
  retry; play-state edges force leave of the bare "Connected" screen. Key UART
  ops (mode/volume/media) log on UART0 under tag `bp1048`.
- Boot probe: if the SoC does not answer within 3 s, the OLED shows a
  bilingual fatal screen (`系统异常 / 请断电重启`) and stays there until
  power-cycle. On success, available modes are queried once and the highest
  preference among USB → AUX → Bluetooth is selected (AirPlay optical/coaxial
  are not chosen at boot; they remain the AirPlay path).
- Mode changes show a short full-screen overlay; when `assets/mode/MODE_*.bmp`
  are present they are embedded at build time, otherwise bilingual text is
  used. Optical/coaxial map to the AirPlay overlay. Overlay flaps during
  AirPlay↔BT handoff are suppressed (mode settle after `set_mode`, no poll
  overlays while coexistence owns the icon, skip re-flash when mode unchanged).
- Volume UI: AirPlay or SoC volume changes show a full-screen ring with a
  centered percent (no `%`); the old top-right percentage overlay is removed.
- AirPlay (optical/coaxial) standby status shows `等待连接` / `Waiting` while
  WiFi is up but no AirPlay client is connected; the session-connected idle
  screen uses the same standby layout with `已连接` / `Connected`.
- Boot splash always runs its full duration (default 3 s); BT/AirPlay connect,
  MODE_* overlays, and now-playing UI are deferred until the splash ends.
- AirPlay disconnect schedules restore to the previous SoC mode after an idle
  delay; `PLAYING` / `CLIENT_CONNECTED` cancel that restore (not only
  `CLIENT_CONNECTED`). If the SoC is manually switched away from S/PDIF while
  AirPlay is active, AirPlay is paused and the OLED follows the local mode
  (e.g. Bluetooth media); AirPlay `PLAYING` switches back to optical/coaxial
  and continues.

## 0.7.1 — Separate standby / playing OLED sleep

- Display sleep is split into standby (default 15 s; also applies when paused
  or connected-idle) and playing (default Never). Configurable in WebUI Device
  Settings; persisted separately in NVS. `/api/display/sleep` returns/accepts
  `standby` and `playing` (legacy `sleep` still maps to standby).
- Standby center label follows input: AirPlay idle `等待连接`, AirPlay
  connected `已连接`, Bluetooth `蓝牙模式`, AUX `线路输入`/`LINE IN`, USB
  `USB输入`/`USB`. AUX/USB stay on standby (standby sleep, wake on volume).
  Bluetooth only shows now-playing when media text is available; without it
  the standby timeout blanks the OLED (volume / new metadata wake).
- WebUI → Bluetooth: experimental “show media info on screen” (default off).
  When off, BT never leaves standby, never polls `0xEB` media text, and OLED
  sleep follows the standby timeout.
- Fix: after the MODE_* icon linger expires, force a redraw so the OLED leaves
  the icon frame for standby (previously stuck until volume woke the task).
- OLED feel: u8g2 I2C Fast Mode 400 kHz (was 100 kHz); scroll ~33 ms, volume/
  mode overlays 50 ms; `esp32s3-spdif-sh1106` idle poll 250 ms.

## 0.7.2 — Sound-effect OLED overlay

- Poll BP1048 EQ profile index from status (`0xF8` byte 12) and load profile
  names once via `0xF1`. On boot (after splash) and whenever the index
  changes, the OLED shows `音效N` (~32px) over the English name (16px, e.g.
  `Effect1_F`). Boot sequence is splash → effect → mode icon.
- Fix: now-playing scroll clip keeps 2px above font ascent (and clamps y≥0) so
  CJK glyph tops are no longer shaved; title/artist/album baselines nudged
  down for headroom.

## 0.7.3 — BP1048 power-off sense via UART RX

- BP1048 TX (ESP32 RX) held low for ~200 ms is treated as SoC powered off:
  OLED shows `已关机` / `POWER OFF` for 1 s, then blanks; WiFi, AirPlay, and
  status LEDs are stopped. While off, only the RX line is polled at 1 Hz.
  When TX returns high, WiFi/LEDs resume and the boot UI replays
  (splash → effect → mode).
- Boot waits for RX high before UART probe (same power-save hold if TX is
  low at start). `系统异常` only when RX stays high but status (`0xF8`) never
  answers; TX low is never fatal.
- RGB_SEL on GPIO47: low = BP1048 drives RGB, high = ESP32 drives RGB.
  Boot defaults to low (BP1048); ESP ownership will be wired later.

## 0.7.4 — SoftAP provisioning WebUI reliability

- Raise httpd open-socket budget and serialize config-page API loads so the
  status bar no longer sticks on `加载中...` during SoftAP setup.
- WiFi scan is async + polled: SoftAP clients survive channel hops and can
  fetch results after briefly rejoining the setup AP.
- Do not `esp_wifi_connect()` with an empty STA SSID (was racing scans during
  provisioning). Keep scan results cached until `?refresh=1`.
- Save WiFi credentials: send the HTTP response before restarting (fixes
  SoftAP `httpd_sock_err` / errno 104 on Connect).
- SoftAP: disable WiFi modem sleep (`WIFI_PS_NONE`); raise httpd sockets to 12;
  WiFi save / restart use GET navigation (captive browsers often break POST).
- SoftAP provisioning: `/api/system/info` reports the AP gateway IP
  (`192.168.4.1`) when STA is not connected.
- Fix: missing `}` in `loadBtMediaDisplay` left the page script unparseable so
  every `onclick` handler (scan / connect / restart / settings) did nothing;
  only `<a href>` and `lang.js` still worked.
- `upload-all.cmd` now runs build → firmware upload → SPIFFS upload as separate
  steps (avoids PlatformIO only flashing the last `-t`).

## 0.7.5 — WebUI brand title and language bar

- Dynamic `/brand.js` from firmware (`CONFIG_DEVICE_MODEL` /
  `CONFIG_DEVICE_MODEL_DISP`) so the config page header and tab title match
  the product name (e.g. `DSPBOX Pro`) without waiting on `/api/system/info`.
- Language switch moved to a top-right bar outside the header so the centered
  title is no longer pushed left.
- Ship DSPBOX Pro logo and `MODE_*.png` source assets under `assets/`.

## 0.7.6 — WebUI tabs and shared theme

- Shared `/theme.css` (bg `#1a1a1a`, brand `#00CC6A`) for buttons, inputs,
  selects, cards, and tabs; SoftAP-safe (no CDN).
- Main config page uses four tabs: WiFi (status + provision + embedded
  speedtest), Bluetooth, General, System (info / OTA / logs link / restart).
- Tab hash (`#wifi` / `#bt` / `#general` / `#system`); `/speedtest` redirects
  to `/#wifi`. Logs and EQ pages restyled to the same theme.
- WiFi speedtest block is collapsed by default; tap the header to expand.
- Header subtitle shows firmware version (`vX.Y.Z` from CHANGELOG); `/brand.js`
  also exposes `FIRMWARE_VERSION`. PlatformIO pre-script refreshes the CMake
  cache when CHANGELOG changes so the version cannot stick on an old build.

## 0.7.7 — Volume ring ease-out animation

- OLED volume overlay animates toward the latest level with a cubic-bezier
  ease-out (`0, 0, 0.2, 1`) — no ease-in, iOS-style deceleration (~140 ms).
- New volume events retarget the in-flight animation from the current drawn
  position (no cancel / snap); ring and integer readout stay in sync.
- Ring advances at sub-percent arc resolution (~60 Hz); the center number still
  shows whole percents only.
- Page push between base / mode / volume uses the same ease-out curve (~280 ms):
  mode switches slide left (new from left, old to right); volume slides right
  (new from right, old to left). Dismiss reverses the push that opened the page
  (mode returns right, volume returns left).

## 0.7.8 — Mode-switch volume protection

- WebUI General → Volume: set a protection ceiling (1–100%, default 100 =
  unlimited). Persisted in NVS (`vol_protect`).
- On BP1048 input-mode changes (and when restoring / applying AirPlay volume
  after a mode switch), SoC volume above the ceiling is pulled down so a loud
  prior source cannot blast through.
