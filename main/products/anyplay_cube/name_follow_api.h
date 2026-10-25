#pragma once
#include "cJSON.h"
#include "esp_http_server.h"

esp_err_t name_follow_api_get_handler(httpd_req_t *req);
esp_err_t name_follow_api_post_handler(httpd_req_t *req);
/* Optional live state for /api/system/info; returns NULL on storage error. */
cJSON *name_follow_api_status(void);
