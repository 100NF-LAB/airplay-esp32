/* Execute the actual HTTP OTA implementation with recorded flash operations.
 * The stubs model the IDF image ABI and transport, not cryptographic
 * validation. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "ota_host/platform.h"
#include "../main/network/ota.c"

static uint8_t image_bytes[512], written[512];
static size_t available, consumed, written_size, max_chunk;
static int no_heap, recv_calls, inject_timeouts, begin_calls, write_calls;
static int end_calls, boot_calls, abort_calls, no_partition, write_fails;
static esp_app_desc_t running;
static esp_partition_t partition = {0x300000};

const esp_app_desc_t *esp_app_get_description(void) {
  return &running;
}
void *heap_caps_malloc(size_t size, int caps) {
  (void)caps;
  return no_heap ? NULL : malloc(size);
}
void heap_caps_free(void *ptr) {
  free(ptr);
}
int httpd_req_recv(httpd_req_t *req, char *buffer, size_t size) {
  (void)req;
  if (inject_timeouts && ++recv_calls % 3 == 0)
    return HTTPD_SOCK_ERR_TIMEOUT;
  if (consumed == available)
    return 0;
  if (size > max_chunk)
    size = max_chunk;
  if (size > available - consumed)
    size = available - consumed;
  memcpy(buffer, image_bytes + consumed, size);
  consumed += size;
  return (int)size;
}
const esp_partition_t *esp_ota_get_next_update_partition(const void *unused) {
  (void)unused;
  return no_partition ? NULL : &partition;
}
esp_err_t esp_ota_begin(const esp_partition_t *p, size_t size,
                        esp_ota_handle_t *handle) {
  assert(p == &partition && size == sizeof(image_bytes));
  ++begin_calls;
  *handle = 1;
  return ESP_OK;
}
esp_err_t esp_ota_write(esp_ota_handle_t handle, const void *data,
                        size_t size) {
  assert(handle == 1);
  ++write_calls;
  if (write_fails)
    return ESP_FAIL;
  assert(written_size + size <= sizeof(written));
  memcpy(written + written_size, data, size);
  written_size += size;
  return ESP_OK;
}
esp_err_t esp_ota_end(esp_ota_handle_t handle) {
  assert(handle == 1);
  ++end_calls;
  return ESP_OK;
}
esp_err_t esp_ota_abort(esp_ota_handle_t handle) {
  assert(handle == 1);
  ++abort_calls;
  return ESP_OK;
}
esp_err_t esp_ota_set_boot_partition(const esp_partition_t *p) {
  assert(p == &partition);
  ++boot_calls;
  return ESP_OK;
}
int mbedtls_sha256(const unsigned char *data, size_t size,
                   unsigned char *digest, int is224) {
  (void)data;
  (void)size;
  (void)is224;
  memset(digest, 0, 32);
  return 0;
}

static void reset_case(int streaming, const char *product) {
  memset(image_bytes, 0, sizeof(image_bytes));
  memset(written, 0, sizeof(written));
  memset(&running, 0, sizeof(running));
  strcpy(running.project_name, "anyplay-cube");
  esp_image_header_t header = {.magic = ESP_IMAGE_HEADER_MAGIC,
                               .segment_count = 1};
  esp_image_segment_header_t segment = {.data_len = 480};
  esp_app_desc_t app = {.magic_word = ESP_APP_DESC_MAGIC_WORD};
  strcpy(app.project_name, product);
  memcpy(image_bytes, &header, sizeof(header));
  memcpy(image_bytes + sizeof(header), &segment, sizeof(segment));
  memcpy(image_bytes + sizeof(header) + sizeof(segment), &app, sizeof(app));
  available = sizeof(image_bytes);
  consumed = written_size = 0;
  max_chunk = 7;
  no_heap = streaming;
  recv_calls = begin_calls = write_calls = end_calls = boot_calls =
      abort_calls = 0;
  no_partition = write_fails = 0;
  inject_timeouts = 1;
}
static void rejected(httpd_req_t *req) {
  assert(ota_start_from_http(req) != ESP_OK);
  assert(begin_calls == 0 && write_calls == 0 && boot_calls == 0);
}
int main(void) {
  assert(sizeof(esp_image_header_t) == 24);
  assert(sizeof(esp_app_desc_t) == 256);
  assert(offsetof(esp_app_desc_t, project_name) == 48);
  for (int stream = 0; stream <= 1; ++stream) {
    httpd_req_t req = {.content_len = sizeof(image_bytes)};
    reset_case(stream, "anyplay-cube");
    max_chunk = 1; /* App descriptor split over hundreds of receives. */
    assert(ota_start_from_http(&req) == ESP_OK);
    assert(begin_calls == 1 && end_calls == 1 && boot_calls == 1);
    assert(written_size == sizeof(image_bytes));
    assert(memcmp(written, image_bytes, sizeof(image_bytes)) == 0);

    reset_case(stream, "dspbox-pro");
    rejected(&req);
    reset_case(stream, "airplay2-receiver");
    rejected(&req);
    reset_case(stream, "anyplay"); /* Old identity is not a Cube image. */
    rejected(&req);
    reset_case(stream, "anyplay-other"); /* Future models remain isolated. */
    rejected(&req);
    reset_case(stream, "dspbox-pro");
    strcpy(running.project_name, "dspbox-pro");
    assert(ota_start_from_http(&req) == ESP_OK);
    reset_case(stream, "anyplay-cube");
    strcpy(running.project_name, "dspbox-pro");
    rejected(&req);

    reset_case(stream, "anyplay-cube");
    image_bytes[0] = 0;
    rejected(&req);
    reset_case(stream, "anyplay-cube");
    image_bytes[1] = 0;
    rejected(&req);
    reset_case(stream, "anyplay-cube");
    image_bytes[28] = image_bytes[29] = image_bytes[30] = image_bytes[31] = 0;
    rejected(&req);
    reset_case(stream, "anyplay-cube");
    image_bytes[32] = 0;
    rejected(&req);
    reset_case(stream, "anyplay-cube");
    memset(image_bytes + 80, 'a', 32); /* Unterminated name. */
    rejected(&req);
    reset_case(stream, "anyplay-cube");
    available = 120; /* Disconnected before full descriptor. */
    rejected(&req);
    reset_case(stream, "anyplay-cube");
    req.content_len = OTA_PREFIX_SIZE - 1;
    rejected(&req);
    req.content_len = sizeof(image_bytes);
    reset_case(stream, "anyplay-cube");
    no_partition = 1;
    rejected(&req);
    reset_case(stream, "anyplay-cube");
    write_fails = 1;
    assert(ota_start_from_http(&req) != ESP_OK);
    assert(begin_calls == 1 && abort_calls == 1 && boot_calls == 0);
  }
  httpd_req_t req = {.content_len = sizeof(image_bytes)};
  reset_case(0, "anyplay-cube");
  image_bytes[23] = 1;
  image_bytes[511] = 1; /* Stub digest is zero: corrupt trailer is rejected. */
  rejected(&req);
  puts("OTA product identity and pre-write rejection tests passed");
  return 0;
}
