#pragma once

#include "esp_err.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Use the same DNS label on DHCP and mDNS. Never truncate user input. */
#define HOSTNAME_MAX_LEN        31
#define HOSTNAME_ACTIVE_MAX_LEN 64

typedef struct {
  char default_hostname[HOSTNAME_MAX_LEN + 1];
  char configured_hostname[HOSTNAME_MAX_LEN + 1];
  char active_hostname[HOSTNAME_ACTIVE_MAX_LEN + 1];
  bool restart_required;
  bool mdns_available;
  bool hostname_conflict;
} hostname_status_t;

/* Validation is ASCII-only; the successful output is lowercase. */
esp_err_t hostname_normalize(const char *name, char *out, size_t len);
esp_err_t hostname_format_default(const char *product_id, const uint8_t mac[6],
                                  char *out, size_t len);
esp_err_t hostname_get_default(char *out, size_t len);
esp_err_t hostname_get_configured(char *out, size_t len);

/* Freeze the hostname before creating network interfaces. Repeated calls keep
 * that boot snapshot, so a Wi-Fi reconnect cannot apply a pending change. */
esp_err_t hostname_init(void);
const char *hostname_get_boot(void);

/* Save/reset only the dedicated NVS override. Changes apply on the next boot.
 */
esp_err_t hostname_set(const char *name);
esp_err_t hostname_reset(void);
esp_err_t hostname_get_status(hostname_status_t *status);
