#pragma once
#include "button_gesture.h"
#include "esp_err.h"
#include "esp_http_server.h"

esp_err_t cube_button_config_init(void);
esp_err_t cube_button_config_get(cube_button_mapping_t *mapping);
esp_err_t cube_button_config_set(const cube_button_mapping_t *mapping);
cube_button_mapping_t cube_button_config_snapshot(void);
const char *cube_button_action_name(unsigned action);
int cube_button_action_parse(const char *name);
esp_err_t cube_button_init(void);
esp_err_t cube_button_dispatch(unsigned action, uint32_t *operation);
esp_err_t cube_button_get_handler(httpd_req_t *req);
esp_err_t cube_button_post_handler(httpd_req_t *req);
