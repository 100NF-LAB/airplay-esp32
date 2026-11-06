#pragma once
#include "esp_err.h"
typedef struct { const char *key; const char *value; } mdns_txt_item_t;
esp_err_t mdns_init(void);
void mdns_free(void);
esp_err_t mdns_hostname_set(const char *hostname);
esp_err_t mdns_service_add(const char *name, const char *service,
                            const char *proto, uint16_t port,
                            mdns_txt_item_t *txt, size_t count);
esp_err_t mdns_service_instance_name_set(const char *service, const char *proto,
                                         const char *name);
esp_err_t mdns_service_txt_item_set(const char *service, const char *proto,
                                    const char *key, const char *value);
