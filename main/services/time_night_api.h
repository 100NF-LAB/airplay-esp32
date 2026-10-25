#pragma once
#include "esp_http_server.h"
esp_err_t time_api_get_handler(httpd_req_t *req);
esp_err_t time_api_post_handler(httpd_req_t *req);
esp_err_t time_api_sync_handler(httpd_req_t *req);
esp_err_t time_api_zones_handler(httpd_req_t *req);
esp_err_t night_api_get_handler(httpd_req_t *req);
esp_err_t night_api_post_handler(httpd_req_t *req);
