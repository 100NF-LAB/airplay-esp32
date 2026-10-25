#pragma once
#include "esp_err.h"
#include <stddef.h>
#include <sys/types.h>

typedef struct {
  size_t content_len;
} httpd_req_t;
#define HTTPD_SOCK_ERR_TIMEOUT (-3)
#define HTTPD_RESP_USE_STRLEN  (-1)
int httpd_req_recv(httpd_req_t *req, char *buffer, size_t length);
esp_err_t httpd_resp_set_status(httpd_req_t *req, const char *status);
esp_err_t httpd_resp_set_type(httpd_req_t *req, const char *type);
esp_err_t httpd_resp_set_hdr(httpd_req_t *req, const char *key,
                             const char *value);
esp_err_t httpd_resp_send(httpd_req_t *req, const char *body, ssize_t length);
esp_err_t httpd_resp_send_500(httpd_req_t *req);
const char *esp_err_to_name(esp_err_t err);
