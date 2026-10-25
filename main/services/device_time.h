#pragma once
#include "esp_err.h"
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>

#define DEVICE_TIME_ZONE_MAX 63
typedef struct {
  char timezone[DEVICE_TIME_ZONE_MAX + 1];
  const char *timezone_source;
  bool trusted, network_connected, syncing;
  int64_t unix_time, last_sync;
  char local_time[40];
  const char *last_error;
} device_time_status_t;
esp_err_t device_time_init(void);
void device_time_network_changed(bool connected);
esp_err_t device_time_get_status(device_time_status_t *out);
esp_err_t device_time_set_timezone(const char *name, bool only_if_unset);
esp_err_t device_time_request_sync(void);
bool device_time_local_minute(unsigned *minute);
const char *device_time_zone_rule(const char *name);
const char *device_time_zone_name(size_t index);
size_t device_time_zone_count(void);
const char *device_time_tzdb_version(void);
const char *device_time_ntp_server(size_t index);
