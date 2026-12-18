#pragma once
#include "esp_err.h"
#include "esp_http_server.h"
#include <stdbool.h>
esp_err_t connect_service_init(void);
esp_err_t connect_service_start(void);
bool connect_service_authorized(void);
bool connect_service_restricted(void);
esp_err_t connect_service_register(httpd_handle_t server);
