#pragma once
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>

typedef int esp_err_t;
#define ESP_OK                  0
#define ESP_FAIL                -1
#define ESP_ERR_NO_MEM          0x101
#define ESP_ERR_INVALID_ARG     0x102
#define ESP_ERR_INVALID_STATE   0x103
#define ESP_ERR_INVALID_SIZE    0x104
#define ESP_ERR_NOT_FOUND       0x105
#define ESP_ERR_INVALID_CRC     0x109
#define ESP_IMAGE_HEADER_MAGIC  0xe9
#define ESP_IMAGE_MAX_SEGMENTS  16
#define ESP_APP_DESC_MAGIC_WORD 0xabcd5432
#define MALLOC_CAP_SPIRAM       1
#define HTTPD_SOCK_ERR_TIMEOUT  -3
#define ESP_LOGE(...)           ((void)0)
#define ESP_LOGI(...)           ((void)0)
#define ESP_LOGW(...)           ((void)0)
typedef struct {
  uint8_t magic, segment_count, spi_and_entry[10];
  uint16_t chip_id;
  uint8_t revision_and_reserved[9], hash_appended;
} esp_image_header_t;
#define ESP_CHIP_ID_ESP32S3 0x0009
#define ESP_CHIP_ID_ESP32C5 0x0017
extern uint16_t test_chip_id;
#define CONFIG_IDF_FIRMWARE_CHIP_ID test_chip_id
#define CONFIG_IDF_TARGET \
  (test_chip_id == ESP_CHIP_ID_ESP32C5 ? "esp32c5" : "esp32s3")
typedef struct {
  uint32_t load_addr, data_len;
} esp_image_segment_header_t;
typedef struct {
  uint32_t magic_word, reserved[3];
  char version[32], project_name[32];
  uint8_t tail[176];
} esp_app_desc_t;
typedef struct {
  size_t content_len;
} httpd_req_t;
typedef struct {
  size_t size;
} esp_partition_t;
typedef int esp_ota_handle_t;
const esp_app_desc_t *esp_app_get_description(void);
void *heap_caps_malloc(size_t size, int caps);
void heap_caps_free(void *ptr);
int httpd_req_recv(httpd_req_t *req, char *buffer, size_t size);
const esp_partition_t *esp_ota_get_next_update_partition(const void *unused);
esp_err_t esp_ota_begin(const esp_partition_t *, size_t, esp_ota_handle_t *);
esp_err_t esp_ota_write(esp_ota_handle_t, const void *, size_t);
esp_err_t esp_ota_end(esp_ota_handle_t);
esp_err_t esp_ota_abort(esp_ota_handle_t);
esp_err_t esp_ota_set_boot_partition(const esp_partition_t *);
int mbedtls_sha256(const unsigned char *, size_t, unsigned char *, int);
