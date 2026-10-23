#pragma once

#include "esp_err.h"
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * External Bluetooth SoC (BP1048-class) UART control.
 *
 * Treats the BP1048 as the system "DAC" while AirPlay is active:
 *   - On AirPlay connect/play: if the SoC is not already in S/PDIF input mode,
 *     remember its current mode, switch it to S/PDIF (optical 13 / coaxial 14,
 *     auto-detected) and push the current AirPlay volume to it.
 *   - On every AirPlay volume change: adjust the SoC's volume over UART. The
 *     local S/PDIF bitstream stays at full scale — see
 *     CONFIG_DAC_CONTROLS_VOLUME, which makes the software attenuation in the
 *     S/PDIF output a no-op.
 *   - If the SoC is manually switched away from S/PDIF (e.g. to Bluetooth)
 *     while AirPlay is active: pause AirPlay, show the local mode UI, and
 *     let BT/USB media drive the OLED. AirPlay PLAYING switches back to
 *     S/PDIF and continues.
 *   - On AirPlay disconnect: restore the SoC's saved mode (and volume) after an
 *     idle delay, so a quick reconnect does not flap the mode.
 *
 * Protocol: bp1048/uart_protocol.md — 115200 8N1, frame
 *   0xA5 0x5A <control> <length> <data...> 0x16.
 *
 * All operations log on the default serial console (UART0) via ESP_LOGx.
 */
esp_err_t bt_soc_uart_init(void);

/**
 * Enable/disable experimental Bluetooth OLED media info (title/artist/album).
 * When disabled (default), BT stays on the standby "蓝牙模式" screen and the
 * SoC is not polled for 0xEB media text.
 */
void bt_soc_set_bt_media_display(bool enabled);

/** Current Bluetooth OLED media-info preference (false = off / default). */
bool bt_soc_get_bt_media_display(void);

#ifdef __cplusplus
}
#endif
