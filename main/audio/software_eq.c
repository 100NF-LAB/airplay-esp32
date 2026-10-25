#include "software_eq.h"

#include "esp_random.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "nvs.h"
#include <stdio.h>
#include <string.h>

/* Separate versioned blob: never reinterpret the upstream TAS58xx eq_gains. */
#define EQ_MAGIC 0x53455131U
typedef struct {
  uint32_t magic, version, revision;
  software_eq_config_t saved;
  software_eq_band_t custom[SOFTWARE_EQ_BANDS];
} eq_storage_t;

static SemaphoreHandle_t control_lock;
static portMUX_TYPE publish_lock = portMUX_INITIALIZER_UNLOCKED;
static eq_storage_t stored;
static software_eq_config_t active;
static software_eq_design_t published;
static software_eq_engine_t engine;
static uint32_t generation, applied_generation, sample_rate = 44100;
static uint32_t limited_frames, invalid_samples;
static uint32_t requested_sample_rate = 44100, ready_sample_rate;
static software_eq_timing_t steady_timing, crossfade_timing;
static bool storage_error, initialized;
static uint32_t reset_requested;
static char owner[65], lease_token[17];
static uint64_t expires_at;
static uint32_t last_sequence;

static uint64_t now_ms(void) {
  return (uint64_t)esp_timer_get_time() / 1000;
}

static void storage_default(eq_storage_t *value) {
  memset(value, 0, sizeof(*value));
  value->magic = EQ_MAGIC;
  value->version = 1;
  software_eq_default(&value->saved);
  memcpy(value->custom, value->saved.bands, sizeof(value->custom));
}

static esp_err_t storage_read(eq_storage_t *value) {
  storage_default(value);
  nvs_handle_t handle;
  esp_err_t err = nvs_open("airplay", NVS_READONLY, &handle);
  if (err == ESP_ERR_NVS_NOT_FOUND)
    return ESP_OK;
  if (err != ESP_OK)
    return err;
  size_t length = sizeof(*value);
  err = nvs_get_blob(handle, "software_eq", value, &length);
  nvs_close(handle);
  if (err == ESP_ERR_NVS_NOT_FOUND) {
    storage_default(value);
    return ESP_OK;
  }
  if (err != ESP_OK)
    return err;
  software_eq_config_t custom = {0};
  memcpy(custom.bands, value->custom, sizeof(custom.bands));
  if (length != sizeof(*value) || value->magic != EQ_MAGIC ||
      value->version != 1 || !software_eq_validate(&value->saved) ||
      !software_eq_validate(&custom))
    return ESP_ERR_INVALID_STATE;
  return ESP_OK;
}

static esp_err_t publish_config(const software_eq_config_t *config) {
  software_eq_design_t next;
  if (!software_eq_design(config, sample_rate, &next))
    return ESP_ERR_INVALID_ARG;
  active = *config;
  portENTER_CRITICAL(&publish_lock);
  published = next;
  ++generation;
  portEXIT_CRITICAL(&publish_lock);
  return ESP_OK;
}

static void clear_lease(void) {
  owner[0] = lease_token[0] = 0;
  expires_at = 0;
  last_sequence = 0;
}

static void expire_locked(void) {
  if (expires_at && now_ms() >= expires_at) {
    clear_lease();
    publish_config(&stored.saved);
  }
}

static void service_pending(void) {
  if (!control_lock || !xSemaphoreTake(control_lock, pdMS_TO_TICKS(50)))
    return;
  expire_locked();
  uint32_t requested =
      __atomic_load_n(&requested_sample_rate, __ATOMIC_ACQUIRE);
  if (requested != sample_rate) {
    software_eq_design_t next;
    if (software_eq_design(&active, requested, &next)) {
      portENTER_CRITICAL(&publish_lock);
      if (requested == requested_sample_rate) {
        sample_rate = requested;
        published = next;
        ++generation;
        software_eq_reset();
        __atomic_store_n(&ready_sample_rate, requested, __ATOMIC_RELEASE);
      }
      portEXIT_CRITICAL(&publish_lock);
    }
  }
  if (storage_error && !expires_at) {
    eq_storage_t actual;
    if (storage_read(&actual) == ESP_OK) {
      stored = actual;
      storage_error = false;
      publish_config(&stored.saved);
    }
  }
  xSemaphoreGive(control_lock);
}

static void service_task(void *unused) {
  (void)unused;
  for (;;) {
    service_pending();
    vTaskDelay(pdMS_TO_TICKS(10));
  }
}

esp_err_t software_eq_init(void) {
  if (initialized)
    return ESP_OK;
  control_lock = xSemaphoreCreateMutex();
  if (!control_lock)
    return ESP_ERR_NO_MEM;
  storage_default(&stored);
  eq_storage_t actual;
  storage_error = storage_read(&actual) != ESP_OK;
  if (!storage_error)
    stored = actual;
  publish_config(&stored.saved);
  software_eq_engine_init(&engine, &published);
  applied_generation = generation;
  __atomic_store_n(&ready_sample_rate, sample_rate, __ATOMIC_RELEASE);
  if (xTaskCreate(service_task, "software-eq", 4096, NULL, 3, NULL) != pdPASS) {
    vSemaphoreDelete(control_lock);
    control_lock = NULL;
    return ESP_ERR_NO_MEM;
  }
  initialized = true;
  return ESP_OK;
}

esp_err_t software_eq_set_sample_rate(uint32_t rate) {
  if (rate != 44100 && rate != 48000)
    return ESP_ERR_INVALID_ARG;
  if (!initialized)
    return ESP_ERR_INVALID_STATE;
  portENTER_CRITICAL(&publish_lock);
  __atomic_store_n(&requested_sample_rate, rate, __ATOMIC_RELEASE);
  bool ready = ready_sample_rate == rate;
  portEXIT_CRITICAL(&publish_lock);
  return ready ? ESP_OK : ESP_ERR_NOT_FINISHED;
}

bool software_eq_sample_rate_ready(uint32_t rate) {
  return initialized &&
         __atomic_load_n(&ready_sample_rate, __ATOMIC_ACQUIRE) == rate &&
         __atomic_load_n(&requested_sample_rate, __ATOMIC_ACQUIRE) == rate;
}

void software_eq_reset(void) {
  __atomic_store_n(&reset_requested, 1, __ATOMIC_RELEASE);
}

void software_eq_process(int16_t *pcm, size_t frames) {
  if (!initialized || !pcm || !frames)
    return;
  bool reset = __atomic_exchange_n(&reset_requested, 0, __ATOMIC_ACQ_REL);
  if (reset)
    software_eq_engine_reset(&engine);
  /* The audio owner never takes the control/NVS mutex. A pending update waits
   * for the previous 10 ms fade; only the latest generation needs applying. */
  if (!engine.fade_frames || reset) {
    software_eq_design_t next;
    uint32_t next_generation;
    portENTER_CRITICAL(&publish_lock);
    next_generation = generation;
    if (next_generation != applied_generation)
      next = published;
    portEXIT_CRITICAL(&publish_lock);
    if (next_generation != applied_generation) {
      software_eq_engine_update(&engine, &next);
      __atomic_store_n(&applied_generation, next_generation, __ATOMIC_RELEASE);
    }
  }
  bool fading = engine.fade_frames != 0;
  int64_t started = esp_timer_get_time();
  software_eq_engine_process(&engine, pcm, frames);
  uint32_t elapsed = (uint32_t)(esp_timer_get_time() - started);
  uint32_t normalized =
      (uint32_t)(((uint64_t)elapsed * 128 + frames - 1) / frames);
  software_eq_timing_t *timing = fading ? &crossfade_timing : &steady_timing;
  unsigned bucket = 0;
  while (bucket < SOFTWARE_EQ_TIMING_BINS - 1 && normalized > (1U << bucket))
    ++bucket;
  /* Exactly one audio owner writes these counters. Status takes atomic reads;
   * no mutex, allocation or log call is introduced into the hot path. */
  __atomic_store_n(&timing->blocks, timing->blocks + 1, __ATOMIC_RELAXED);
  __atomic_store_n(&timing->histogram[bucket], timing->histogram[bucket] + 1,
                   __ATOMIC_RELAXED);
  if (elapsed > timing->max_us)
    __atomic_store_n(&timing->max_us, elapsed, __ATOMIC_RELAXED);
  if (normalized > timing->max_us_per_128_frames)
    __atomic_store_n(&timing->max_us_per_128_frames, normalized,
                     __ATOMIC_RELAXED);
  __atomic_store_n(&limited_frames, engine.limited_frames, __ATOMIC_RELAXED);
  __atomic_store_n(&invalid_samples, engine.invalid_samples, __ATOMIC_RELAXED);
}

static void timing_snapshot(software_eq_timing_t *to,
                            const software_eq_timing_t *from) {
  to->blocks = __atomic_load_n(&from->blocks, __ATOMIC_RELAXED);
  to->max_us = __atomic_load_n(&from->max_us, __ATOMIC_RELAXED);
  to->max_us_per_128_frames =
      __atomic_load_n(&from->max_us_per_128_frames, __ATOMIC_RELAXED);
  for (unsigned i = 0; i < SOFTWARE_EQ_TIMING_BINS; ++i)
    to->histogram[i] = __atomic_load_n(&from->histogram[i], __ATOMIC_RELAXED);
}

esp_err_t software_eq_get_status(software_eq_status_t *status) {
  if (!status || !initialized ||
      !xSemaphoreTake(control_lock, pdMS_TO_TICKS(500)))
    return ESP_ERR_INVALID_STATE;
  expire_locked();
  memset(status, 0, sizeof(*status));
  status->config = active;
  status->saved = stored.saved;
  memcpy(status->custom, stored.custom, sizeof(status->custom));
  status->design = published;
  status->revision = stored.revision;
  status->generation = generation;
  status->applied_generation =
      __atomic_load_n(&applied_generation, __ATOMIC_ACQUIRE);
  status->preview = expires_at != 0;
  status->preview_sequence = last_sequence;
  strcpy(status->preview_client, owner);
  uint64_t now = now_ms();
  status->remaining_ms = expires_at > now ? (uint32_t)(expires_at - now) : 0;
  status->storage_error = storage_error;
  status->limited_frames = __atomic_load_n(&limited_frames, __ATOMIC_RELAXED);
  status->invalid_samples = __atomic_load_n(&invalid_samples, __ATOMIC_RELAXED);
  timing_snapshot(&status->steady_timing, &steady_timing);
  timing_snapshot(&status->crossfade_timing, &crossfade_timing);
  xSemaphoreGive(control_lock);
  return ESP_OK;
}

static bool client_valid(const char *client) {
  size_t length = client ? strlen(client) : 0;
  if (length < 16 || length > 64)
    return false;
  for (size_t i = 0; i < length; ++i)
    if (!((client[i] >= 'a' && client[i] <= 'z') ||
          (client[i] >= 'A' && client[i] <= 'Z') ||
          (client[i] >= '0' && client[i] <= '9') || client[i] == '-'))
      return false;
  return true;
}

esp_err_t software_eq_acquire(const char *client, uint32_t revision,
                              char token[17]) {
  if (!client_valid(client) || !token)
    return ESP_ERR_INVALID_ARG;
  if (!initialized || !xSemaphoreTake(control_lock, pdMS_TO_TICKS(500)))
    return ESP_ERR_INVALID_STATE;
  expire_locked();
  esp_err_t err = ESP_OK;
  if (storage_error)
    err = ESP_ERR_INVALID_STATE;
  else if (revision != stored.revision || (owner[0] && strcmp(owner, client)))
    err = SOFTWARE_EQ_CONFLICT;
  else {
    if (!owner[0]) {
      strcpy(owner, client);
      snprintf(lease_token, sizeof(lease_token), "%08lx%08lx",
               (unsigned long)esp_random(), (unsigned long)esp_random());
      last_sequence = 0;
    }
    expires_at = now_ms() + SOFTWARE_EQ_LEASE_MS;
    strcpy(token, lease_token);
  }
  xSemaphoreGive(control_lock);
  return err;
}

static esp_err_t lease_check(const char *token) {
  expire_locked();
  return token && expires_at && !strcmp(token, lease_token)
             ? ESP_OK
             : SOFTWARE_EQ_CONFLICT;
}

esp_err_t software_eq_preview(const char *token, uint32_t sequence,
                              const software_eq_config_t *config) {
  if (!software_eq_validate(config))
    return ESP_ERR_INVALID_ARG;
  if (!initialized || !xSemaphoreTake(control_lock, pdMS_TO_TICKS(500)))
    return ESP_ERR_INVALID_STATE;
  esp_err_t err = lease_check(token);
  if (err == ESP_OK && sequence <= last_sequence)
    err = SOFTWARE_EQ_CONFLICT;
  if (err == ESP_OK)
    err = publish_config(config);
  if (err == ESP_OK) {
    last_sequence = sequence;
    expires_at = now_ms() + SOFTWARE_EQ_LEASE_MS;
  }
  xSemaphoreGive(control_lock);
  return err;
}

esp_err_t software_eq_heartbeat(const char *token) {
  if (!initialized || !xSemaphoreTake(control_lock, pdMS_TO_TICKS(500)))
    return ESP_ERR_INVALID_STATE;
  esp_err_t err = lease_check(token);
  if (err == ESP_OK)
    expires_at = now_ms() + SOFTWARE_EQ_LEASE_MS;
  xSemaphoreGive(control_lock);
  return err;
}

esp_err_t software_eq_cancel(const char *token) {
  if (!initialized || !xSemaphoreTake(control_lock, pdMS_TO_TICKS(500)))
    return ESP_ERR_INVALID_STATE;
  esp_err_t err = lease_check(token);
  if (err == ESP_OK) {
    clear_lease();
    publish_config(&stored.saved);
  }
  xSemaphoreGive(control_lock);
  return err;
}

esp_err_t software_eq_save(const char *token, uint32_t sequence,
                           const software_eq_config_t *config) {
  if (!software_eq_validate(config))
    return ESP_ERR_INVALID_ARG;
  if (!initialized || !xSemaphoreTake(control_lock, pdMS_TO_TICKS(500)))
    return ESP_ERR_INVALID_STATE;
  esp_err_t err = lease_check(token);
  if (err == ESP_OK && sequence <= last_sequence)
    err = SOFTWARE_EQ_CONFLICT;
  if (err != ESP_OK) {
    xSemaphoreGive(control_lock);
    return err;
  }
  eq_storage_t next = stored;
  next.saved = *config;
  ++next.revision;
  if (!config->preset)
    memcpy(next.custom, config->bands, sizeof(next.custom));
  nvs_handle_t handle;
  err = nvs_open("airplay", NVS_READWRITE, &handle);
  if (err == ESP_OK) {
    err = nvs_set_blob(handle, "software_eq", &next, sizeof(next));
    if (err == ESP_OK)
      err = nvs_commit(handle);
    nvs_close(handle);
  }
  clear_lease();
  /* NVS set may already be durable even when commit fails. Re-read reality;
   * never claim an old RAM copy rolled the flash transaction back. */
  eq_storage_t actual;
  esp_err_t read_error = storage_read(&actual);
  storage_error = read_error != ESP_OK;
  if (!storage_error)
    stored = actual;
  publish_config(&stored.saved);
  if (err == ESP_OK && read_error != ESP_OK)
    err = read_error;
  else if (err == ESP_OK && memcmp(&stored, &next, sizeof(next)))
    err = ESP_FAIL; /* A stale valid readback is not a successful save. */
  xSemaphoreGive(control_lock);
  return err;
}
