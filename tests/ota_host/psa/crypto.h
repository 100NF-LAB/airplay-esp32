#pragma once

/* The NFOTA1 test fixture contains plaintext and a zero digest. Keep the
 * production parser, payload checks and flash calls, replacing only crypto. */
#include <string.h>

typedef int psa_aead_operation_t;
typedef int psa_hash_operation_t;
typedef int psa_key_attributes_t;
typedef int mbedtls_svc_key_id_t;

#define PSA_AEAD_OPERATION_INIT         0
#define PSA_HASH_OPERATION_INIT         0
#define PSA_KEY_ATTRIBUTES_INIT         0
#define MBEDTLS_SVC_KEY_ID_INIT         0
#define PSA_SUCCESS                     0
#define psa_crypto_init()               PSA_SUCCESS
#define psa_set_key_type(...)           ((void)0)
#define psa_set_key_usage_flags(...)    ((void)0)
#define psa_set_key_algorithm(...)      ((void)0)
#define psa_import_key(...)             PSA_SUCCESS
#define psa_aead_decrypt_setup(...)     PSA_SUCCESS
#define psa_aead_set_lengths(...)       PSA_SUCCESS
#define psa_aead_set_nonce(...)         PSA_SUCCESS
#define psa_aead_update_ad(...)         PSA_SUCCESS
#define psa_hash_setup(...)             PSA_SUCCESS
#define psa_hash_update(...)            PSA_SUCCESS
#define psa_aead_abort(op)              ((void)(op))
#define psa_hash_abort(op)              ((void)(op))
#define psa_destroy_key(key)            ((void)(key))
#define psa_reset_key_attributes(attrs) ((void)(attrs))

static int psa_aead_update(psa_aead_operation_t *op, const uint8_t *in,
                           size_t size, uint8_t *out, size_t room,
                           size_t *written) {
  (void)op;
  if (room < size)
    return -1;
  memcpy(out, in, size);
  *written = size;
  return PSA_SUCCESS;
}

static int psa_aead_verify(psa_aead_operation_t *op, uint8_t *out, size_t room,
                           size_t *written, const uint8_t *tag,
                           size_t tag_size) {
  (void)op;
  (void)out;
  (void)room;
  *written = 0;
  return tag_size == 16 && tag[0] == 0 ? PSA_SUCCESS : -1;
}

static int psa_hash_finish(psa_hash_operation_t *op, uint8_t *digest,
                           size_t size, size_t *written) {
  (void)op;
  memset(digest, 0, size);
  *written = size;
  return PSA_SUCCESS;
}
