// SPDX-FileCopyrightText: 2026 airplay-esp32 contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "esp_err.h"
#include <stdint.h>

/** Initialise the common mDNS host and HTTP service independently of audio. */
esp_err_t mdns_network_init(uint16_t http_port);

/**
 * Advertise AirPlay services after HAP/audio initialization.
 * The common mDNS host must already have been started by mdns_network_init.
 *
 * This publishes:
 * - _airplay._tcp service (AirPlay 2)
 * - _raop._tcp service (Remote Audio Output Protocol)
 *
 * With all required TXT records for iOS to recognize the device
 */
void mdns_airplay_init(void);

/** Update service display names only. Does not change the network hostname,
 * remove services, or interrupt active playback. May be retried before ready.
 */
esp_err_t mdns_airplay_update_name(const char *device_name);

/** Publish the current runtime appearance without changing hostname or audio.
 * HTTP retains the base name; only AirPlay/RAOP use the decorated name.
 */
esp_err_t mdns_airplay_update_identity(const char *base_name,
                                       const char *airplay_name,
                                       const char *model);
