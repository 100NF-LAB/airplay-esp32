#pragma once

#include "esp_err.h"
#include <stdbool.h>
#include <stddef.h>

#define NAME_FOLLOW_NAME_BYTES 64

typedef struct {
  bool enabled;
  bool connected;
  bool synced;
  bool advertised;
  bool sync_error;
  char name[NAME_FOLLOW_NAME_BYTES + 1];
  char speaker_name[NAME_FOLLOW_NAME_BYTES + 1];
} name_follow_status_t;

esp_err_t name_follow_init(void);
esp_err_t name_follow_get_status(name_follow_status_t *status);
esp_err_t name_follow_set_enabled(bool enabled);
/* Serializes manual writes against follow-mode changes. */
esp_err_t name_follow_set_manual_name(const char *name);
/* Called with the current, connected peer only. Never writes flash or waits. */
void name_follow_peer_update(bool connected, const char *address,
                             const char *friendly_name);
