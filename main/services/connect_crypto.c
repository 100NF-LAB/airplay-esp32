#include "connect_crypto.h"
#include "esp_mac.h"
#include "esp_partition.h"
#include "esp_random.h"
#include "mbedtls/base64.h"
#include "mbedtls/pk.h"
#include "mbedtls/rsa.h"
#include "mbedtls/sha256.h"
#include "mbedtls/platform_util.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static cJSON *identity;
const char *connect_json_string(const cJSON *j, const char *key) {
  const cJSON *v = cJSON_GetObjectItemCaseSensitive(j, key);
  return cJSON_IsString(v) ? v->valuestring : "";
}
int64_t connect_json_int(const cJSON *j, const char *key) {
  const cJSON *v = cJSON_GetObjectItemCaseSensitive(j, key);
  return cJSON_IsNumber(v) ? (int64_t)v->valuedouble : 0;
}
const char *connect_identity(const char *key) {
  return connect_json_string(identity, key);
}
int connect_random(void *unused, unsigned char *bytes, size_t size) {
  (void)unused;
  esp_fill_random(bytes, size);
  return 0;
}
esp_err_t connect_identity_init(void) {
  if (identity) return ESP_OK;
  const esp_partition_t *p = esp_partition_find_first(ESP_PARTITION_TYPE_DATA,
                                                    ESP_PARTITION_SUBTYPE_ANY,
                                                    "factory_id");
  uint8_t prefix[12];
  if (!p || esp_partition_read(p, 0, prefix, sizeof(prefix)) != ESP_OK ||
      memcmp(prefix, "NFID1\r\n\0", 8)) return ESP_ERR_NOT_FOUND;
  uint32_t n = (uint32_t)prefix[8] | ((uint32_t)prefix[9] << 8) |
               ((uint32_t)prefix[10] << 16) | ((uint32_t)prefix[11] << 24);
  if (!n || n > 16372 || n + 12 > p->size) return ESP_ERR_INVALID_SIZE;
  char *raw = calloc(1, n + 1);
  if (!raw) return ESP_ERR_NO_MEM;
  esp_err_t err = esp_partition_read(p, 12, raw, n);
  cJSON *j = err == ESP_OK ? cJSON_ParseWithLength(raw, n) : NULL;
  mbedtls_platform_zeroize(raw, n);
  free(raw);
  if (!j) return ESP_ERR_INVALID_ARG;
  uint8_t mac[6];
  char actual[18];
  esp_read_mac(mac, ESP_MAC_WIFI_STA);
  snprintf(actual, sizeof(actual), "%02x:%02x:%02x:%02x:%02x:%02x",
           mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
  if (strcmp(connect_json_string(j, "role"), "s3") ||
      strcmp(connect_json_string(j, "mac"), actual) ||
      !*connect_json_string(j, "device_id") ||
      !*connect_json_string(j, "auth_key") ||
      !*connect_json_string(j, "cloud_public_key")) {
    cJSON_Delete(j);
    return ESP_ERR_INVALID_STATE;
  }
  identity = j;
  return ESP_OK;
}
char *connect_base64(const void *bytes, size_t size) {
  size_t n = 4 * ((size + 2) / 3) + 1, written = 0;
  char *out = malloc(n);
  if (!out || mbedtls_base64_encode((unsigned char *)out, n, &written, bytes,
                                   size)) { free(out); return NULL; }
  for (size_t i = 0; i < written; ++i) {
    if (out[i] == '+') out[i] = '-';
    else if (out[i] == '/') out[i] = '_';
    else if (out[i] == '=') { written = i; break; }
  }
  out[written] = 0;
  return out;
}
uint8_t *connect_unbase64(const char *input, size_t *size) {
  size_t n = input ? strlen(input) : 0;
  if (!n || n > 32768 || n % 4 == 1) return NULL;
  size_t padded = (n + 3) & ~(size_t)3;
  char *copy = malloc(padded + 1);
  uint8_t *out = calloc(1, padded + 1);
  if (!copy || !out) { free(copy); free(out); return NULL; }
  memcpy(copy, input, n);
  for (size_t i = 0; i < n; ++i) {
    if (copy[i] == '-') copy[i] = '+';
    else if (copy[i] == '_') copy[i] = '/';
  }
  memset(copy + n, '=', padded - n);
  copy[padded] = 0;
  int err = mbedtls_base64_decode(out, padded, size,
                                 (unsigned char *)copy, padded);
  free(copy);
  if (err) { free(out); return NULL; }
  return out;
}
cJSON *connect_sign_payload(const char *encoded) {
  size_t n = 0, signature_size = 0;
  uint8_t *raw = connect_unbase64(encoded, &n), hash[32], signature[128];
  if (!raw) return NULL;
  mbedtls_sha256(raw, n, hash, 0);
  free(raw);
  mbedtls_pk_context pk;
  mbedtls_pk_init(&pk);
  const char *pem = connect_identity("auth_key");
  int err = mbedtls_pk_parse_key(&pk, (const uint8_t *)pem, strlen(pem) + 1,
                                 NULL, 0, connect_random, NULL);
  if (!err) err = mbedtls_pk_sign(&pk, MBEDTLS_MD_SHA256, hash, 32, signature,
                                  sizeof(signature), &signature_size,
                                  connect_random, NULL);
  mbedtls_pk_free(&pk);
  if (err) return NULL;
  char *sig = connect_base64(signature, signature_size);
  cJSON *j = sig ? cJSON_CreateObject() : NULL;
  if (j) {
    cJSON_AddStringToObject(j, "device_id", connect_identity("device_id"));
    cJSON_AddStringToObject(j, "payload", encoded);
    cJSON_AddStringToObject(j, "signature", sig);
  }
  free(sig);
  return j;
}
cJSON *connect_sign(const cJSON *payload) {
  char *json = cJSON_PrintUnformatted(payload);
  char *encoded = json ? connect_base64(json, strlen(json)) : NULL;
  cJSON *out = encoded ? connect_sign_payload(encoded) : NULL;
  free(encoded); free(json);
  return out;
}
char *connect_sign_token(const cJSON *payload) {
  cJSON *j = connect_sign(payload);
  if (!j) return NULL;
  const char *p = connect_json_string(j, "payload");
  const char *s = connect_json_string(j, "signature");
  char *token = malloc(strlen(p) + strlen(s) + 2);
  if (token) sprintf(token, "%s.%s", p, s);
  cJSON_Delete(j);
  return token;
}
cJSON *connect_verify_token(const char *token, const char *pem) {
  if (!token || strlen(token) > 24000 || !pem || !*pem) return NULL;
  const char *dot = strchr(token, '.');
  if (!dot || strchr(dot + 1, '.')) return NULL;
  char *part = strndup(token, dot - token);
  size_t n = 0, sn = 0;
  uint8_t *raw = part ? connect_unbase64(part, &n) : NULL;
  uint8_t *sig = connect_unbase64(dot + 1, &sn);
  free(part);
  if (!raw || !sig) { free(raw); free(sig); return NULL; }
  uint8_t hash[32];
  mbedtls_sha256(raw, n, hash, 0);
  mbedtls_pk_context pk;
  mbedtls_pk_init(&pk);
  int err = mbedtls_pk_parse_public_key(&pk, (const uint8_t *)pem,
                                        strlen(pem) + 1);
  if (!err) err = mbedtls_pk_verify(&pk, MBEDTLS_MD_SHA256, hash, 32, sig, sn);
  mbedtls_pk_free(&pk);
  cJSON *j = !err ? cJSON_ParseWithLength((char *)raw, n) : NULL;
  free(raw); free(sig);
  return j;
}
esp_err_t connect_unwrap(const char *encoded, uint8_t key[32]) {
  size_t n = 0, written = 0;
  uint8_t *wrapped = connect_unbase64(encoded, &n);
  if (!wrapped || n != 384) { free(wrapped); return ESP_ERR_INVALID_SIZE; }
  mbedtls_pk_context pk;
  mbedtls_pk_init(&pk);
  const char *pem = connect_identity("decrypt_key");
  int err = mbedtls_pk_parse_key(&pk, (const uint8_t *)pem, strlen(pem) + 1,
                                 NULL, 0, connect_random, NULL);
  if (!err && !mbedtls_pk_can_do(&pk, MBEDTLS_PK_RSA)) err = -1;
  if (!err) {
    mbedtls_rsa_context *rsa = mbedtls_pk_rsa(pk);
    mbedtls_rsa_set_padding(rsa, MBEDTLS_RSA_PKCS_V21, MBEDTLS_MD_SHA256);
    err = mbedtls_rsa_rsaes_oaep_decrypt(rsa, connect_random, NULL, NULL, 0,
                                        &written, wrapped, key, 32);
  }
  mbedtls_pk_free(&pk);
  free(wrapped);
  return !err && written == 32 ? ESP_OK : ESP_ERR_INVALID_CRC;
}
