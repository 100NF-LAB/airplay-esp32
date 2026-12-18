#pragma once
#include "esp_err.h"
#include <stddef.h>
typedef int (*connect_ota_reader_t)(void *context, void *buffer, size_t size);
/* Installs an NFOTA1 container. Only the inactive application is modified. */
esp_err_t connect_ota_install(connect_ota_reader_t read, void *context,
                              size_t container_size);
