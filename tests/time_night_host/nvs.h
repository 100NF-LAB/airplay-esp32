#pragma once
#include "esp_err.h"
esp_err_t nvs_get_blob(nvs_handle_t h, const char *key, void *out,
                       size_t *size);
esp_err_t nvs_set_blob(nvs_handle_t h, const char *key, const void *data,
                       size_t size);
