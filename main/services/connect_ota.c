#include "connect_ota.h"
#include "connect_crypto.h"
#include "ota.h"
#include "esp_ota_ops.h"
#include "psa/crypto.h"
#include "mbedtls/platform_util.h"
#include "sdkconfig.h"
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

static bool take(connect_ota_reader_t read, void *ctx, void *buffer, size_t n) {
  uint8_t *p = buffer;
  while (n) {
    int got = read(ctx, p, n);
    if (got <= 0 || (size_t)got > n)
      return false;
    n -= got;
    p += got;
  }
  return true;
}
esp_err_t connect_ota_install(connect_ota_reader_t read, void *ctx,
                              size_t size) {
  uint8_t prefix[12], key[32] = {0}, expected_tag[16], digest[32];
  size_t digest_size = 0;
  if (size < 28 || !take(read, ctx, prefix, 12) ||
      memcmp(prefix, "NFOTA1\r\n", 8))
    return ESP_ERR_INVALID_ARG;
  uint32_t hn = (uint32_t)prefix[8] | ((uint32_t)prefix[9] << 8) |
                ((uint32_t)prefix[10] << 16) | ((uint32_t)prefix[11] << 24);
  if (!hn || hn > 16384 || size <= 12 + hn + 16)
    return ESP_ERR_INVALID_SIZE;
  char *header = calloc(1, hn + 1);
  cJSON *j = NULL;
  uint8_t *iv = NULL;
  esp_ota_handle_t handle = 0;
  bool begun = false;
  esp_err_t result = ESP_ERR_INVALID_ARG;
  psa_aead_operation_t gcm = PSA_AEAD_OPERATION_INIT;
  psa_hash_operation_t sha = PSA_HASH_OPERATION_INIT;
  psa_key_attributes_t attrs = PSA_KEY_ATTRIBUTES_INIT;
  mbedtls_svc_key_id_t content_key = MBEDTLS_SVC_KEY_ID_INIT;
  if (!header || !take(read, ctx, header, hn))
    goto done;
  j = cJSON_ParseWithLength(header, hn);
  size_t plain_size = size - 12 - hn - 16, ivn = 0;
  const esp_partition_t *slot = esp_ota_get_next_update_partition(NULL);
  if (!j || connect_json_int(j, "schema") != 1 || !slot ||
      connect_json_int(j, "plaintext_size") != plain_size ||
      plain_size > slot->size ||
      strcmp(connect_json_string(j, "product_id"), "anyplay-cube") ||
      strcmp(connect_json_string(j, "chip"), CONFIG_IDF_TARGET))
    goto done;
#ifdef CONFIG_ANYPLAY_PRODUCTION
  if (strcmp(connect_json_string(j, "security_profile"), "production"))
    goto done;
#endif
  const cJSON *recipient = NULL, *entry;
  cJSON_ArrayForEach(entry,
                     cJSON_GetObjectItemCaseSensitive(j, "wrapped_keys")) {
    if (!strcmp(connect_json_string(entry, "device_id"),
                connect_identity("device_id"))) {
      recipient = entry;
      break;
    }
  }
  if (!recipient ||
      connect_unwrap(connect_json_string(recipient, "wrapped_key"), key) !=
          ESP_OK)
    goto done;
  iv = connect_unbase64(connect_json_string(j, "nonce"), &ivn);
  psa_set_key_type(&attrs, PSA_KEY_TYPE_AES);
  psa_set_key_usage_flags(&attrs, PSA_KEY_USAGE_DECRYPT);
  psa_set_key_algorithm(&attrs, PSA_ALG_GCM);
  if (!iv || ivn != 12 || psa_crypto_init() != PSA_SUCCESS ||
      psa_import_key(&attrs, key, sizeof(key), &content_key) != PSA_SUCCESS ||
      psa_aead_decrypt_setup(&gcm, content_key, PSA_ALG_GCM) != PSA_SUCCESS ||
      psa_aead_set_lengths(&gcm, sizeof(prefix) + hn, plain_size) !=
          PSA_SUCCESS ||
      psa_aead_set_nonce(&gcm, iv, ivn) != PSA_SUCCESS ||
      psa_aead_update_ad(&gcm, prefix, sizeof(prefix)) != PSA_SUCCESS ||
      psa_aead_update_ad(&gcm, (uint8_t *)header, hn) != PSA_SUCCESS ||
      psa_hash_setup(&sha, PSA_ALG_SHA_256) != PSA_SUCCESS)
    goto done;
  uint8_t input[1024], output[1040];
  size_t remaining = plain_size;
  while (remaining) {
    size_t n = remaining > sizeof(input) ? sizeof(input) : remaining, out = 0;
    if (!take(read, ctx, input, n) ||
        psa_aead_update(&gcm, input, n, output, sizeof(output), &out) !=
            PSA_SUCCESS)
      goto done;
    if (!begun) {
      // Validate the decrypted image independently of the NFOTA1 envelope.
      result = ota_validate_prefix(output, out);
      if (result != ESP_OK)
        goto done;
      result = esp_ota_begin(slot, plain_size, &handle);
      if (result != ESP_OK)
        goto done;
      begun = true;
    }
    if (psa_hash_update(&sha, output, out) != PSA_SUCCESS ||
        esp_ota_write(handle, output, out) != ESP_OK)
      goto done;
    remaining -= n;
  }
  size_t out = 0;
  if (!take(read, ctx, expected_tag, 16) ||
      psa_aead_verify(&gcm, output, sizeof(output), &out, expected_tag,
                      sizeof(expected_tag)) != PSA_SUCCESS ||
      (out && (psa_hash_update(&sha, output, out) != PSA_SUCCESS ||
               esp_ota_write(handle, output, out) != ESP_OK)) ||
      psa_hash_finish(&sha, digest, sizeof(digest), &digest_size) !=
          PSA_SUCCESS ||
      digest_size != sizeof(digest))
    goto done;
  char hex[65];
  static const char digits[] = "0123456789abcdef";
  for (unsigned i = 0; i < 32; ++i) {
    hex[2 * i] = digits[digest[i] >> 4];
    hex[2 * i + 1] = digits[digest[i] & 15];
  }
  hex[64] = 0;
  if (strcmp(hex, connect_json_string(j, "plaintext_sha256")))
    goto done;
  result = esp_ota_end(handle);
  begun = false;
  if (result == ESP_OK)
    result = esp_ota_set_boot_partition(slot);
done:
  if (begun)
    esp_ota_abort(handle);
  psa_aead_abort(&gcm);
  psa_hash_abort(&sha);
  psa_destroy_key(content_key);
  psa_reset_key_attributes(&attrs);
  mbedtls_platform_zeroize(key, sizeof(key));
  free(iv);
  free(header);
  cJSON_Delete(j);
  /* No error path may report a successful begin() as installation success. */
  return begun && result == ESP_OK ? ESP_ERR_INVALID_CRC : result;
}
