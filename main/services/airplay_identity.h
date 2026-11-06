#pragma once

#include "esp_err.h"
#include <stdbool.h>
#include <stddef.h>

#define AIRPLAY_IDENTITY_NAME_BYTES 50

typedef struct {
  const char *icon;
  const char *model;
  char name[AIRPLAY_IDENTITY_NAME_BYTES + 1];
  bool advertised;
  bool disconnected_warning;
  bool battery_warning;
  bool battery_critical_only;
} airplay_identity_status_t;

/* Missing settings preserve the existing HomePod mini announcement. */
esp_err_t airplay_identity_init(void);
const char *airplay_identity_get_model(void);
esp_err_t airplay_identity_get_name(char *out, size_t size);
esp_err_t airplay_identity_get_status(airplay_identity_status_t *status);
esp_err_t airplay_identity_set(const char *icon,
                               const bool *disconnected_warning,
                               const bool *battery_warning,
                               const bool *battery_critical_only);
bool airplay_identity_is_advertised(void);
/* Nonblocking mailboxes: neither function writes NVS or calls mDNS. */
void airplay_identity_name_changed(void);
void airplay_identity_bt_update(bool connected, const char *battery_state);
