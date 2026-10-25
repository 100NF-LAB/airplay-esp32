#include "device_time.h"
#include "service_store.h"
#include "esp_netif_sntp.h"
#include "esp_sntp.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#if CONFIG_LWIP_SNTP_MAX_SERVERS < 3
#error \
    "Date/time requires CONFIG_LWIP_SNTP_MAX_SERVERS >= 3; rebuild product with --fresh"
#endif

#include "timezone_data.inc"

static const char *servers[] = {"ntp.aliyun.com", "time.cloudflare.com",
                                "pool.ntp.org"};
static SemaphoreHandle_t time_lock;
static bool time_loaded, network_connected, start_requested, sntp_initialized;
static char timezone_name[DEVICE_TIME_ZONE_MAX + 1];
static uint8_t timezone_source;
static const char *sync_error;
static uint64_t request_at, retry_at, next_sync_at;
static portMUX_TYPE sync_lock = portMUX_INITIALIZER_UNLOCKED;
static bool trusted, syncing;
static int64_t last_sync;
static uint32_t sync_generation, observed_sync_generation;
static char applied_rule[128];

size_t device_time_zone_count(void) {
  return sizeof(time_zones) / sizeof(time_zones[0]);
}
const char *device_time_zone_name(size_t index) {
  return index < device_time_zone_count() ? time_zones[index].name : NULL;
}
const char *device_time_tzdb_version(void) {
  return DEVICE_TIME_TZDB_VERSION;
}
const char *device_time_ntp_server(size_t index) {
  return index < 3 ? servers[index] : NULL;
}
const char *device_time_zone_rule(const char *name) {
  if (!name)
    return NULL;
  size_t begin = 0, end = device_time_zone_count();
  while (begin < end) {
    size_t middle = begin + (end - begin) / 2;
    int order = strcmp(name, time_zones[middle].name);
    if (!order)
      return time_zones[middle].rule;
    if (order < 0)
      end = middle;
    else
      begin = middle + 1;
  }
  return NULL;
}

static void apply_timezone_now(time_t now) {
  const char *rule =
      timezone_name[0] ? device_time_zone_rule(timezone_name) : "UTC0";
  char fixed[32];
  for (size_t i = 0; timezone_name[0] && i < device_time_zone_count(); ++i) {
    if (strcmp(time_zones[i].name, timezone_name))
      continue;
    size_t begin = time_zones[i].start, count = time_zones[i].count;
    if (count && now >= time_transitions[begin].at &&
        now < time_transitions[begin + count - 1].at) {
      int32_t offset = time_transitions[begin].offset;
      for (size_t j = 1; j < count && time_transitions[begin + j].at <= now;
           ++j)
        offset = time_transitions[begin + j].offset;
      unsigned magnitude = offset < 0 ? -offset : offset;
      snprintf(fixed, sizeof(fixed), "UTC%s%u:%02u:%02u",
               offset > 0 ? "-" : "+", magnitude / 3600, magnitude / 60 % 60,
               magnitude % 60);
      rule = fixed;
    }
    break;
  }
  if (rule && strcmp(applied_rule, rule) && setenv("TZ", rule, 1) == 0) {
    tzset();
    snprintf(applied_rule, sizeof(applied_rule), "%s", rule);
  }
}

static esp_err_t load_timezone(void) {
  if (time_loaded)
    return ESP_OK;
  uint8_t saved[66] = {0};
  esp_err_t err = service_store_read("civil_time", saved, sizeof(saved));
  if (err == ESP_ERR_NVS_NOT_FOUND) {
    timezone_name[0] = 0;
    timezone_source = 0;
  } else {
    if (err != ESP_OK)
      return err;
    if (saved[0] != 1 || saved[1] < 1 || saved[1] > 2 ||
        !memchr(saved + 2, 0, sizeof(saved) - 2) ||
        !device_time_zone_rule((const char *)saved + 2))
      return ESP_ERR_INVALID_STATE;
    strcpy(timezone_name, (const char *)saved + 2);
    timezone_source = saved[1];
  }
  const char *rule =
      timezone_name[0] ? device_time_zone_rule(timezone_name) : "UTC0";
  if (setenv("TZ", rule, 1) != 0)
    return ESP_ERR_NO_MEM;
  tzset();
  snprintf(applied_rule, sizeof(applied_rule), "%s", rule);
  time_loaded = true;
  return ESP_OK;
}

static void on_time_sync(struct timeval *value) {
  /* No mutex, NVS or network calls on lwIP's callback thread. Cold boots stay
   * untrusted until SNTP succeeds; an old persisted timestamp is not a clock.
   */
  if (!value || value->tv_sec < 1577836800LL || value->tv_sec > 4102444800LL)
    return;
  portENTER_CRITICAL(&sync_lock);
  trusted = true;
  syncing = false;
  last_sync = value->tv_sec;
  ++sync_generation;
  portEXIT_CRITICAL(&sync_lock);
}

static void process_time(void) {
  if (!xSemaphoreTake(time_lock, pdMS_TO_TICKS(100)))
    return;
  uint64_t now = (uint64_t)esp_timer_get_time() / 1000;
  (void)load_timezone();
  portENTER_CRITICAL(&sync_lock);
  bool busy = syncing;
  bool have_time = trusted;
  uint32_t completed = sync_generation;
  portEXIT_CRITICAL(&sync_lock);
  if (completed != observed_sync_generation) {
    observed_sync_generation = completed;
    retry_at = 0;
    next_sync_at = now + 3600000;
    sync_error = NULL;
  }
  if (busy && now - request_at >= 30000) {
    portENTER_CRITICAL(&sync_lock);
    syncing = false;
    portEXIT_CRITICAL(&sync_lock);
    sync_error = "sync_timeout";
    retry_at = now + 60000;
  } else if (!busy && have_time && !retry_at) {
    sync_error = NULL;
  }
  bool start =
      network_connected && (start_requested || (retry_at && now >= retry_at) ||
                            (!busy && next_sync_at && now >= next_sync_at));
  if (start) {
    start_requested = false;
    retry_at = 0;
    next_sync_at = 0;
    request_at = now;
    sync_error = NULL;
    portENTER_CRITICAL(&sync_lock);
    syncing = true;
    portEXIT_CRITICAL(&sync_lock);
  }
  xSemaphoreGive(time_lock);
  if (!start)
    return;
  /* Never hold time_lock while crossing into lwIP. The service is initialized
   * lazily, after Ethernet/Wi-Fi created esp_netif and the default event loop.
   */
  esp_err_t err;
  if (!sntp_initialized) {
    esp_sntp_config_t config = ESP_NETIF_SNTP_DEFAULT_CONFIG_MULTIPLE(
        3, ESP_SNTP_SERVER_LIST("ntp.aliyun.com", "time.cloudflare.com",
                                "pool.ntp.org"));
    config.sync_cb = on_time_sync;
    config.wait_for_sync = false;
    err = esp_netif_sntp_init(&config);
    if (err == ESP_OK) {
      sntp_initialized = true;
      esp_sntp_set_sync_interval(3600000);
    }
  } else {
    err = esp_netif_sntp_start();
  }
  if (err != ESP_OK && xSemaphoreTake(time_lock, pdMS_TO_TICKS(100))) {
    sync_error = "sync_start_failed";
    retry_at = now + 60000;
    portENTER_CRITICAL(&sync_lock);
    syncing = false;
    portEXIT_CRITICAL(&sync_lock);
    xSemaphoreGive(time_lock);
  }
}

static void time_task(void *unused) {
  (void)unused;
  for (;;) {
    process_time();
    vTaskDelay(pdMS_TO_TICKS(1000));
  }
}
esp_err_t device_time_init(void) {
  if (time_lock)
    return ESP_OK;
  time_lock = xSemaphoreCreateMutex();
  if (!time_lock)
    return ESP_ERR_NO_MEM;
  if (xTaskCreate(time_task, "civil-time", 4096, NULL, 2, NULL) != pdPASS) {
    vSemaphoreDelete(time_lock);
    time_lock = NULL;
    return ESP_ERR_NO_MEM;
  }
  return ESP_OK;
}
void device_time_network_changed(bool connected) {
  if (!time_lock || !xSemaphoreTake(time_lock, pdMS_TO_TICKS(100)))
    return;
  if (connected && !network_connected)
    start_requested = true;
  network_connected = connected;
  if (!connected) {
    portENTER_CRITICAL(&sync_lock);
    syncing = false;
    portEXIT_CRITICAL(&sync_lock);
  }
  xSemaphoreGive(time_lock);
}
esp_err_t device_time_request_sync(void) {
  if (!time_lock || !xSemaphoreTake(time_lock, pdMS_TO_TICKS(100)))
    return ESP_ERR_INVALID_STATE;
  bool online = network_connected;
  if (online)
    start_requested = true;
  xSemaphoreGive(time_lock);
  return online ? ESP_OK : ESP_ERR_INVALID_STATE;
}
esp_err_t device_time_set_timezone(const char *name, bool only_if_unset) {
  if (!name || strlen(name) > DEVICE_TIME_ZONE_MAX ||
      !device_time_zone_rule(name))
    return ESP_ERR_INVALID_ARG;
  if (!time_lock || !xSemaphoreTake(time_lock, pdMS_TO_TICKS(100)))
    return ESP_ERR_INVALID_STATE;
  esp_err_t err = load_timezone();
  if (err == ESP_OK && only_if_unset && timezone_name[0]) {
    xSemaphoreGive(time_lock);
    return ESP_OK;
  }
  /* Explicit manual repair may replace an invalid blob; automatic browser
   * initialization never overwrites an unreadable existing setting. */
  if (err == ESP_OK || !only_if_unset) {
    uint8_t saved[66] = {1, only_if_unset ? 1 : 2};
    strcpy((char *)saved + 2, name);
    err = service_store_write("civil_time", saved, sizeof(saved));
    time_loaded = false;
    if (err == ESP_OK)
      err = load_timezone();
  }
  xSemaphoreGive(time_lock);
  return err;
}
esp_err_t device_time_get_status(device_time_status_t *out) {
  if (!out)
    return ESP_ERR_INVALID_ARG;
  if (!time_lock || !xSemaphoreTake(time_lock, pdMS_TO_TICKS(100)))
    return ESP_ERR_INVALID_STATE;
  esp_err_t err = load_timezone();
  memset(out, 0, sizeof(*out));
  if (err == ESP_OK) {
    strcpy(out->timezone, timezone_name);
    out->timezone_source = timezone_source == 1   ? "browser"
                           : timezone_source == 2 ? "manual"
                                                  : "unset";
    out->network_connected = network_connected;
    out->last_error = sync_error;
    portENTER_CRITICAL(&sync_lock);
    out->trusted = trusted;
    out->syncing = syncing || (start_requested && network_connected);
    out->last_sync = last_sync;
    portEXIT_CRITICAL(&sync_lock);
    if (out->trusted) {
      time_t now = time(NULL);
      apply_timezone_now(now);
      out->unix_time = now;
      if (timezone_name[0]) {
        struct tm local;
        if (localtime_r(&now, &local))
          strftime(out->local_time, sizeof(out->local_time),
                   "%Y-%m-%dT%H:%M:%S%z", &local);
      }
    }
  }
  xSemaphoreGive(time_lock);
  return err;
}
bool device_time_local_minute(unsigned *minute) {
  if (!minute || !time_lock || !xSemaphoreTake(time_lock, pdMS_TO_TICKS(100)))
    return false;
  portENTER_CRITICAL(&sync_lock);
  bool valid = trusted;
  portEXIT_CRITICAL(&sync_lock);
  valid = valid && load_timezone() == ESP_OK && timezone_name[0];
  if (valid) {
    time_t now = time(NULL);
    apply_timezone_now(now);
    struct tm local;
    valid = localtime_r(&now, &local) != NULL;
    if (valid)
      *minute = (unsigned)local.tm_hour * 60 + local.tm_min;
  }
  xSemaphoreGive(time_lock);
  return valid;
}
