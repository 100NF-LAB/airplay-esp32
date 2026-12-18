#include "connect_ota.h"
#include "connect_crypto.h"
#include "esp_app_desc.h"
#include "esp_app_format.h"
#include "esp_ota_ops.h"
#include "mbedtls/gcm.h"
#include "mbedtls/sha256.h"
#include "mbedtls/platform_util.h"
#include "sdkconfig.h"
#include <stdlib.h>
#include <string.h>

static bool take(connect_ota_reader_t read, void *ctx, void *buffer, size_t n) {
  uint8_t *p = buffer;
  while (n) {
    int got = read(ctx, p, n);
    if (got <= 0 || (size_t)got > n) return false;
    n -= got; p += got;
  }
  return true;
}
esp_err_t connect_ota_install(connect_ota_reader_t read, void *ctx, size_t size) {
  uint8_t prefix[12], key[32] = {0}, expected_tag[16], tag[16], digest[32];
  if (size < 28 || !take(read, ctx, prefix, 12) ||
      memcmp(prefix, "NFOTA1\r\n", 8)) return ESP_ERR_INVALID_ARG;
  uint32_t hn = (uint32_t)prefix[8] | ((uint32_t)prefix[9] << 8) |
                ((uint32_t)prefix[10] << 16) | ((uint32_t)prefix[11] << 24);
  if (!hn || hn > 16384 || size <= 12 + hn + 16) return ESP_ERR_INVALID_SIZE;
  char *header = calloc(1, hn + 1);
  cJSON *j = NULL;
  uint8_t *iv = NULL;
  esp_ota_handle_t handle = 0;
  bool begun = false;
  esp_err_t result = ESP_ERR_INVALID_ARG;
  mbedtls_gcm_context gcm;
  mbedtls_sha256_context sha;
  mbedtls_gcm_init(&gcm); mbedtls_sha256_init(&sha);
  if (!header || !take(read, ctx, header, hn)) goto done;
  j = cJSON_ParseWithLength(header, hn);
  size_t plain_size = size - 12 - hn - 16, ivn = 0;
  const esp_partition_t *slot = esp_ota_get_next_update_partition(NULL);
  if (!j || connect_json_int(j, "schema") != 1 || !slot ||
      connect_json_int(j, "plaintext_size") != plain_size ||
      plain_size > slot->size ||
      strcmp(connect_json_string(j, "product_id"), "anyplay-cube") ||
      strcmp(connect_json_string(j, "chip"), "esp32s3")) goto done;
#ifdef CONFIG_ANYPLAY_PRODUCTION
  if (strcmp(connect_json_string(j, "security_profile"), "production")) goto done;
#endif
  const cJSON *recipient = NULL, *entry;
  cJSON_ArrayForEach(entry, cJSON_GetObjectItemCaseSensitive(j, "wrapped_keys")) {
    if (!strcmp(connect_json_string(entry, "device_id"),
                connect_identity("device_id"))) { recipient = entry; break; }
  }
  if (!recipient || connect_unwrap(connect_json_string(recipient, "wrapped_key"),
                                   key) != ESP_OK) goto done;
  iv = connect_unbase64(connect_json_string(j, "nonce"), &ivn);
  if (!iv || ivn != 12 || mbedtls_gcm_setkey(&gcm, MBEDTLS_CIPHER_ID_AES, key, 256) ||
      mbedtls_gcm_starts(&gcm, MBEDTLS_GCM_DECRYPT, iv, ivn) ||
      mbedtls_gcm_update_ad(&gcm, prefix, 12) ||
      mbedtls_gcm_update_ad(&gcm, (uint8_t *)header, hn) ||
      mbedtls_sha256_starts(&sha, 0)) goto done;
  uint8_t input[1024], output[1040];
  size_t remaining = plain_size;
  while (remaining) {
    size_t n = remaining > sizeof(input) ? sizeof(input) : remaining, out = 0;
    if (!take(read, ctx, input, n) ||
        mbedtls_gcm_update(&gcm, input, n, output, sizeof(output), &out)) goto done;
    if (!begun) {
      const size_t app_offset = sizeof(esp_image_header_t) +
                                sizeof(esp_image_segment_header_t);
      if (out < app_offset + sizeof(esp_app_desc_t)) goto done;
      esp_image_header_t image;
      esp_app_desc_t app;
      memcpy(&image, output, sizeof(image));
      memcpy(&app, output + app_offset, sizeof(app));
      if (image.magic != ESP_IMAGE_HEADER_MAGIC || image.chip_id != 9 ||
          app.magic_word != ESP_APP_DESC_MAGIC_WORD ||
          !memchr(app.project_name, 0, sizeof(app.project_name)) ||
          strcmp(app.project_name, "anyplay-cube")) goto done;
      result = esp_ota_begin(slot, plain_size, &handle);
      if (result != ESP_OK) goto done;
      begun = true;
    }
    if (mbedtls_sha256_update(&sha, output, out) ||
        esp_ota_write(handle, output, out) != ESP_OK) goto done;
    remaining -= n;
  }
  size_t out = 0;
  if (!take(read, ctx, expected_tag, 16) ||
      mbedtls_gcm_finish(&gcm, output, sizeof(output), &out, tag, 16) ||
      memcmp(tag, expected_tag, 16) ||
      (out && (mbedtls_sha256_update(&sha, output, out) ||
               esp_ota_write(handle, output, out) != ESP_OK)) ||
      mbedtls_sha256_finish(&sha, digest)) goto done;
  char hex[65];
  static const char digits[] = "0123456789abcdef";
  for (unsigned i = 0; i < 32; ++i) {
    hex[2 * i] = digits[digest[i] >> 4];
    hex[2 * i + 1] = digits[digest[i] & 15];
  }
  hex[64] = 0;
  if (strcmp(hex, connect_json_string(j, "plaintext_sha256"))) goto done;
  result = esp_ota_end(handle);
  begun = false;
  if (result == ESP_OK) result = esp_ota_set_boot_partition(slot);
done:
  if (begun) esp_ota_abort(handle);
  mbedtls_gcm_free(&gcm); mbedtls_sha256_free(&sha);
  mbedtls_platform_zeroize(key, sizeof(key));
  free(iv); free(header); cJSON_Delete(j);
  /* No error path may report a successful begin() as installation success. */
  return begun && result == ESP_OK ? ESP_ERR_INVALID_CRC : result;
}
