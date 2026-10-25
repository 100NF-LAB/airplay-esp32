#pragma once

#include "cJSON.h"
#include "esp_http_server.h"

/* Append the same network_access object to system info and mutation replies. */
esp_err_t hostname_api_add_status(cJSON *parent);
esp_err_t hostname_api_post_handler(httpd_req_t *req);
