#pragma once
#include "esp_http_server.h"
#include "cJSON.h"

esp_err_t software_eq_api_get_handler(httpd_req_t *req);
esp_err_t software_eq_api_post_handler(httpd_req_t *req);
cJSON *software_eq_api_status(void);
