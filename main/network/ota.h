// SPDX-FileCopyrightText: 2026 airplay-esp32 contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "esp_err.h"
#include "esp_http_server.h"
#include <stddef.h>
#include <stdint.h>

/** Check the image target and product before any OTA erase or write. */
esp_err_t ota_validate_prefix(const uint8_t *image, size_t len);

/**
 * Perform OTA update from HTTP POST request containing raw firmware binary.
 * Does not restart - caller should send response then call esp_restart().
 *
 * @param req HTTP request with firmware in body
 * @return ESP_OK on success
 */
esp_err_t ota_start_from_http(httpd_req_t *req);
