#pragma once
#include "cJSON.h"
#include "esp_err.h"
#include "sdkconfig.h"
#include <stddef.h>
#include <stdint.h>

#if defined(CONFIG_IDF_TARGET_ESP32C5)
#define CONNECT_CONTROLLER_ROLE "c5"
#elif defined(CONFIG_IDF_TARGET_ESP32S3)
#define CONNECT_CONTROLLER_ROLE "s3"
#else
#error "Unsupported Connect controller"
#endif

/* Identity lives outside resettable settings; never expose private members. */
esp_err_t connect_identity_init(void);
const char *connect_identity(const char *key);
const char *connect_json_string(const cJSON *object, const char *key);
int64_t connect_json_int(const cJSON *object, const char *key);
char *connect_base64(const void *bytes, size_t size);
uint8_t *connect_unbase64(const char *text, size_t *size);
cJSON *connect_sign_payload(const char *encoded);
cJSON *connect_sign(const cJSON *payload);
cJSON *connect_verify_token(const char *token, const char *public_key);
char *connect_sign_token(const cJSON *payload);
esp_err_t connect_unwrap(const char *encoded, uint8_t key[32]);
int connect_random(void *unused, unsigned char *bytes, size_t size);
