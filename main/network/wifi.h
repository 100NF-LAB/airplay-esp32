// SPDX-FileCopyrightText: 2026 airplay-esp32 contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "esp_err.h"
#include "esp_wifi_types.h"
#include <stdbool.h>

/**
 * Initialize WiFi in both AP and STA modes
 * @param ap_ssid AP SSID (if NULL, uses default)
 * @param ap_password AP password (if NULL, uses default or open)
 */
void wifi_init_apsta(const char *ap_ssid, const char *ap_password);

/**
 * Block until WiFi is connected and has an IP address
 * @param timeout_ms Timeout in milliseconds (0 = wait forever)
 * @return true if connected, false if timeout
 */
bool wifi_wait_connected(uint32_t timeout_ms);

/**
 * Get the device MAC address as a string (XX:XX:XX:XX:XX:XX)
 */
void wifi_get_mac_str(char *mac_str, size_t len);

/**
 * Check if WiFi STA is connected
 */
bool wifi_is_connected(void);
/* Setup AP is the current user-facing mode, including retry-backoff fallback.
 */
bool wifi_is_setup_mode(void);

/**
 * Get current IP address as string
 * @param ip_str Output buffer
 * @param len Buffer size
 * @return ESP_OK on success
 */
esp_err_t wifi_get_ip_str(char *ip_str, size_t len);

/**
 * Scan for available WiFi networks (non-blocking / poll).
 *
 * SoftAP clients drop during an all-channel scan, so this must not block the
 * HTTP worker waiting for RF to finish. Call repeatedly:
 *   - with refresh=true (or no cached results) starts a scan → *scanning=true
 *   - while RF scan runs → *scanning=true, *ap_list=NULL
 *   - when done → *scanning=false and *ap_list is a malloc'd copy of the
 *     cached list (caller frees; may be NULL with *ap_count==0)
 *
 * Results stay cached until the next refresh so SoftAP clients can reconnect
 * and fetch them without kicking off another scan.
 *
 * @return ESP_OK, or an error if starting the scan failed
 */
esp_err_t wifi_scan_poll(bool refresh, bool *scanning,
                         wifi_ap_record_t **ap_list, uint16_t *ap_count);

/**
 * Get SoftAP IPv4 address as string (normally 192.168.4.1).
 */
esp_err_t wifi_get_ap_ip_str(char *ip_str, size_t len);

/**
 * Disconnect and stop WiFi
 */
void wifi_stop(void);

/**
 * Apply this boot's independent hostname to the STA interface.
 * Pending hostname edits only take effect after a device restart.
 */
void wifi_set_hostname(void);
