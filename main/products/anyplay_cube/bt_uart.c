#include "bt_uart.h"
#include "bt_output_policy.h"
#include "media_progress.h"
#include "sdkconfig.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <inttypes.h>
#include <ctype.h>
#include <math.h>

#ifdef CONFIG_BT_UART_ENABLED
#include "uart_frame.h"
#include "settings.h"
#include "name_follow.h"
#include "night_mode.h"
#include "driver/uart.h"
#include "driver/gpio.h"
#include "esp_log.h"
#include "esp_timer.h"
#ifdef CONFIG_PRODUCT_ANYPLAY_CUBE
#include "esp_mac.h"
#include "airplay_identity.h"
#include "calibration.h"
#endif
#include "nvs.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"

#define CONTROL_UART  UART_NUM_1
#define HOST_OPS      24
#define PENDING_OPS   8
#define SECTION_COUNT 11
#define ACK_MS        500
static const char *TAG = "bt_uart";
static const char *const sections[SECTION_COUNT] = {"summary",
                                                    "link",
                                                    "sbc",
                                                    "audio.input",
                                                    "audio.encoder",
                                                    "audio.packet",
                                                    "transport.queue",
                                                    "transport.timing",
                                                    "pairing",
                                                    "system",
                                                    "uart"};
typedef struct {
  cJSON *data;
  uint64_t at;
  bool wanted;
} cache_t;
typedef struct {
  cache_t cache;
  cJSON *building;
  uint32_t snapshot, offset;
  bool paging;
} list_t;
typedef struct {
  uint32_t id;
  char action[40], state[12];
  cJSON *result, *error;
  uint64_t at;
} host_op_t;
typedef enum {
  NORMAL,
  HELLO,
  POLL,
  LIST,
  CONFIG_READ,
  CONFIG_FLOW,
  VOLUME,
  GAIN,
  RECOVER,
  TRACK,
  BATTERY,
  RECONNECT
} purpose_t;
typedef struct request {
  char cmd[40];
  cJSON *args;
  uint32_t host, id, op, conn, volume_generation;
  int32_t requested_mdb;
  purpose_t purpose;
  int index;
  uint64_t deadline, sent_at;
  unsigned retries, recoveries;
  uint32_t track_generation;
  uint8_t wire[UART_FRAME_MAX_WIRE];
  size_t wire_len;
} request_t;
typedef struct {
  char action[40];
  cJSON *args;
  uint32_t host;
} intent_t;
typedef struct {
  bool active;
  bool identity;
  uint32_t host;
  int step;
  cJSON *settings;
  uint32_t revision;
} config_flow_t;

static SemaphoreHandle_t cache_lock;
static QueueHandle_t incoming, commands, urgent, uart_events;
static TaskHandle_t worker_handle, rx_handle;
static bool initialized, online, ready, has_volume, auto_connect = true,
                                                    volume_sync = true;
static bool manual_disconnect, sync_fault, gain_zero, gain_failed,
    muted_handover;
static char boot[17], protocol[32], last_peer[18], target_peer[18],
    codec[8] = "sbc";
static char inhibit[96], volume_reason[96] = "transmitter_offline",
                         last_error[128];
static uint32_t next_id = 1, next_host = 1, conn_id, last_seq,
                aac_bitrate = 256000;
static uint32_t volume_generation;
static uint64_t last_rx, last_hello, last_status, last_volume_poll,
    next_connect, next_input;
static uint64_t quiet_at, volume_changed_at, pairing_deadline, sync_probe_at;
static uint64_t slave_clock, slave_clock_at;
static uint32_t rx_dropped, frame_errors, tx_retries;
static unsigned connect_attempt, input_retries;
static bool pairing_active, format_ok, input_fault, desired_previous;
static bool volume_dirty = true, volume_busy, gain_busy, boot_sync;
#ifdef CONFIG_PRODUCT_ANYPLAY_CUBE
static char source_name[33];
static bool identity_attempted;
#endif
static uint32_t play_epoch; /* Lock-free callback intent counter. */
static bool desired_playing;
static bool keep_awake;
static bool output_enabled = true;
static bool output_quiet = true;
static int32_t airplay_mdb = -30000;
static uint32_t output_progress_ms, output_rate;
static uint8_t output_slot_bits;
static int32_t last_airplay_mdb = INT32_MIN;
static int manual_stream = -1;
static uint32_t stream_host;
static uint32_t connect_host;
static uint32_t reconnect_host;
static unsigned reconnect_phase;
static uint64_t reconnect_deadline, reconnect_poll_at;
static char reconnect_peer[18];
static cache_t caches[SECTION_COUNT], active_config, volume_cache;
static cache_t track_cache;
static cache_t battery_cache;
static cache_t hello_cache;
static bool cloud_maintenance;
static bool has_battery;
static bool has_factory_reset, factory_resetting;
static uint32_t factory_host;
static uint64_t last_battery_poll;
static bool has_track, has_metadata;
static uint32_t track_sent_generation, track_sent_conn;
static uint64_t track_attempt_at;
static portMUX_TYPE track_lock = portMUX_INITIALIZER_UNLOCKED;
static media_progress_t track = MEDIA_PROGRESS_INIT;
static uint32_t track_generation = 1;
static char track_title[97], track_artist[97], track_album[97];
static list_t lists[2];
static request_t *ack, *pending[PENDING_OPS];
static host_op_t host_ops[HOST_OPS];
static config_flow_t flow;

static uint64_t now_ms(void) {
  return (uint64_t)esp_timer_get_time() / 1000;
}
static uint32_t track_snapshot(uint64_t now, uint32_t *position,
                               uint32_t *duration) {
  portENTER_CRITICAL(&track_lock);
  *position = media_progress_position(&track, now);
  *duration = track.duration_ms;
  uint32_t generation = track_generation;
  portEXIT_CRITICAL(&track_lock);
  return generation;
}
static void add_media_time(cJSON *j, const char *key, uint32_t value) {
  if (value == MEDIA_TIME_UNKNOWN)
    cJSON_AddNullToObject(j, key);
  else
    cJSON_AddNumberToObject(j, key, value);
}
static const cJSON *field(const cJSON *j, const char *key) {
  return cJSON_GetObjectItemCaseSensitive(j, key);
}
static const char *str(const cJSON *j, const char *key) {
  const cJSON *v = field(j, key);
  return cJSON_IsString(v) ? v->valuestring : "";
}
static uint32_t num(const cJSON *j, const char *key) {
  const cJSON *v = field(j, key);
  return cJSON_IsNumber(v) && v->valuedouble >= 0 &&
                 v->valuedouble <= UINT32_MAX
             ? (uint32_t)v->valuedouble
             : 0;
}
static uint64_t time_value(const cJSON *j, const char *key) {
  const cJSON *v = field(j, key);
  return cJSON_IsString(v) ? strtoull(v->valuestring, NULL, 10) : num(j, key);
}
static void replace(cJSON *j, const char *key, cJSON *value) {
  cJSON_DeleteItemFromObjectCaseSensitive(j, key);
  cJSON_AddItemToObject(j, key, value);
}
static void cache_set(cache_t *cache, const cJSON *j) {
  cJSON *copy = j ? cJSON_Duplicate(j, true) : NULL;
  cJSON_Delete(cache->data);
  cache->data = copy;
  cache->at = now_ms();
  cache->wanted = false;
}
static cJSON *error_json(const char *code, const char *message) {
  cJSON *j = cJSON_CreateObject();
  cJSON_AddStringToObject(j, "code", code);
  cJSON_AddStringToObject(j, "message", message);
  return j;
}
static host_op_t *host_find(uint32_t id) {
  for (unsigned i = 0; i < HOST_OPS; ++i)
    if (host_ops[i].id == id)
      return &host_ops[i];
  return NULL;
}
static void host_state(uint32_t id, const char *state, const cJSON *result,
                       const cJSON *error) {
  host_op_t *op = host_find(id);
  if (!op)
    return;
  strlcpy(op->state, state, sizeof(op->state));
  op->at = now_ms();
  cJSON_Delete(op->result);
  cJSON_Delete(op->error);
  op->result = result ? cJSON_Duplicate(result, true) : NULL;
  op->error = error ? cJSON_Duplicate(error, true) : NULL;
}
static void host_error(uint32_t id, const char *code, const char *message) {
  cJSON *e = error_json(code, message);
  host_state(id, "failed", NULL, e);
  cJSON_Delete(e);
}
static void release_request(request_t *r) {
  if (r) {
    cJSON_Delete(r->args);
    free(r);
  }
}
static request_t *make_request(const char *cmd, cJSON *args, purpose_t purpose,
                               int index, uint32_t host) {
  request_t *r = calloc(1, sizeof(*r));
  if (!r) {
    cJSON_Delete(args);
    host_error(host, "NO_MEMORY", "Cannot allocate request");
    return NULL;
  }
  strlcpy(r->cmd, cmd, sizeof(r->cmd));
  r->args = args ? args : cJSON_CreateObject();
  r->purpose = purpose;
  r->index = index;
  r->host = host;
  r->conn = conn_id;
  r->volume_generation = volume_generation;
  r->requested_mdb = __atomic_load_n(&airplay_mdb, __ATOMIC_RELAXED);
  return r;
}
static cJSON *one_string(const char *key, const char *value) {
  cJSON *j = cJSON_CreateObject();
  cJSON_AddStringToObject(j, key, value);
  return j;
}
static cJSON *one_number(const char *key, uint32_t value) {
  cJSON *j = cJSON_CreateObject();
  cJSON_AddNumberToObject(j, key, value);
  return j;
}
static bool connected(void) {
  return !strcmp(str(caches[0].data, "bt_state"), "connected");
}

static bool valid_battery_state(const char *state) {
  return !strcmp(state, "normal") || !strcmp(state, "warning") ||
         !strcmp(state, "critical") || !strcmp(state, "external") ||
         !strcmp(state, "full_charge");
}

static void update_battery(const cJSON *data) {
  if (!has_battery || !online || !connected() ||
      num(data, "conn_id") != conn_id ||
      !cJSON_IsBool(field(data, "supported")))
    return;
  const cJSON *state = field(data, "state");
  if (!cJSON_IsNull(state) &&
      (!cJSON_IsString(state) || !valid_battery_state(state->valuestring)))
    return;
  cache_set(&battery_cache, data);
}

static const char *current_battery_state(void) {
  return has_battery && online && ready && connected() &&
                 num(battery_cache.data, "conn_id") == conn_id &&
                 cJSON_IsTrue(field(battery_cache.data, "supported"))
             ? str(battery_cache.data, "state")
             : "";
}

static void update_peer_name(void) {
  bool active = online && ready && connected();
  const char *peer = active ? str(caches[0].data, "peer") : "";
  const char *name = active ? str(caches[0].data, "peer_name") : "";
  /* Older transmitters expose names only in exact-address matched lists. */
  for (int i = 1; active && !name[0] && i >= 0; --i) {
    const cJSON *item;
    cJSON_ArrayForEach(item, field(lists[i].cache.data, "items")) {
      if (!strcmp(peer, str(item, "address")) && str(item, "name")[0]) {
        name = str(item, "name");
        break;
      }
    }
  }
  /* The naming module copies these cached fields with a nonblocking lock.
   * Its own task performs NVS/mDNS writes outside this UART coordinator. */
  name_follow_peer_update(active, peer, name);
#ifdef CONFIG_PRODUCT_ANYPLAY_CUBE
  airplay_identity_bt_update(active, current_battery_state());
#endif
}
static bool output_healthy(uint64_t at) {
  if (!__atomic_load_n(&output_enabled, __ATOMIC_ACQUIRE))
    return false;
  uint32_t progress = __atomic_load_n(&output_progress_ms, __ATOMIC_ACQUIRE);
  return progress && (uint32_t)((uint32_t)at - progress) < 500 &&
         __atomic_load_n(&output_rate, __ATOMIC_RELAXED) ==
             CONFIG_OUTPUT_SAMPLE_RATE_HZ &&
         __atomic_load_n(&output_slot_bits, __ATOMIC_RELAXED) == 16;
}
static const char *stream_state(void) {
  return str(caches[0].data, "stream_state");
}
static bool stream_active(void) {
  const char *s = stream_state();
  return !strcmp(s, "running") || !strcmp(s, "waiting_input") ||
         !strcmp(s, "starting");
}
static bool request_exists(const char *cmd) {
  if (ack && !strcmp(ack->cmd, cmd))
    return true;
  for (unsigned i = 0; i < PENDING_OPS; ++i)
    if (pending[i] && !strcmp(pending[i]->cmd, cmd))
      return true;
  return false;
}
static bool any_pending(void) {
  for (unsigned i = 0; i < PENDING_OPS; ++i)
    if (pending[i])
      return true;
  return false;
}
static cJSON *settings_json(void) {
  cJSON *j = cJSON_CreateObject();
  cJSON_AddBoolToObject(j, "auto_connect", auto_connect);
  cJSON_AddBoolToObject(j, "volume_sync", volume_sync);
  cJSON_AddBoolToObject(j, "keep_awake",
                        __atomic_load_n(&keep_awake, __ATOMIC_ACQUIRE));
  cJSON_AddStringToObject(j, "last_peer", last_peer);
  cJSON_AddStringToObject(j, "codec", codec);
  cJSON_AddNumberToObject(j, "aac_bitrate", aac_bitrate);
  return j;
}
static esp_err_t persist_settings_with_awake(bool awake) {
  nvs_handle_t n;
  esp_err_t e = nvs_open("bt_output", NVS_READWRITE, &n);
  if (e != ESP_OK)
    return e;
  if ((e = nvs_set_u8(n, "auto", auto_connect)) == ESP_OK &&
      (e = nvs_set_u8(n, "sync", volume_sync)) == ESP_OK &&
      (e = nvs_set_u8(n, "awake", awake)) == ESP_OK &&
      (e = nvs_set_str(n, "peer", last_peer)) == ESP_OK &&
      (e = nvs_set_str(n, "codec", codec)) == ESP_OK &&
      (e = nvs_set_u32(n, "aac_bps", aac_bitrate)) == ESP_OK)
    e = nvs_commit(n);
  nvs_close(n);
  return e;
}
static esp_err_t persist_settings(void) {
  return persist_settings_with_awake(
      __atomic_load_n(&keep_awake, __ATOMIC_ACQUIRE));
}
static void load_settings(void) {
  nvs_handle_t n;
  if (nvs_open("bt_output", NVS_READONLY, &n) != ESP_OK)
    return;
  uint8_t b;
  size_t size = sizeof(last_peer);
  if (nvs_get_u8(n, "auto", &b) == ESP_OK)
    auto_connect = b != 0;
  if (nvs_get_u8(n, "sync", &b) == ESP_OK)
    volume_sync = b != 0;
  if (nvs_get_u8(n, "awake", &b) == ESP_OK)
    __atomic_store_n(&keep_awake, b != 0, __ATOMIC_RELEASE);
  nvs_get_str(n, "peer", last_peer, &size);
  size = sizeof(codec);
  nvs_get_str(n, "codec", codec, &size);
  nvs_get_u32(n, "aac_bps", &aac_bitrate);
  nvs_close(n);
  if (strcmp(codec, "sbc") && strcmp(codec, "aac") && strcmp(codec, "auto"))
    strlcpy(codec, "sbc", sizeof(codec));
  if (aac_bitrate < 64000 || aac_bitrate > 256000)
    aac_bitrate = 256000;
}

static void begin_handover(void) {
  ++volume_generation;
  bt_output_policy_set_mode(BT_OUTPUT_HOLD);
  muted_handover = true;
  quiet_at = 0;
  sync_probe_at = now_ms();
  volume_dirty = true;
}
static void set_pairing(const cJSON *data, uint64_t slave_at) {
  cache_set(&caches[8], data);
  pairing_active =
      data && (num(data, "pair_id") > 0) &&
      (!field(data, "pending") || cJSON_IsTrue(field(data, "pending")));
  uint64_t deadline = time_value(data, "deadline_ms");
  uint64_t remaining = deadline > slave_at ? deadline - slave_at : 0;
  if (remaining > 25000)
    remaining = 25000;
  pairing_deadline = now_ms() + remaining;
}
static void check_format(void) {
  const cJSON *i2s = field(field(active_config.data, "config"), "i2s");
  format_ok = cJSON_IsTrue(field(active_config.data, "active_valid")) &&
              !cJSON_IsTrue(field(active_config.data, "fault")) && i2s &&
              !strcmp(str(i2s, "role"), "slave") &&
              !strcmp(str(i2s, "format"), "philips") &&
              num(i2s, "sample_rate") == CONFIG_OUTPUT_SAMPLE_RATE_HZ &&
              num(i2s, "slot_bits") == 16 && num(i2s, "channels") == 2;
  if (active_config.data && !format_ok)
    strlcpy(inhibit,
            "I2S_FORMAT_MISMATCH: check sample rate / 16-bit stereo Philips",
            sizeof(inhibit));
  else if (format_ok && !strncmp(inhibit, "I2S_FORMAT_MISMATCH", 19))
    inhibit[0] = 0;
}
static void update_config(const cJSON *data) {
  cache_set(&active_config, data);
  check_format();
  const cJSON *c = field(field(data, "config"), "codec");
  const char *preference = str(c, "preference");
  uint32_t bitrate = num(c, "aac_target_bps");
  if (!strcmp(preference, "sbc") || !strcmp(preference, "aac") ||
      !strcmp(preference, "auto"))
    strlcpy(codec, preference, sizeof(codec));
  if (bitrate >= 64000 && bitrate <= 256000)
    aac_bitrate = bitrate;
}
static void update_summary(const cJSON *data) {
  bool was_connected = connected();
  uint32_t old_conn = conn_id;
  cache_set(&caches[0], data);
  ready = cJSON_IsTrue(field(data, "ready"));
  conn_id = num(data, "conn_id");
  if (connected() && (!was_connected || conn_id != old_conn)) {
    cache_set(&battery_cache, NULL);
    last_battery_poll = 0;
    track_sent_conn = 0;
    track_attempt_at = 0;
    cache_set(&track_cache, NULL);
    const char *peer = str(data, "peer");
    if (peer[0] && strcmp(peer, last_peer)) {
      strlcpy(last_peer, peer, sizeof(last_peer));
      persist_settings();
    }
    connect_attempt = 0;
    sync_fault = false;
    gain_zero = false;
    gain_failed = false;
    gain_busy = false;
    volume_busy = false;
    cache_set(&volume_cache, NULL);
    begin_handover();
    next_input = 0;
    caches[1].wanted = true;
    lists[1].cache.wanted = true;
  } else if (!connected() && was_connected) {
    cache_set(&battery_cache, NULL);
    last_battery_poll = 0;
    track_sent_conn = 0;
    cache_set(&track_cache, NULL);
    sync_fault = false;
    gain_zero = false;
    cache_set(&volume_cache, NULL);
    begin_handover();
    next_connect = now_ms() + 1000;
  }
}
static void reset_link(const char *new_boot) {
  if (reconnect_host)
    host_error(reconnect_host, "SLAVE_RESTARTED",
               "Reconnect interrupted by transmitter restart");
  reconnect_host = reconnect_phase = 0;
  if (boot[0] && strcmp(boot, new_boot)) {
    intent_t intent;
    while (xQueueReceive(commands, &intent, 0) == pdTRUE) {
      host_error(intent.host, "SLAVE_RESTARTED",
                 "Queued operation invalidated");
      cJSON_Delete(intent.args);
    }
    while (xQueueReceive(urgent, &intent, 0) == pdTRUE) {
      host_error(intent.host, "SLAVE_RESTARTED",
                 "Pairing operation invalidated");
      cJSON_Delete(intent.args);
    }
  }
  if (connect_host) {
    host_error(connect_host, "SLAVE_RESTARTED",
               "Deferred connection invalidated by transmitter restart");
    connect_host = 0;
  }
  if (stream_host) {
    host_error(stream_host, "SLAVE_RESTARTED",
               "Deferred playback invalidated by transmitter restart");
    stream_host = 0;
  }
  manual_stream = -1;
  target_peer[0] = 0;
  if (ack) {
    host_error(ack->host, "SLAVE_RESTARTED",
               "Transmitter restarted or link lost");
    release_request(ack);
    ack = NULL;
  }
  for (unsigned i = 0; i < PENDING_OPS; ++i)
    if (pending[i]) {
      host_error(pending[i]->host, "SLAVE_RESTARTED",
                 "Operation invalidated by transmitter restart");
      release_request(pending[i]);
      pending[i] = NULL;
    }
  if (flow.active) {
    host_error(flow.host, "SLAVE_RESTARTED",
               "Configuration interrupted; refresh active settings");
    cJSON_Delete(flow.settings);
    flow = (config_flow_t){0};
  }
  for (unsigned i = 0; i < SECTION_COUNT; ++i)
    cache_set(&caches[i], NULL);
  for (unsigned i = 0; i < 2; ++i) {
    cache_set(&lists[i].cache, NULL);
    cJSON_Delete(lists[i].building);
    lists[i].building = NULL;
    lists[i].paging = false;
    lists[i].cache.wanted = true;
  }
  cache_set(&active_config, NULL);
  cache_set(&volume_cache, NULL);
  cache_set(&track_cache, NULL);
  has_track = has_metadata = false;
  cache_set(&battery_cache, NULL);
  has_battery = false;
  last_battery_poll = 0;
  track_sent_conn = 0;
  track_attempt_at = 0;
  strlcpy(boot, new_boot, sizeof(boot));
  ready = false;
  pairing_active = false;
  conn_id = 0;
  last_seq = 0;
  has_volume = false;
  sync_fault = false;
  gain_zero = false;
  gain_failed = false;
  gain_busy = volume_busy = false;
  boot_sync = true;
#ifdef CONFIG_PRODUCT_ANYPLAY_CUBE
  identity_attempted = false;
#endif
  last_status = 0;
  next_connect = now_ms() + 1000;
  begin_handover();
  slave_clock = slave_clock_at = 0;
}

static void finish_request(request_t *r, bool ok, const cJSON *result,
                           const cJSON *error);
static bool send_request(request_t *r) {
  if (!r)
    return false;
  if (strcmp(r->cmd, "system.hello") && (!online || !boot[0] || next_id == 0)) {
    finish_request(r, false, NULL, NULL);
    return false;
  }
  r->id = !strcmp(r->cmd, "system.hello") ? 0 : next_id++;
  cJSON *j = cJSON_CreateObject();
  cJSON_AddNumberToObject(j, "v", 1);
  cJSON_AddStringToObject(j, "type", "cmd");
  cJSON_AddNumberToObject(j, "id", r->id);
  if (r->id)
    cJSON_AddStringToObject(j, "boot", boot);
  cJSON_AddStringToObject(j, "cmd", r->cmd);
  cJSON_AddItemToObject(j, "args", cJSON_Duplicate(r->args, true));
  char *json = cJSON_PrintUnformatted(j);
  cJSON_Delete(j);
  if (json) {
    r->wire_len = uart_frame_encode((const uint8_t *)json, strlen(json),
                                    r->wire, sizeof(r->wire));
    free(json);
  }
  if (!r->wire_len) {
    cJSON *e = error_json("PAYLOAD_TOO_LARGE", "Cannot encode UART request");
    finish_request(r, false, NULL, e);
    cJSON_Delete(e);
    return false;
  }
  uart_write_bytes(CONTROL_UART, r->wire, r->wire_len);
  r->sent_at = now_ms();
  ack = r;
  return true;
}

static void list_response(request_t *r, bool ok, const cJSON *data) {
  list_t *list = &lists[r->index];
  if (!ok || !cJSON_IsArray(field(data, "items"))) {
    list->paging = false;
    cJSON_Delete(list->building);
    list->building = NULL;
    list->cache.wanted = false;
    return;
  }
  if (!list->building)
    list->building = cJSON_CreateArray();
  const cJSON *item;
  cJSON_ArrayForEach(item, field(data, "items")) {
    if (cJSON_GetArraySize(list->building) < 32)
      cJSON_AddItemToArray(list->building, cJSON_Duplicate(item, true));
  }
  list->snapshot = num(data, "snapshot");
  const cJSON *offset = field(data, "next_offset");
  if (cJSON_IsNumber(offset) && offset->valuedouble > list->offset &&
      offset->valuedouble < 32) {
    list->offset = (uint32_t)offset->valuedouble;
    list->paging = true;
  } else {
    cJSON *j = cJSON_CreateObject();
    cJSON_AddItemToObject(j, "items", list->building);
    list->building = NULL;
    cJSON_AddBoolToObject(j, "truncated",
                          cJSON_IsTrue(field(data, "truncated")));
    cache_set(&list->cache, j);
    cJSON_Delete(j);
    list->paging = false;
  }
}
static void flow_fail(const cJSON *error) {
  cJSON *fallback =
      error ? NULL
            : error_json(
                  "CONFIG_FAILED",
                  "Configuration did not complete; inspect active/saved state");
  host_state(flow.host, "failed", NULL, error ? error : fallback);
  cJSON_Delete(fallback);
  cJSON_Delete(flow.settings);
  flow = (config_flow_t){0};
  active_config.wanted = true;
}
static void commit_local_settings(const cJSON *settings) {
  const cJSON *v;
  if (cJSON_IsBool(v = field(settings, "auto_connect")))
    auto_connect = cJSON_IsTrue(v);
  if (cJSON_IsBool(v = field(settings, "volume_sync")) &&
      volume_sync != cJSON_IsTrue(v)) {
    volume_sync = cJSON_IsTrue(v);
    sync_fault = false;
    begin_handover();
  }
  if (cJSON_IsString(v = field(settings, "codec")))
    strlcpy(codec, v->valuestring, sizeof(codec));
  if (cJSON_IsNumber(v = field(settings, "aac_bitrate")))
    aac_bitrate = (uint32_t)v->valuedouble;
}
static esp_err_t save_local_settings(const cJSON *settings) {
  bool previous = __atomic_load_n(&keep_awake, __ATOMIC_ACQUIRE);
  const cJSON *value = field(settings, "keep_awake");
  bool awake = cJSON_IsBool(value) ? cJSON_IsTrue(value) : previous;
  commit_local_settings(settings);
  esp_err_t err = persist_settings_with_awake(awake);
  if (err == ESP_OK &&
      __atomic_exchange_n(&keep_awake, awake, __ATOMIC_ACQ_REL) != awake)
    __atomic_add_fetch(&play_epoch, 1, __ATOMIC_RELEASE);
  return err;
}
static void volume_failed(const char *reason) {
  sync_fault = true;
  volume_busy = false;
  strlcpy(volume_reason, reason, sizeof(volume_reason));
  begin_handover();
}
static void input_failed(void) {
  static const uint32_t delays[] = {1000, 2000, 5000};
  input_fault = true;
  if (input_retries < 3)
    next_input = now_ms() + delays[input_retries];
  else {
    strlcpy(inhibit, "I2S_INPUT_STALLED: check wiring / source, then Retry",
            sizeof(inhibit));
    next_input = 0;
  }
}
static void finish_request(request_t *r, bool ok, const cJSON *result,
                           const cJSON *error) {
  if (r->purpose == RECONNECT && !reconnect_host) {
    release_request(r);
    return;
  }
  if ((!strncmp(r->cmd, "stream.", 7) || r->purpose == VOLUME ||
       r->purpose == GAIN || r->purpose == TRACK || r->purpose == BATTERY) &&
      r->conn != conn_id) {
    host_error(r->host, "CONNECTION_CHANGED",
               "Result belongs to an earlier Bluetooth connection");
    if (r->purpose == RECONNECT) {
      host_error(reconnect_host, "CONNECTION_CHANGED",
                 "Reconnect connection changed");
      reconnect_host = reconnect_phase = 0;
      strlcpy(inhibit, "RECONNECT_FAILED", sizeof(inhibit));
    }
    release_request(r);
    return;
  }
  const char *code = str(error, "code");
  /* Clear a recovered command's own failure only after confirmed completion.
   * Successful background polling must not hide another operation's error. */
  size_t command_length = strlen(r->cmd);
  if (ok && !strncmp(last_error, r->cmd, command_length) &&
      last_error[command_length] == ':' &&
      last_error[command_length + 1] == ' ')
    last_error[0] = 0;
  if (!ok) {
    snprintf(last_error, sizeof(last_error), "%s: %s", r->cmd,
             code[0] ? code : "UART_UNCERTAIN");
    if (!strcmp(code, "AUTH_FAILED") || !strcmp(code, "PAIR_EXPIRED") ||
        !strcmp(code, "CODEC_MISMATCH") || !strcmp(code, "FORMAT_MISMATCH") ||
        !strcmp(code, "I2S_MISMATCH") || !strcmp(code, "I2S_FORMAT_MISMATCH"))
      strlcpy(inhibit, code, sizeof(inhibit));
  }
  if (r->purpose == LIST)
    list_response(r, ok, result);
  if (r->purpose == TRACK && ok && connected()) {
    track_sent_generation = r->track_generation;
    track_sent_conn = r->conn;
    cache_set(&track_cache, result);
  }
  if (r->purpose == POLL && ok && r->index >= 0 && r->index < SECTION_COUNT) {
    if (r->index == 0)
      update_summary(result);
    else if (r->index == 8)
      set_pairing(result, time_value(result, "captured_ms"));
    else
      cache_set(&caches[r->index], result);
  }
  if (r->purpose == CONFIG_READ && ok)
    update_config(result);
  if (r->purpose == GAIN) {
    gain_busy = false;
    gain_zero = ok;
    gain_failed = !ok;
    if (!ok) {
      volume_failed("transmitter_gain_control_failed");
      strlcpy(inhibit, "GAIN_CONTROL_FAILED: check transmitter firmware",
              sizeof(inhibit));
    }
  }
  if (r->purpose == VOLUME) {
    volume_busy = false;
    if (ok && r->conn == conn_id && connected()) {
      cache_set(&volume_cache, result);
      /* A newer AirPlay change remains dirty; speaker buttons do not. */
      if (volume_sync && !sync_fault && gain_zero &&
          r->volume_generation == volume_generation &&
          r->requested_mdb == __atomic_load_n(&airplay_mdb, __ATOMIC_RELAXED)) {
        volume_dirty = false;
        muted_handover = false;
        quiet_at = 0;
        bt_output_policy_set_mode(BT_OUTPUT_PHYSICAL);
        strlcpy(volume_reason, "speaker_absolute_volume",
                sizeof(volume_reason));
      }
    } else if (r->conn == conn_id)
      volume_failed(code[0] ? code : "absolute_volume_unconfirmed");
  }
  if (!strcmp(r->cmd, "bt.volume.get") && ok &&
      num(result, "conn_id") == conn_id)
    cache_set(&volume_cache, result);
  if (r->purpose == BATTERY && ok)
    update_battery(result);
  if (!strcmp(r->cmd, "bt.connect") && !ok) {
    static const uint32_t delays[] = {1000, 2000, 5000, 10000, 30000};
    unsigned n = connect_attempt < 5 ? connect_attempt++ : 4;
    next_connect = now_ms() + delays[n];
    caches[0].wanted = true;
  }
  if (!strcmp(r->cmd, "bt.connect") && (ok || !auto_connect))
    target_peer[0] = 0;
  if (!strcmp(r->cmd, "stream.start") || !strcmp(r->cmd, "stream.stop") ||
      !strcmp(r->cmd, "bt.disconnect"))
    caches[0].wanted = true;
  if (!strcmp(r->cmd, "stream.start") && !ok && strcmp(code, "BUSY")) {
    input_failed();
  }
  if (!strcmp(r->cmd, "bt.bond.remove") && ok) {
    lists[1].cache.wanted = true;
    if (!strcmp(str(r->args, "address"), last_peer)) {
      last_peer[0] = 0;
      persist_settings();
    }
  }
  if (r->purpose == RECONNECT) {
    if (!ok) {
      host_error(reconnect_host, code[0] ? code : "UART_UNCERTAIN",
                 "Reconnect failed; inspect Bluetooth state");
      reconnect_host = reconnect_phase = 0;
      strlcpy(inhibit, "RECONNECT_FAILED", sizeof(inhibit));
    } else if (r->index == 3) {
      update_summary(result);
      reconnect_phase =
          !strcmp(str(caches[0].data, "bt_state"), "disconnected") ? 4 : 3;
      reconnect_poll_at = now_ms() + 200;
    } else if (r->index == 4) {
      host_state(reconnect_host, "done", result, NULL);
      reconnect_host = reconnect_phase = 0;
    } else {
      reconnect_phase = r->index + 1;
    }
    release_request(r);
    return;
  }
  if (r->purpose == CONFIG_FLOW) {
    if (!ok)
      flow_fail(error);
    else if (flow.active) {
      if (r->index == 2) {
        /* A name update must not apply another client's pending settings. */
        if (flow.identity &&
            !cJSON_Compare(field(result, "config"),
                           field(active_config.data, "config"), true)) {
          flow_fail(NULL);
          release_request(r);
          return;
        }
        flow.revision = num(result, "revision");
        flow.step = 3;
      } else if (r->index == 3) {
        flow.revision = num(result, "revision");
        flow.step = 4;
      } else if (r->index == 4)
        flow.step = 5;
      else if (r->index == 5) {
        update_config(result);
        const cJSON *name = field(flow.settings, "device_name");
        if (name && strcmp(str(field(result, "config"), "device_name"),
                           name->valuestring)) {
          flow_fail(NULL);
          release_request(r);
          return;
        }
        flow.revision = num(result, "revision");
        flow.step = 6;
      } else if (r->index == 6)
        flow.step = 7;
      else if (r->index == 7) {
        const cJSON *expected_codec = field(flow.settings, "codec");
        const cJSON *expected_rate = field(flow.settings, "aac_bitrate");
        const cJSON *expected_name = field(flow.settings, "device_name");
        const cJSON *c = field(field(result, "config"), "codec");
        bool verified =
            (!expected_codec ||
             !strcmp(str(c, "preference"), expected_codec->valuestring)) &&
            (!expected_rate || num(c, "aac_target_bps") ==
                                   (uint32_t)expected_rate->valuedouble) &&
            (!expected_name ||
             !strcmp(str(field(result, "config"), "device_name"),
                     expected_name->valuestring));
        if (!verified)
          flow_fail(NULL);
        else {
          esp_err_t e = ESP_OK;
          if (!flow.identity) {
            e = save_local_settings(flow.settings);
          } else {
            ESP_LOGI(TAG, "Transmitter name applied and saved: %s",
                     expected_name->valuestring);
          }
          if (e == ESP_OK) {
            cJSON *s = settings_json();
            host_state(flow.host, "done", s, NULL);
            cJSON_Delete(s);
          } else
            host_error(flow.host, "NVS_ERROR", esp_err_to_name(e));
          cJSON_Delete(flow.settings);
          flow = (config_flow_t){0};
          next_connect = now_ms() + 1000;
        }
      }
    }
  } else if (r->host) {
    cJSON *fallback =
        (!ok && !error)
            ? error_json("UART_UNCERTAIN",
                         "No confirmed response; inspect state before retry")
            : NULL;
    host_state(r->host, ok ? "done" : "failed", result,
               error ? error : fallback);
    cJSON_Delete(fallback);
  }
  release_request(r);
}

static void complete_pending(unsigned slot, bool ok, const cJSON *result,
                             const cJSON *error) {
  request_t *r = pending[slot];
  if (!r)
    return;
  pending[slot] = NULL;
  finish_request(r, ok, result, error);
}
static void hello_response(request_t *r, const cJSON *data, const char *token) {
  if (strcmp(boot, token)) {
    reset_link(token);
    inhibit[0] = 0;
  }
  online = true;
  cache_set(&hello_cache, data);
  ready = cJSON_IsTrue(field(data, "ready"));
  strlcpy(protocol, str(data, "protocol"), sizeof(protocol));
  next_id = num(data, "next_id");
  has_volume = has_track = has_metadata = has_battery = false;
  has_factory_reset = false;
  const cJSON *f;
  cJSON_ArrayForEach(f, field(data, "features")) if (cJSON_IsString(f)) {
    if (!strcmp(f->valuestring, "avrcp_absolute_volume"))
      has_volume = true;
    if (!strcmp(f->valuestring, "avrcp_playback_position"))
      has_track = true;
    if (!strcmp(f->valuestring, "avrcp_metadata"))
      has_metadata = true;
    if (!strcmp(f->valuestring, "avrcp_battery"))
      has_battery = true;
    if (!strcmp(f->valuestring, "factory_reset"))
      has_factory_reset = true;
  }
  track_sent_conn = 0;
  track_attempt_at = 0;
  cache_set(&battery_cache, NULL);
  last_battery_poll = 0;
  boot_sync = true;
  last_status = 0;
  caches[0].wanted = true;
  caches[1].wanted = true;
  active_config.wanted = true;
  lists[1].cache.wanted = true;
  caches[8].wanted = true;
  if (!next_id)
    strlcpy(inhibit, "UART_ID_EXHAUSTED: restart transmitter", sizeof(inhibit));
  release_request(r);
}
static void process_message(const cJSON *root) {
  if (!cJSON_IsObject(root) || num(root, "v") != 1)
    return;
  const char *token = str(root, "boot");
  if (strlen(token) != 16)
    return;
  const char *type = str(root, "type");
  const cJSON *data = field(root, "data");
  uint64_t captured = !strcmp(type, "evt") ? time_value(root, "at_ms")
                                           : time_value(data, "captured_ms");
  if (!strcmp(token, boot) && captured >= slave_clock && captured) {
    slave_clock = captured;
    slave_clock_at = now_ms();
  }
  if (!strcmp(type, "rsp")) {
    if (!ack || num(root, "id") != ack->id ||
        strcmp(str(root, "cmd"), ack->cmd))
      return;
    request_t *r = ack;
    const char *phase = str(root, "phase");
    if (strcmp(phase, "accepted") && strcmp(phase, "done") &&
        strcmp(phase, "error"))
      return;
    ack = NULL;
    last_rx = now_ms();
    if (!strcmp(r->cmd, "system.hello") && !strcmp(phase, "done")) {
      hello_response(r, data, token);
      return;
    }
    if (strcmp(token, boot)) {
      host_error(r->host, "STALE_BOOT", "Transmitter boot changed");
      release_request(r);
      reset_link(token);
      online = false;
      return;
    }
    online = true;
    if (!strcmp(phase, "accepted")) {
      r->op = num(data, "op_id");
      r->deadline = now_ms() + num(data, "timeout_ms") + 250;
      if (!r->op || num(data, "timeout_ms") > 65000) {
        finish_request(r, false, NULL, NULL);
        return;
      }
      for (unsigned i = 0; i < PENDING_OPS; ++i)
        if (!pending[i]) {
          pending[i] = r;
          if (r->host && r->purpose != CONFIG_FLOW)
            host_state(r->host, "accepted", data, NULL);
          return;
        }
      finish_request(r, false, NULL, NULL);
      return;
    }
    bool ok = !strcmp(phase, "done");
    if (r->purpose == RECOVER) {
      unsigned slot = r->index;
      if (slot < PENDING_OPS && pending[slot] &&
          pending[slot]->op == num(r->args, "op_id")) {
        const char *state = str(data, "state");
        if (ok && !strcmp(state, "pending"))
          pending[slot]->deadline = now_ms() + 1000;
        else if (ok && (!strcmp(state, "done") || !strcmp(state, "failed")))
          complete_pending(slot, !strcmp(state, "done"), field(data, "result"),
                           field(data, "error"));
        else
          complete_pending(slot, false, NULL, field(root, "error"));
      }
      release_request(r);
      return;
    }
    if (!ok && !strcmp(str(field(root, "error"), "code"), "STALE_BOOT")) {
      finish_request(r, false, NULL, field(root, "error"));
      online = false;
      last_hello = 0;
      return;
    }
    finish_request(r, ok, data, field(root, "error"));
    return;
  }
  if (strcmp(type, "evt"))
    return;
  if (boot[0] && strcmp(token, boot)) {
    reset_link(token);
    online = false;
    last_hello = 0;
    return;
  }
  /* Events alone do not replace the explicit handshake / next-ID recovery. */
  if (!online)
    return;
  last_rx = now_ms();
  uint32_t seq = num(root, "seq");
  if (last_seq && seq != last_seq + 1) {
    caches[0].wanted = caches[8].wanted = true;
    for (unsigned i = 0; i < PENDING_OPS; ++i)
      if (pending[i])
        pending[i]->deadline = now_ms();
  }
  last_seq = seq;
  const char *event = str(root, "event");
  if (!strcmp(event, "op.complete")) {
    for (unsigned i = 0; i < PENDING_OPS; ++i)
      if (pending[i] && pending[i]->op == num(data, "op_id") &&
          pending[i]->id == num(data, "request_id") &&
          !strcmp(pending[i]->cmd, str(data, "cmd"))) {
        complete_pending(i, cJSON_IsTrue(field(data, "ok")),
                         field(data, "result"), field(data, "error"));
        break;
      }
  } else if (!strcmp(event, "bt.pair.request"))
    set_pairing(data, time_value(root, "at_ms"));
  else if (!strcmp(event, "bt.pair.result")) {
    pairing_active = false;
    cache_set(&caches[8], NULL);
    lists[1].cache.wanted = true;
    if (!cJSON_IsTrue(field(data, "ok"))) {
      const char *code = str(field(data, "error"), "code");
      strlcpy(inhibit, code[0] ? code : "AUTH_FAILED", sizeof(inhibit));
    }
  } else if (!strcmp(event, "bt.volume.changed")) {
    if (num(data, "conn_id") == conn_id) {
      /* SET replies and unchanged polls are not new user volume requests. */
      if (!strcmp(str(data, "reason"), "notification") && !volume_busy &&
          cJSON_IsNumber(field(volume_cache.data, "reported_volume")) &&
          num(data, "reported_volume") !=
              num(volume_cache.data, "reported_volume"))
        night_mode_user_volume_changed();
      cache_set(&volume_cache, data);
    }
  } else if (!strcmp(event, "bt.battery.changed")) {
    update_battery(data);
  } else if (!strcmp(event, "bt.scan.finished")) {
    lists[0].cache.wanted = true;
    caches[0].wanted = true;
  } else if (!strcmp(event, "bt.state")) {
    /* Patch only fields present in the event, then fetch a full snapshot. */
    cJSON *summary = caches[0].data ? cJSON_Duplicate(caches[0].data, true)
                                    : cJSON_CreateObject();
    replace(summary, "bt_state", cJSON_CreateString(str(data, "state")));
    replace(summary, "peer", cJSON_Duplicate(field(data, "peer"), true));
    /* Do not carry a previous peer's friendly name into a new connection. */
    replace(summary, "peer_name",
            field(data, "peer_name")
                ? cJSON_Duplicate(field(data, "peer_name"), true)
                : cJSON_CreateNull());
    replace(summary, "conn_id", cJSON_CreateNumber(num(data, "conn_id")));
    update_summary(summary);
    cJSON_Delete(summary);
    caches[0].wanted = true;
  } else if (!strcmp(event, "stream.state")) {
    if (caches[0].data)
      replace(caches[0].data, "stream_state",
              cJSON_CreateString(str(data, "state")));
    caches[0].wanted = true;
    caches[1].wanted = true;
  } else if (!strcmp(event, "audio.input.stalled")) {
    input_failed();
  } else if (!strcmp(event, "bt.codec"))
    caches[1].wanted = true;
  else if (!strcmp(event, "config.changed"))
    active_config.wanted = true;
  else if (!strcmp(event, "system.ready")) {
    ready = cJSON_IsTrue(field(data, "ready"));
    caches[0].wanted = true;
  }
}

static void rx_worker(void *unused) {
  (void)unused;
  uart_frame_rx_t parser = {0};
  uint8_t bytes[128];
  char json[UART_FRAME_MAX_JSON + 1];
  for (;;) {
    uart_event_t event;
    while (xQueueReceive(uart_events, &event, 0) == pdTRUE) {
      if (event.type == UART_FIFO_OVF || event.type == UART_BUFFER_FULL) {
        uart_flush_input(CONTROL_UART);
        uart_frame_resync(&parser);
        __atomic_add_fetch(&frame_errors, 1, __ATOMIC_RELAXED);
      } else if (event.type == UART_FRAME_ERR ||
                 event.type == UART_PARITY_ERR || event.type == UART_BREAK)
        uart_frame_resync(&parser);
    }
    int count =
        uart_read_bytes(CONTROL_UART, bytes, sizeof(bytes), pdMS_TO_TICKS(20));
    uint64_t at = now_ms();
    if (count <= 0) {
      if (uart_frame_tick(&parser, at) == UART_FRAME_TIMEOUT)
        __atomic_add_fetch(&frame_errors, 1, __ATOMIC_RELAXED);
      continue;
    }
    for (int i = 0; i < count; ++i) {
      size_t length;
      uart_frame_result_t r =
          uart_frame_feed(&parser, bytes[i], at, json, sizeof(json), &length);
      if (r != UART_FRAME_NONE && r != UART_FRAME_READY)
        __atomic_add_fetch(&frame_errors, 1, __ATOMIC_RELAXED);
      if (r != UART_FRAME_READY)
        continue;
      cJSON *j = cJSON_ParseWithLength(json, length + 1);
      if (j && xQueueSend(incoming, &j, 0) == pdTRUE)
        continue;
      cJSON_Delete(j);
      __atomic_add_fetch(&rx_dropped, 1, __ATOMIC_RELAXED);
    }
  }
}

static void process_intent(intent_t *intent) {
  const char *action = intent->action;
  cJSON *args = intent->args;
  if (!strcmp(action, "system.factory_reset")) {
    if (!online || !ready || !has_factory_reset) {
      host_error(intent->host, "NOT_SUPPORTED",
                 "Factory reset requires an online compatible transmitter");
    } else if (factory_resetting) {
      host_error(intent->host, "BUSY", "Factory reset is active");
    } else {
      factory_resetting = true;
      factory_host = intent->host;
      if (flow.active)
        flow_fail(NULL);
      if (reconnect_host)
        host_error(reconnect_host, "CANCELLED", "Factory reset requested");
      reconnect_host = reconnect_phase = 0;
      manual_disconnect = true;
      manual_stream = 0;
      target_peer[0] = 0;
      begin_handover();
      host_state(intent->host, "accepted", NULL, NULL);
    }
    cJSON_Delete(args);
    return;
  }
  if (factory_resetting) {
    host_error(intent->host, "BUSY", "Factory reset is active");
    cJSON_Delete(args);
    return;
  }
  bool reconnect = !strcmp(action, "reconnect_last");
  bool toggle_awake = !strcmp(action, "keep_awake.toggle");
#ifdef CONFIG_PRODUCT_ANYPLAY_CUBE
  if ((reconnect || toggle_awake || !strcmp(action, "bt.disconnect")) &&
      cube_calibration_active()) {
    host_error(intent->host, "BUSY", "Audio calibration is active");
    cJSON_Delete(args);
    return;
  }
#endif
  if (reconnect_host) {
    if (!strcmp(action, "bt.disconnect")) {
      host_error(reconnect_host, "CANCELLED",
                 "Reconnect cancelled by manual disconnect");
      reconnect_host = reconnect_phase = 0;
    } else {
      host_error(intent->host, "BUSY", "Reconnect is in progress");
      cJSON_Delete(args);
      return;
    }
  }
  if (toggle_awake) {
    if (flow.active || pairing_active) {
      host_error(intent->host, "BUSY",
                 "Bluetooth configuration or pairing is active");
    } else {
      cJSON *settings = cJSON_CreateObject();
      if (!settings)
        host_error(intent->host, "NO_MEMORY", "Unable to toggle keep awake");
      else {
        cJSON_AddBoolToObject(settings, "keep_awake",
                              !__atomic_load_n(&keep_awake, __ATOMIC_ACQUIRE));
        esp_err_t err = save_local_settings(settings);
        cJSON_Delete(settings);
        if (err == ESP_OK) {
          settings = settings_json();
          host_state(intent->host, "done", settings, NULL);
          cJSON_Delete(settings);
        } else
          host_error(intent->host, "NVS_ERROR", esp_err_to_name(err));
      }
    }
    cJSON_Delete(args);
    return;
  }
  if (!strcmp(action, "retry")) {
    inhibit[0] = 0;
    input_fault = false;
    input_retries = 0;
    next_input = 0;
    next_connect = 0;
    sync_fault = false;
    gain_failed = false;
    volume_dirty = true;
    manual_stream = -1;
    host_state(intent->host, "done", NULL, NULL);
    cJSON_Delete(args);
    return;
  }
  if (!strcmp(action, "settings.set")) {
    if (flow.active) {
      host_error(intent->host, "BUSY", "Configuration already in progress");
      cJSON_Delete(args);
      return;
    }
    const cJSON *c = field(args, "codec"), *b = field(args, "aac_bitrate");
    const cJSON *current = field(field(active_config.data, "config"), "codec");
    bool remote =
        (c && strcmp(c->valuestring, str(current, "preference"))) ||
        (b && (uint32_t)b->valuedouble != num(current, "aac_target_bps"));
    if (!remote) {
      esp_err_t e = save_local_settings(args);
      if (e == ESP_OK) {
        cJSON *j = settings_json();
        host_state(intent->host, "done", j, NULL);
        cJSON_Delete(j);
      } else
        host_error(intent->host, "NVS_ERROR", esp_err_to_name(e));
      cJSON_Delete(args);
      return;
    }
    if (!online || !ready) {
      host_error(intent->host, "OFFLINE",
                 "Transmitter must be online to configure codec");
      cJSON_Delete(args);
      return;
    }
    flow =
        (config_flow_t){.active = true, .host = intent->host, .settings = args};
    host_state(intent->host, "accepted", NULL, NULL);
    begin_handover();
    return;
  }
  /* Authentication and application OTA must work before Bluetooth is ready. */
  if (online && (!strncmp(action, "cloud.", 6) || !strncmp(action, "ota.", 4))) {
    send_request(make_request(action, args, NORMAL, 0, intent->host));
    return;
  }
  if (!online || !ready || boot_sync) {
    host_error(intent->host, "OFFLINE",
               "Waiting for transmitter handshake and format check");
    cJSON_Delete(args);
    return;
  }
  if (flow.active && strcmp(action, "bt.pair.reply")) {
    host_error(intent->host, "BUSY", "Configuration in progress");
    cJSON_Delete(args);
    return;
  }
  if (reconnect) {
    if (pairing_active || any_pending() || request_exists("bt.connect") ||
        request_exists("bt.disconnect") || request_exists("stream.start") ||
        request_exists("stream.stop")) {
      host_error(intent->host, "BUSY", "Bluetooth operation is active");
    } else if (!last_peer[0]) {
      host_error(intent->host, "NO_LAST_PEER", "No previous speaker is saved");
    } else {
      strlcpy(reconnect_peer, last_peer, sizeof(reconnect_peer));
      target_peer[0] = 0;
      manual_disconnect = false;
      manual_stream = -1;
      inhibit[0] = 0;
      reconnect_host = intent->host;
      reconnect_phase = 1;
      reconnect_poll_at = 0;
      reconnect_deadline = now_ms() + 60000;
      begin_handover();
      host_state(intent->host, "accepted", NULL, NULL);
    }
    cJSON_Delete(args);
    return;
  }
  if (!strcmp(action, "bt.pair.reply")) {
    const char *pair_boot = str(args, "boot");
    if (!pairing_active || now_ms() >= pairing_deadline ||
        num(args, "pair_id") != num(caches[8].data, "pair_id") ||
        (pair_boot[0] && strcmp(pair_boot, boot))) {
      host_error(intent->host, "PAIR_EXPIRED",
                 "Pairing request expired or transmitter restarted");
      cJSON_Delete(args);
      return;
    }
    cJSON_DeleteItemFromObjectCaseSensitive(args, "boot");
  } else if (!strcmp(action, "bt.disconnect")) {
    if (connect_host) {
      host_error(connect_host, "CANCELLED",
                 "Connection cancelled by manual disconnect");
      connect_host = 0;
    }
    if (stream_host) {
      host_error(stream_host, "CANCELLED",
                 "Playback cancelled by manual disconnect");
      stream_host = 0;
    }
    manual_disconnect = true;
    target_peer[0] = 0;
    manual_stream = -1;
    begin_handover();
  } else if (!strcmp(action, "bt.connect")) {
    manual_disconnect = false;
    inhibit[0] = 0;
    input_retries = 0;
    input_fault = false;
    next_connect = 0;
    strlcpy(target_peer, str(args, "address"), sizeof(target_peer));
    if (strcmp(str(caches[0].data, "bt_state"), "disconnected") &&
        strcmp(target_peer, str(caches[0].data, "peer"))) {
      /* The target is retained; disconnect completes before the new connect. */
      if (connect_host)
        host_error(connect_host, "CANCELLED", "A newer target was selected");
      connect_host = intent->host;
      host_state(intent->host, "accepted", NULL, NULL);
      cJSON_Delete(args);
      send_request(make_request("bt.disconnect", NULL, NORMAL, 0, 0));
      return;
    }
  } else if (!strcmp(action, "stream.start")) {
    if (!connected() || !format_ok || !output_healthy(now_ms())) {
      host_error(intent->host, "INVALID_STATE",
                 "Connect a speaker and verify active I2S output first");
      cJSON_Delete(args);
      return;
    }
    if (stream_host)
      host_error(stream_host, "CANCELLED",
                 "A newer playback intent was selected");
    stream_host = intent->host;
    manual_stream = 1;
    inhibit[0] = 0;
    input_fault = false;
    input_retries = 0;
    /* The coordinator checks I2S and waits for an outstanding stop/start. */
    host_state(intent->host, "accepted", NULL, NULL);
    cJSON_Delete(args);
    return;
  } else if (!strcmp(action, "stream.stop")) {
    if (!connected()) {
      host_state(intent->host, "done", NULL, NULL);
      cJSON_Delete(args);
      return;
    }
    if (stream_host)
      host_error(stream_host, "CANCELLED",
                 "A newer playback intent was selected");
    stream_host = intent->host;
    manual_stream = 0;
    host_state(intent->host, "accepted", NULL, NULL);
    cJSON_Delete(args);
    return;
  }
  send_request(make_request(action, args, NORMAL, 0, intent->host));
}

static bool flow_step(void) {
  if (!flow.active)
    return false;
  if (any_pending())
    return true;
  cJSON *args = NULL;
  const char *cmd = NULL;
  int step = flow.step;
  if (step == 0) {
    if (connected() ||
        strcmp(str(caches[0].data, "bt_state"), "disconnected")) {
      cmd = "bt.disconnect";
      args = cJSON_CreateObject();
      flow.step = 1;
    } else
      flow.step = 2;
  } else if (step == 1) {
    /* Explicit refresh before mutating a potentially stale configuration. */
    cmd = "status.get";
    args = one_string("section", "summary");
    if (!connected() &&
        !strcmp(str(caches[0].data, "bt_state"), "disconnected"))
      flow.step = 2;
    return send_request(make_request(cmd, args, POLL, 0, 0)), true;
  } else if (step == 2) {
    cmd = "config.get";
    args = one_string("view", "staged");
  } else if (step == 3) {
    cmd = "config.set";
    args = one_number("expected_revision", flow.revision);
    cJSON *patch = cJSON_AddObjectToObject(args, "patch"),
          *c = cJSON_AddObjectToObject(patch, "codec");
    const cJSON *v;
    if ((v = field(flow.settings, "codec")))
      cJSON_AddItemToObject(c, "preference", cJSON_Duplicate(v, true));
    if ((v = field(flow.settings, "aac_bitrate")))
      cJSON_AddItemToObject(c, "aac_target_bps", cJSON_Duplicate(v, true));
    if ((v = field(flow.settings, "device_name")))
      cJSON_AddItemToObject(patch, "device_name", cJSON_Duplicate(v, true));
  } else if (step == 4) {
    cmd = "config.apply";
    args = one_number("expected_revision", flow.revision);
  } else if (step == 5) {
    cmd = "config.get";
    args = one_string("view", "active");
  } else if (step == 6) {
    cmd = "config.save";
    args = one_number("expected_revision", flow.revision);
  } else if (step == 7) {
    cmd = "config.get";
    args = one_string("view", "saved");
  }
  if (cmd)
    send_request(make_request(cmd, args, CONFIG_FLOW, step, 0));
  return true;
}

#ifdef CONFIG_PRODUCT_ANYPLAY_CUBE
static bool sync_source_identity(void) {
  if (identity_attempted || !source_name[0] || !active_config.data)
    return false;
  if (!strcmp(str(field(active_config.data, "config"), "device_name"),
              source_name)) {
    identity_attempted = true;
    return false;
  }
  cJSON *settings = one_string("device_name", source_name);
  if (!settings)
    return false;
  identity_attempted = true;
  flow =
      (config_flow_t){.active = true, .identity = true, .settings = settings};
  begin_handover();
  return true;
}
#endif

static bool handle_volume(uint64_t at) {
  int32_t mdb = __atomic_load_n(&airplay_mdb, __ATOMIC_RELAXED);
  if (mdb != last_airplay_mdb) {
    last_airplay_mdb = mdb;
    volume_changed_at = at;
    volume_dirty = true;
  }
  uint8_t night_cap = night_mode_limit_steps(127, 127);
  unsigned reported = num(volume_cache.data, "reported_volume");
  bool over_limit =
      cJSON_IsNumber(field(volume_cache.data, "reported_volume")) &&
      reported > night_cap && reported <= 127;
  if (over_limit && !volume_busy)
    volume_dirty = true;
  bool supported =
      online && ready && volume_sync && connected() && has_volume &&
      !sync_fault &&
      cJSON_IsTrue(field(volume_cache.data, "avrcp_connected")) &&
      cJSON_IsTrue(field(volume_cache.data, "absolute_volume_supported")) &&
      !cJSON_IsTrue(field(volume_cache.data, "timed_out"));
  /* Availability can change after the gain policy has entered software mode.
   * Refreshing the explanation must not restart a handover or its fade. */
  if (!supported) {
    if (!volume_sync)
      strlcpy(volume_reason, "sync_disabled", sizeof(volume_reason));
    else if (!online)
      strlcpy(volume_reason, "transmitter_offline", sizeof(volume_reason));
    else if (!ready)
      strlcpy(volume_reason, "transmitter_not_ready", sizeof(volume_reason));
    else if (!connected())
      strlcpy(volume_reason, "speaker_disconnected", sizeof(volume_reason));
    else if (!has_volume)
      strlcpy(volume_reason, "older_transmitter_firmware",
              sizeof(volume_reason));
    else if (!sync_fault)
      strlcpy(volume_reason, "absolute_volume_unsupported",
              sizeof(volume_reason));
  }
  if (!supported && bt_output_policy_get_mode() == BT_OUTPUT_PHYSICAL)
    begin_handover();
  if (muted_handover) {
    if (!bt_output_policy_is_quiet())
      return false;
    if (!quiet_at)
      quiet_at = at;
    if (at - quiet_at < 50)
      return false;
    /* Allow capability discovery, then deterministically release digital
     * fallback. */
    if (!supported) {
      bool probing = volume_sync && connected() && has_volume && !sync_fault &&
                     at - sync_probe_at < 2500;
      if (probing)
        return false;
      bt_output_policy_set_mode(BT_OUTPUT_SOFTWARE);
      muted_handover = false;
      return false;
    }
  } else if (supported && bt_output_policy_get_mode() == BT_OUTPUT_SOFTWARE) {
    begin_handover();
    return false;
  }
  if (!supported || flow.active || !volume_dirty || volume_busy ||
      at - volume_changed_at < 100)
    return false;
  if (!gain_zero) {
    if (!gain_busy && !sync_fault) {
      cJSON *args = one_number("gain_db_x100", 0);
      cJSON_AddBoolToObject(args, "mute", false);
      gain_busy = true;
      return send_request(make_request("audio.gain.set", args, GAIN, 0, 0));
    }
    return false;
  }
  volume_busy = true;
  uint8_t target = night_mode_limit_steps(
      bt_output_policy_airplay_to_avrcp((float)mdb / 1000.0f), 127);
  /* Walk an already playing speaker down at most eight AVRCP steps per
   * acknowledged request. Initial handovers are muted and can apply directly.
   */
  if (over_limit && !muted_handover && reported > (unsigned)target + 8)
    target = reported - 8;
  volume_changed_at = at;
  return send_request(make_request("bt.volume.set",
                                   one_number("volume", target), VOLUME, 0, 0));
}

static bool poll_section(int index) {
  caches[index].wanted = false;
  return send_request(make_request(
      "status.get", one_string("section", sections[index]), POLL, index, 0));
}
static bool poll_list(int index) {
  list_t *list = &lists[index];
  cJSON *args = cJSON_CreateObject();
  if (list->paging) {
    cJSON_AddNumberToObject(args, "snapshot", list->snapshot);
    cJSON_AddNumberToObject(args, "offset", list->offset);
  } else {
    cJSON_Delete(list->building);
    list->building = NULL;
    list->offset = 0;
  }
  cJSON_AddNumberToObject(args, "limit", 4);
  list->cache.wanted = false;
  return send_request(make_request(index ? "bt.bonds.list" : "bt.devices.list",
                                   args, LIST, index, 0));
}

static bool send_track(uint64_t at) {
  if (!has_track || !connected() ||
      (track_attempt_at && at - track_attempt_at < 1000))
    return false;
  uint32_t position, duration, generation;
  char title[97], artist[97], album[97];
  portENTER_CRITICAL(&track_lock);
  position = media_progress_position(&track, at);
  duration = track.duration_ms;
  generation = track_generation;
  memcpy(title, track_title, sizeof(title));
  memcpy(artist, track_artist, sizeof(artist));
  memcpy(album, track_album, sizeof(album));
  portEXIT_CRITICAL(&track_lock);
  if (track_sent_conn == conn_id && generation == track_sent_generation &&
      !__atomic_load_n(&desired_playing, __ATOMIC_ACQUIRE))
    return false;
  cJSON *args = one_number("conn_id", conn_id);
  add_media_time(args, "position_ms", position);
  add_media_time(args, "duration_ms", duration);
  if (has_metadata) {
    cJSON_AddStringToObject(args, "title", title);
    cJSON_AddStringToObject(args, "artist", artist);
    cJSON_AddStringToObject(args, "album", album);
  }
  request_t *r = make_request("bt.track.set", args, TRACK, 0, 0);
  if (!r)
    return false;
  r->track_generation = generation;
  track_attempt_at = at;
  return send_request(r);
}

static bool reconnect_step(void) {
  if (!reconnect_host)
    return false;
  if (any_pending() || now_ms() < reconnect_poll_at)
    return true;
  if (reconnect_phase == 1 && (!connected() || !stream_active()))
    reconnect_phase = 2;
  if (reconnect_phase == 2 &&
      !strcmp(str(caches[0].data, "bt_state"), "disconnected"))
    reconnect_phase = 4;
  const char *command = reconnect_phase == 1   ? "stream.stop"
                        : reconnect_phase == 2 ? "bt.disconnect"
                        : reconnect_phase == 3 ? "status.get"
                                               : "bt.connect";
  cJSON *args = reconnect_phase == 3   ? one_string("section", "summary")
                : reconnect_phase == 4 ? one_string("address", reconnect_peer)
                                       : NULL;
  if (!send_request(
          make_request(command, args, RECONNECT, reconnect_phase, 0))) {
    host_error(reconnect_host, "NO_MEMORY",
               "Unable to queue reconnect command");
    reconnect_host = reconnect_phase = 0;
    strlcpy(inhibit, "RECONNECT_FAILED", sizeof(inhibit));
  }
  return true;
}

static void coordinator(void *unused) {
  (void)unused;
  uart_write_bytes(CONTROL_UART, "\0", 1);
  uint32_t dropped = 0;
  for (;;) {
    xSemaphoreTake(cache_lock, portMAX_DELAY);
    cJSON *message;
    while (xQueueReceive(incoming, &message, 0) == pdTRUE) {
      process_message(message);
      cJSON_Delete(message);
    }
    uint64_t at = now_ms();
    if (reconnect_host && at >= reconnect_deadline) {
      host_error(reconnect_host, "TIMEOUT",
                 "Reconnect timed out; inspect Bluetooth state");
      reconnect_host = reconnect_phase = 0;
      strlcpy(inhibit, "RECONNECT_FAILED", sizeof(inhibit));
    }
    uint32_t current_dropped = __atomic_load_n(&rx_dropped, __ATOMIC_RELAXED);
    if (dropped != current_dropped) {
      dropped = current_dropped;
      caches[0].wanted = caches[8].wanted = true;
    }
    bool desired = __atomic_load_n(&desired_playing, __ATOMIC_ACQUIRE);
    uint32_t epoch = __atomic_load_n(&play_epoch, __ATOMIC_ACQUIRE);
    static uint32_t seen_epoch;
    if (epoch != seen_epoch) {
      seen_epoch = epoch;
      manual_stream = -1;
      if (stream_host) {
        host_error(stream_host, "CANCELLED", "AirPlay playback intent changed");
        stream_host = 0;
      }
      if (desired && !desired_previous) {
        input_retries = 0;
        input_fault = false;
        next_input = 0;
        if (!strncmp(inhibit, "I2S_INPUT", 9))
          inhibit[0] = 0;
      }
      desired_previous = desired;
    }
    if (pairing_active && at >= pairing_deadline) {
      pairing_active = false;
      caches[8].wanted = true;
      strlcpy(inhibit, "PAIR_EXPIRED", sizeof(inhibit));
    }
    if (!online || !ready)
      handle_volume(at);
    if (ack && at - ack->sent_at >= ACK_MS) {
      if (ack->retries < 2) {
        uart_write_bytes(CONTROL_UART, "\0", 1);
        uart_write_bytes(CONTROL_UART, ack->wire, ack->wire_len);
        ack->sent_at = at;
        ++ack->retries;
        ++tx_retries;
      } else {
        request_t *r = ack;
        ack = NULL;
        finish_request(r, false, NULL, NULL);
        online = false;
        ready = false;
        last_hello = at;
        begin_handover();
      }
    }
    /* No periodic hello during an accepted long operation: dispatcher may be
     * busy. */
    if (!ack && !any_pending() && online && last_rx && at - last_rx > 7000) {
      online = false;
      ready = false;
      begin_handover();
    }
    if (!ack) {
      intent_t intent;
      bool dispatched = false;
      if (!online) {
        if (xQueueReceive(urgent, &intent, 0) == pdTRUE ||
            xQueueReceive(commands, &intent, 0) == pdTRUE) {
          process_intent(&intent);
          dispatched = true;
        } else if (at - last_hello >= 1000) {
          last_hello = at;
          dispatched =
              send_request(make_request("system.hello", NULL, HELLO, 0, 0));
        }
      } else if (xQueueReceive(urgent, &intent, 0) == pdTRUE) {
        process_intent(&intent);
        dispatched = true;
      }
      if (online && !ack && !dispatched) {
        /* Missing completions are queried, never reissued with a new ID. */
        for (unsigned i = 0; i < PENDING_OPS; ++i)
          if (pending[i] && at >= pending[i]->deadline) {
            if (++pending[i]->recoveries > 5) {
              complete_pending(i, false, NULL, NULL);
              break;
            }
            dispatched = send_request(make_request(
                "op.get", one_number("op_id", pending[i]->op), RECOVER, i, 0));
            break;
          }
        if (!dispatched && factory_resetting && factory_host &&
            !any_pending()) {
          cJSON *args = cJSON_CreateObject();
          cJSON_AddBoolToObject(args, "confirm", true);
          dispatched = send_request(make_request("system.factory_reset", args,
                                                 NORMAL, 0, factory_host));
          if (dispatched)
            factory_host = 0;
        }
        if (!dispatched && !factory_resetting && flow.active) {
          flow_step();
          dispatched = true;
        }
        if (!dispatched && !factory_resetting &&
            xQueueReceive(commands, &intent, 0) == pdTRUE) {
          process_intent(&intent);
          dispatched = true;
        }
        if (!dispatched && !factory_resetting && ready && reconnect_host)
          dispatched = reconnect_step();
        if (!dispatched && !factory_resetting && ready && !cloud_maintenance) {
          if (!__atomic_load_n(&output_enabled, __ATOMIC_ACQUIRE) &&
              stream_active() && !request_exists("stream.stop") &&
              !request_exists("stream.start")) {
            dispatched =
                send_request(make_request("stream.stop", NULL, NORMAL, 0, 0));
          } else if (caches[0].wanted || !caches[0].data ||
                     at - last_status >= 1000) {
            last_status = at;
            dispatched = poll_section(0);
          } else if (active_config.wanted || !active_config.data) {
            active_config.wanted = false;
            dispatched = send_request(make_request(
                "config.get", one_string("view", "active"), CONFIG_READ, 0, 0));
          } else if (caches[8].wanted ||
                     (pairing_active && at - caches[8].at >= 1000))
            dispatched = poll_section(8);
          else if (has_volume &&
                   (at - last_volume_poll >= 1000 || !volume_cache.data)) {
            last_volume_poll = at;
            dispatched =
                send_request(make_request("bt.volume.get", NULL, NORMAL, 0, 0));
          } else if (has_battery && connected() &&
                     (!last_battery_poll || at - last_battery_poll >= 30000)) {
            last_battery_poll = at;
            dispatched = send_request(
                make_request("bt.battery.get", NULL, BATTERY, 0, 0));
          } else if (connected() && !gain_zero && !gain_busy && !gain_failed) {
            cJSON *args = one_number("gain_db_x100", 0);
            cJSON_AddBoolToObject(args, "mute", false);
            gain_busy = true;
            dispatched =
                send_request(make_request("audio.gain.set", args, GAIN, 0, 0));
          } else if (handle_volume(at))
            dispatched = true;
          if (!dispatched && boot_sync && caches[0].data &&
              active_config.data && lists[1].cache.data)
            boot_sync = false;
          bool scanning = cJSON_IsTrue(field(caches[0].data, "discovering")) ||
                          request_exists("bt.scan.start");
          if (!dispatched && !boot_sync && !pairing_active && !scanning &&
              !flow.active) {
#ifdef CONFIG_PRODUCT_ANYPLAY_CUBE
            if (sync_source_identity()) {
              dispatched = true;
            }
#endif
            const char *peer = target_peer[0] ? target_peer : last_peer;
            if (!dispatched && !connected() &&
                (target_peer[0] || (auto_connect && !manual_disconnect)) &&
                peer[0] && !inhibit[0] && at >= next_connect &&
                !request_exists("bt.connect") &&
                !request_exists("bt.disconnect") &&
                !strcmp(str(caches[0].data, "bt_state"), "disconnected")) {
              next_connect = at + 30000;
              dispatched = send_request(
                  make_request("bt.connect", one_string("address", peer),
                               NORMAL, 0, connect_host));
              connect_host = 0;
            } else if (!dispatched && connected() &&
                       !request_exists("stream.start") &&
                       !request_exists("stream.stop") &&
                       !request_exists("bt.disconnect")) {
              bool play = __atomic_load_n(&output_enabled, __ATOMIC_ACQUIRE) &&
                          (manual_stream < 0
                               ? desired || __atomic_load_n(&keep_awake,
                                                            __ATOMIC_ACQUIRE)
                               : manual_stream != 0);
              if (!play && stream_active()) {
                dispatched = send_request(
                    make_request("stream.stop", NULL, NORMAL, 0, stream_host));
                stream_host = 0;
              } else if (send_track(at))
                dispatched = true;
              else if (play && !stream_active() && format_ok &&
                       output_healthy(at) && gain_zero && !inhibit[0] &&
                       (!input_fault || (next_input && at >= next_input))) {
                if (input_fault) {
                  ++input_retries;
                  input_fault = false;
                  next_input = 0;
                }
                dispatched = send_request(
                    make_request("stream.start", NULL, NORMAL, 0, stream_host));
                stream_host = 0;
              } else if (stream_host && ((!play && !stream_active()) ||
                                         (play && stream_active()))) {
                host_state(stream_host, "done", caches[0].data, NULL);
                stream_host = 0;
              }
            }
          }
          if (!dispatched)
            for (int i = 0; i < 2; ++i)
              if (lists[i].paging || lists[i].cache.wanted) {
                dispatched = poll_list(i);
                break;
              }
          if (!dispatched)
            for (int i = 1; i < SECTION_COUNT; ++i)
              if (caches[i].wanted) {
                poll_section(i);
                break;
              }
        }
      }
    }
    __atomic_store_n(&output_quiet,
                     !online || !ready ||
                         (!stream_active() && !request_exists("stream.start") &&
                          !request_exists("stream.stop")),
                     __ATOMIC_RELEASE);
    update_peer_name();
    xSemaphoreGive(cache_lock);
    vTaskDelay(pdMS_TO_TICKS(20));
  }
}

static bool gpio_conflict(int pin) {
  const int audio_pins[] = {
      CONFIG_I2S_SCK_IO,   CONFIG_I2S_BCK_IO,      CONFIG_I2S_WS_IO,
      CONFIG_I2S_DO_IO,    CONFIG_I2S_GND_IO,      CONFIG_I2S_VCC_IO,
      CONFIG_LED_RGB_GPIO, CONFIG_LED_STATUS_GPIO, CONFIG_LED_ERROR_GPIO,
      CONFIG_DAC_I2C_SDA,  CONFIG_DAC_I2C_SCL,     CONFIG_MUTE_GPIO,
      CONFIG_DAC_PDN_GPIO};
  for (unsigned i = 0; i < sizeof(audio_pins) / sizeof(audio_pins[0]); ++i)
    if (pin == audio_pins[i])
      return true;
#ifdef CONFIG_DISPLAY_ENABLED
  const int display_pins[] = {
#ifdef CONFIG_DISPLAY_BUS_SPI
      CONFIG_DISPLAY_SPI_CLK,
      CONFIG_DISPLAY_SPI_MOSI,
      CONFIG_DISPLAY_SPI_CS,
      CONFIG_DISPLAY_SPI_DC,
      CONFIG_DISPLAY_SPI_RST,
#endif
#ifdef CONFIG_DISPLAY_BL_GPIO
      CONFIG_DISPLAY_BL_GPIO,
#endif
      -1};
  for (unsigned i = 0; i < sizeof(display_pins) / sizeof(display_pins[0]); ++i)
    if (pin == display_pins[i])
      return true;
#endif
#ifdef CONFIG_ETH_W5500_ENABLED
  if (pin == CONFIG_SPI_CLK_GPIO || pin == CONFIG_SPI_MOSI_GPIO ||
      pin == CONFIG_SPI_MISO_GPIO || pin == CONFIG_ETH_W5500_CS_GPIO ||
      pin == CONFIG_ETH_W5500_INT_GPIO || pin == CONFIG_ETH_W5500_RST_GPIO)
    return true;
#endif
  return false;
}
esp_err_t bt_uart_init(void) {
  if (initialized)
    return ESP_OK;
#ifdef CONFIG_PRODUCT_ANYPLAY_CUBE
  uint8_t mac[6];
  esp_err_t identity_error = esp_read_mac(mac, ESP_MAC_WIFI_STA);
  if (identity_error != ESP_OK)
    return identity_error;
  snprintf(source_name, sizeof(source_name), "ANYPLAY-Cube-%02X%02X", mac[4],
           mac[5]);
#endif
  if (CONFIG_BT_UART_TX_GPIO == CONFIG_BT_UART_RX_GPIO ||
      !GPIO_IS_VALID_OUTPUT_GPIO(CONFIG_BT_UART_TX_GPIO) ||
      !GPIO_IS_VALID_GPIO(CONFIG_BT_UART_RX_GPIO) ||
      gpio_conflict(CONFIG_BT_UART_TX_GPIO) ||
      gpio_conflict(CONFIG_BT_UART_RX_GPIO)) {
    ESP_LOGE(TAG,
             "UART1 pins conflict with configured I2S/display/peripheral pins");
    return ESP_ERR_INVALID_ARG;
  }
  cache_lock = xSemaphoreCreateMutex();
  incoming = xQueueCreate(24, sizeof(cJSON *));
  commands = xQueueCreate(12, sizeof(intent_t));
  urgent = xQueueCreate(4, sizeof(intent_t));
  if (!cache_lock || !incoming || !commands || !urgent)
    return ESP_ERR_NO_MEM;
  uart_config_t config = {.baud_rate = 115200,
                          .data_bits = UART_DATA_8_BITS,
                          .parity = UART_PARITY_DISABLE,
                          .stop_bits = UART_STOP_BITS_1,
                          .flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
                          .source_clk = UART_SCLK_DEFAULT};
  esp_err_t e = uart_param_config(CONTROL_UART, &config);
  if (e != ESP_OK)
    return e;
  e = uart_set_pin(CONTROL_UART, CONFIG_BT_UART_TX_GPIO, CONFIG_BT_UART_RX_GPIO,
                   UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE);
  if (e != ESP_OK)
    return e;
  e = uart_driver_install(CONTROL_UART, 8192, 4096, 20, &uart_events, 0);
  if (e != ESP_OK)
    return e;
  load_settings();
  float db;
  if (settings_get_volume(&db) == ESP_OK)
    bt_uart_volume_changed(db);
  bt_output_policy_enable(true);
  begin_handover();
  lists[1].cache.wanted = true;
  initialized = true;
  if (xTaskCreate(rx_worker, "bt_uart_rx", 6144, NULL, 6, &rx_handle) !=
          pdPASS ||
      xTaskCreate(coordinator, "bt_uart_control", 8192, NULL, 4,
                  &worker_handle) != pdPASS)
    return ESP_ERR_NO_MEM;
  ESP_LOGI(TAG, "External A2DP UART1 TX%d RX%d, 115200 8N1",
           CONFIG_BT_UART_TX_GPIO, CONFIG_BT_UART_RX_GPIO);
  return ESP_OK;
}
bool bt_uart_enabled(void) {
  return initialized;
}
void bt_uart_set_output_enabled(bool enabled) {
  bool previous =
      __atomic_exchange_n(&output_enabled, enabled, __ATOMIC_ACQ_REL);
  if (previous != enabled) {
    __atomic_store_n(&output_progress_ms, 0, __ATOMIC_RELEASE);
    __atomic_add_fetch(&play_epoch, 1, __ATOMIC_RELEASE);
  }
}
bool bt_uart_output_quiet(void) {
  return __atomic_load_n(&output_quiet, __ATOMIC_ACQUIRE);
}
void bt_uart_set_playing(bool playing) {
  uint64_t at = now_ms();
  portENTER_CRITICAL(&track_lock);
  if (track.playing != playing) {
    media_progress_playing(&track, playing, at);
    ++track_generation;
  }
  portEXIT_CRITICAL(&track_lock);
  bool previous =
      __atomic_exchange_n(&desired_playing, playing, __ATOMIC_ACQ_REL);
  if (previous != playing)
    __atomic_add_fetch(&play_epoch, 1, __ATOMIC_RELEASE);
}
bool bt_uart_fill_idle_silence(int16_t *stereo, size_t frames,
                               bool calibration_pcm) {
  if (calibration_pcm || !stereo ||
      !__atomic_load_n(&keep_awake, __ATOMIC_ACQUIRE) ||
      __atomic_load_n(&desired_playing, __ATOMIC_ACQUIRE))
    return false;
  memset(stereo, 0, frames * 2 * sizeof(*stereo));
  return true;
}
static void copy_track_text(char *out, const char *source, size_t size) {
  size_t length = strlen(source), count = length < size - 1 ? length : size - 1;
  while (count && count < length &&
         (((const unsigned char *)source)[count] & 0xc0) == 0x80)
    --count;
  memcpy(out, source, count);
  out[count] = 0;
}

void bt_uart_media_update(const char *title, const char *artist,
                          const char *album, bool has_progress,
                          uint32_t position, uint32_t duration) {
  uint64_t at = now_ms();
  char title_value[97], artist_value[97], album_value[97];
  if (title)
    copy_track_text(title_value, title, sizeof(title_value));
  if (artist)
    copy_track_text(artist_value, artist, sizeof(artist_value));
  if (album)
    copy_track_text(album_value, album, sizeof(album_value));
  portENTER_CRITICAL(&track_lock);
  if (title && strcmp(track_title, title_value)) {
    /* A first title may arrive after its progress in a separate DMAP request.
     * Only a change from a known title invalidates the previous track clock. */
    if (track_title[0] && !has_progress)
      media_progress_set(&track, MEDIA_TIME_UNKNOWN, MEDIA_TIME_UNKNOWN, at);
    if (track_title[0]) {
      track_artist[0] = 0;
      track_album[0] = 0;
    }
    strcpy(track_title, title_value);
    ++track_generation;
  }
  if (artist && strcmp(track_artist, artist_value)) {
    strcpy(track_artist, artist_value);
    ++track_generation;
  }
  if (album && strcmp(track_album, album_value)) {
    strcpy(track_album, album_value);
    ++track_generation;
  }
  if (has_progress && duration != MEDIA_TIME_UNKNOWN &&
      position != MEDIA_TIME_UNKNOWN && position > duration)
    position = MEDIA_TIME_UNKNOWN;
  if (has_progress) {
    media_progress_set(&track, position, duration, at);
    ++track_generation;
  }
  portEXIT_CRITICAL(&track_lock);
}
void bt_uart_track_update(const char *title, bool has_progress,
                          uint32_t position, uint32_t duration) {
  bt_uart_media_update(title && title[0] ? title : NULL, NULL, NULL,
                       has_progress, position, duration);
}
void bt_uart_track_reset(void) {
  uint64_t at = now_ms();
  portENTER_CRITICAL(&track_lock);
  track_title[0] = track_artist[0] = track_album[0] = 0;
  media_progress_set(&track, MEDIA_TIME_UNKNOWN, MEDIA_TIME_UNKNOWN, at);
  ++track_generation;
  portEXIT_CRITICAL(&track_lock);
}
void bt_uart_volume_changed(float db) {
  if (!isfinite(db))
    return;
  if (db < -144)
    db = -144;
  if (db > 0)
    db = 0;
  __atomic_store_n(&airplay_mdb, (int32_t)(db * 1000.0f), __ATOMIC_RELEASE);
}
void bt_uart_output_progress(uint32_t rate, uint8_t bits) {
  __atomic_store_n(&output_rate, rate, __ATOMIC_RELAXED);
  __atomic_store_n(&output_slot_bits, bits, __ATOMIC_RELAXED);
  __atomic_store_n(&output_progress_ms, (uint32_t)now_ms(), __ATOMIC_RELEASE);
}
static bool valid_address(const cJSON *j) {
  if (!cJSON_IsString(j) || strlen(j->valuestring) != 17)
    return false;
  for (int i = 0; i < 17; ++i)
    if (i % 3 == 2 ? j->valuestring[i] != ':'
                   : !isxdigit((unsigned char)j->valuestring[i]))
      return false;
  return true;
}
static bool integer_range(const cJSON *v, double low, double high) {
  return cJSON_IsNumber(v) && isfinite(v->valuedouble) &&
         v->valuedouble >= low && v->valuedouble <= high &&
         (double)(uint32_t)v->valuedouble == v->valuedouble;
}
static bool valid_settings(const cJSON *j) {
  if (!cJSON_IsObject(j) || !j->child)
    return false;
  const cJSON *v;
  cJSON_ArrayForEach(v, j) {
    if (!strcmp(v->string, "auto_connect") ||
        !strcmp(v->string, "volume_sync") || !strcmp(v->string, "keep_awake")) {
      if (!cJSON_IsBool(v))
        return false;
    } else if (!strcmp(v->string, "codec")) {
      if (!cJSON_IsString(v) ||
          (strcmp(v->valuestring, "sbc") && strcmp(v->valuestring, "aac") &&
           strcmp(v->valuestring, "auto")))
        return false;
    } else if (!strcmp(v->string, "aac_bitrate")) {
      if (!integer_range(v, 64000, 256000))
        return false;
    } else
      return false;
  }
  return true;
}
esp_err_t bt_uart_submit(const char *action, const cJSON *args, uint32_t *id) {
  if (!initialized)
    return ESP_ERR_NOT_SUPPORTED;
  if (!action || !id || (args && !cJSON_IsObject(args)))
    return ESP_ERR_INVALID_ARG;
  const char *const actions[] = {"bt.scan.start",
                                 "bt.scan.stop",
                                 "bt.connect",
                                 "bt.disconnect",
                                 "bt.bond.remove",
                                 "bt.pair.reply",
                                 "stream.start",
                                 "stream.stop",
                                 "settings.set",
                                 "reconnect_last",
                                 "keep_awake.toggle",
                                 "system.factory_reset",
                                 "cloud.proof",
                                 "cloud.time",
                                 "cloud.authorize",
                                 "cloud.status",
                                 "ota.begin",
                                 "ota.write",
                                 "ota.end",
                                 "ota.status",
                                 "ota.abort",
                                 "retry",
                                 NULL};
  bool found = false;
  for (unsigned i = 0; actions[i]; ++i)
    if (!strcmp(action, actions[i]))
      found = true;
  if (!found)
    return ESP_ERR_NOT_SUPPORTED;
  if (!strcmp(action, "system.factory_reset") && args && args->child)
    return ESP_ERR_INVALID_ARG;
  if ((!strcmp(action, "reconnect_last") ||
       !strcmp(action, "keep_awake.toggle")) &&
      args && args->child)
    return ESP_ERR_INVALID_ARG;
  if (!strcmp(action, "settings.set") && !valid_settings(args))
    return ESP_ERR_INVALID_ARG;
  if ((!strcmp(action, "bt.connect") || !strcmp(action, "bt.bond.remove")) &&
      !valid_address(field(args, "address")))
    return ESP_ERR_INVALID_ARG;
  if (!strcmp(action, "bt.pair.reply") &&
      (!integer_range(field(args, "pair_id"), 1, UINT32_MAX) ||
       !cJSON_IsBool(field(args, "accept"))))
    return ESP_ERR_INVALID_ARG;
  if (xSemaphoreTake(cache_lock, pdMS_TO_TICKS(20)) != pdTRUE)
    return ESP_ERR_TIMEOUT;
  host_op_t *slot = NULL;
  for (unsigned i = 0; i < HOST_OPS; ++i) {
    host_op_t *candidate = &host_ops[i];
    if (!candidate->id) {
      slot = candidate;
      break;
    }
    if ((!strcmp(candidate->state, "done") ||
         !strcmp(candidate->state, "failed")) &&
        (!slot || candidate->at < slot->at))
      slot = candidate;
  }
  if (!slot || !next_host) {
    xSemaphoreGive(cache_lock);
    return ESP_ERR_NO_MEM;
  }
  intent_t intent = {.args = args ? cJSON_Duplicate(args, true)
                                  : cJSON_CreateObject(),
                     .host = next_host++};
  strlcpy(intent.action, action, sizeof(intent.action));
  if (!intent.args) {
    xSemaphoreGive(cache_lock);
    return ESP_ERR_NO_MEM;
  }
  QueueHandle_t queue = !strcmp(action, "bt.pair.reply") ||
                                !strcmp(action, "reconnect_last") ||
                                !strcmp(action, "keep_awake.toggle") ||
                                !strcmp(action, "system.factory_reset")
                            ? urgent
                            : commands;
  if (xQueueSend(queue, &intent, 0) != pdTRUE) {
    cJSON_Delete(intent.args);
    xSemaphoreGive(cache_lock);
    return ESP_ERR_NO_MEM;
  }
  cJSON_Delete(slot->result);
  cJSON_Delete(slot->error);
  *slot = (host_op_t){.id = intent.host, .at = now_ms()};
  strlcpy(slot->action, action, sizeof(slot->action));
  strlcpy(slot->state, "queued", sizeof(slot->state));
  *id = intent.host;
  xSemaphoreGive(cache_lock);
  return ESP_OK;
}
void bt_uart_recovery_cancel(void) {
  if (!initialized || xSemaphoreTake(cache_lock, pdMS_TO_TICKS(100)) != pdTRUE)
    return;
  factory_resetting = false;
  factory_host = 0;
  xSemaphoreGive(cache_lock);
}
static cJSON *cache_envelope(cache_t *cache) {
  cJSON *j = cJSON_CreateObject();
  cJSON_AddItemToObject(j, "data",
                        cache->data ? cJSON_Duplicate(cache->data, true)
                                    : cJSON_CreateNull());
  if (cache->data)
    cJSON_AddNumberToObject(j, "age_ms", (double)(now_ms() - cache->at));
  else
    cJSON_AddNullToObject(j, "age_ms");
  cJSON_AddBoolToObject(j, "refreshing", cache->wanted);
  return j;
}
cJSON *bt_uart_get_cache(const char *kind, const char *key) {
  if (!initialized) {
    cJSON *j = cJSON_CreateObject();
    cJSON_AddBoolToObject(j, "enabled", false);
    return j;
  }
  if (!kind || xSemaphoreTake(cache_lock, pdMS_TO_TICKS(20)) != pdTRUE)
    return NULL;
  cJSON *j = NULL;
  uint64_t at = now_ms();
  if (!strcmp(kind, "settings"))
    j = settings_json();
  else if (!strcmp(kind, "status")) {
    j = cJSON_CreateObject();
    cJSON_AddBoolToObject(j, "enabled", true);
    cJSON_AddBoolToObject(j, "online", online);
    cJSON_AddBoolToObject(j, "ready", ready && !boot_sync);
    cJSON_AddBoolToObject(j, "factory_reset_supported", has_factory_reset);
    cJSON_AddStringToObject(j, "boot", boot);
    cJSON_AddStringToObject(j, "protocol", protocol);
    cJSON_AddStringToObject(
        j, "local_name",
        str(field(active_config.data, "config"), "device_name"));
    cJSON_AddItemToObject(j, "settings", settings_json());
    cJSON_AddBoolToObject(
        j, "desired_playing",
        manual_stream < 0 ? __atomic_load_n(&desired_playing, __ATOMIC_ACQUIRE)
                          : manual_stream != 0);
    cJSON_AddBoolToObject(j, "manual_disconnect", manual_disconnect);
    cJSON_AddBoolToObject(
        j, "keep_awake_active",
        __atomic_load_n(&keep_awake, __ATOMIC_ACQUIRE) && online && ready &&
            connected() && stream_active() &&
            __atomic_load_n(&output_enabled, __ATOMIC_ACQUIRE) &&
            !__atomic_load_n(&desired_playing, __ATOMIC_ACQUIRE));
    bool battery_current = online && ready && connected() &&
                           num(battery_cache.data, "conn_id") == conn_id;
    cJSON *battery = battery_current && battery_cache.data
                         ? cJSON_Duplicate(battery_cache.data, true)
                         : cJSON_CreateObject();
    if (!field(battery, "supported"))
      cJSON_AddBoolToObject(battery, "supported", has_battery);
    if (!field(battery, "conn_id"))
      cJSON_AddNumberToObject(battery, "conn_id", conn_id);
    if (!field(battery, "state"))
      cJSON_AddNullToObject(battery, "state");
    if (!field(battery, "updated_ms"))
      cJSON_AddNullToObject(battery, "updated_ms");
    cJSON_AddItemToObject(j, "battery", battery);
    cJSON_AddStringToObject(j, "inhibit_reason", inhibit);
    cJSON_AddStringToObject(j, "last_error", last_error);
    cJSON_AddBoolToObject(j, "format_ok", format_ok);
    cJSON_AddBoolToObject(j, "output_healthy", output_healthy(at));
    cJSON_AddBoolToObject(j, "configuring", flow.active || reconnect_host != 0);
    cJSON_AddNumberToObject(j, "input_retries", input_retries);
    cJSON_AddStringToObject(j, "volume_reason", volume_reason);
    bt_output_mode_t mode = bt_output_policy_get_mode();
    cJSON_AddStringToObject(j, "volume_mode",
                            mode == BT_OUTPUT_PHYSICAL ? "physical"
                            : mode == BT_OUTPUT_HOLD   ? "handover"
                                                       : "software");
    float db = (float)__atomic_load_n(&airplay_mdb, __ATOMIC_ACQUIRE) / 1000.0f;
    cJSON_AddNumberToObject(j, "airplay_db", db);
    cJSON_AddNumberToObject(j, "target_volume",
                            bt_output_policy_airplay_to_avrcp(db));
    cJSON_AddNumberToObject(j, "cache_age_ms",
                            last_rx ? (double)(at - last_rx) : 0);
    cJSON_AddItemToObject(j, "summary",
                          caches[0].data ? cJSON_Duplicate(caches[0].data, true)
                                         : cJSON_CreateObject());
    cJSON_AddItemToObject(j, "link",
                          caches[1].data ? cJSON_Duplicate(caches[1].data, true)
                                         : cJSON_CreateObject());
    cJSON *volume = volume_cache.data ? cJSON_Duplicate(volume_cache.data, true)
                                      : cJSON_CreateObject();
    if (volume_cache.data) {
      cJSON_AddNumberToObject(volume, "cache_age_ms",
                              (double)(at - volume_cache.at));
      uint64_t updated = time_value(volume_cache.data, "updated_ms");
      uint64_t estimated =
          slave_clock + (slave_clock_at ? at - slave_clock_at : 0);
      if (updated && slave_clock_at && estimated >= updated)
        cJSON_AddNumberToObject(volume, "age_ms",
                                (double)(estimated - updated));
      else
        cJSON_AddNullToObject(volume, "age_ms");
    }
    cJSON_AddItemToObject(j, "volume", volume);
    cJSON *progress = cJSON_AddObjectToObject(j, "playback_progress");
    uint32_t position, duration;
    track_snapshot(at, &position, &duration);
    cJSON_AddBoolToObject(progress, "supported", has_track);
    add_media_time(progress, "position_ms", position);
    add_media_time(progress, "duration_ms", duration);
    cJSON_AddItemToObject(progress, "transmitter",
                          track_cache.data
                              ? cJSON_Duplicate(track_cache.data, true)
                              : cJSON_CreateNull());
    if (track_cache.data)
      cJSON_AddNumberToObject(progress, "cache_age_ms",
                              (double)(at - track_cache.at));
    else
      cJSON_AddNullToObject(progress, "cache_age_ms");
    cJSON *pair = pairing_active && caches[8].data
                      ? cJSON_Duplicate(caches[8].data, true)
                      : cJSON_CreateNull();
    if (cJSON_IsObject(pair)) {
      replace(pair, "remaining_ms",
              cJSON_CreateNumber(
                  pairing_deadline > at ? (double)(pairing_deadline - at) : 0));
      replace(pair, "boot", cJSON_CreateString(boot));
    }
    cJSON_AddItemToObject(j, "pairing", pair);
    cJSON *uart = cJSON_AddObjectToObject(j, "host_uart");
    cJSON_AddNumberToObject(uart, "rx_dropped",
                            __atomic_load_n(&rx_dropped, __ATOMIC_RELAXED));
    cJSON_AddNumberToObject(uart, "frame_errors",
                            __atomic_load_n(&frame_errors, __ATOMIC_RELAXED));
    cJSON_AddNumberToObject(uart, "retries", tx_retries);
  } else if (!strcmp(kind, "devices") && key &&
             (!strcmp(key, "discovered") || !strcmp(key, "bonded"))) {
    list_t *list = &lists[!strcmp(key, "bonded")];
    j = list->cache.data ? cJSON_Duplicate(list->cache.data, true)
                         : cJSON_CreateObject();
    if (!field(j, "items"))
      cJSON_AddArrayToObject(j, "items");
    cJSON_AddNumberToObject(
        j, "age_ms", list->cache.data ? (double)(at - list->cache.at) : 0);
    if (!list->cache.data || at - list->cache.at > 5000)
      list->cache.wanted = true;
    cJSON_AddBoolToObject(j, "refreshing", list->paging || list->cache.wanted);
  } else if (!strcmp(kind, "diagnostics") && key) {
    for (unsigned i = 0; i < SECTION_COUNT; ++i)
      if (!strcmp(key, sections[i])) {
        if (!caches[i].data || at - caches[i].at > 2000)
          caches[i].wanted = true;
        j = cache_envelope(&caches[i]);
        break;
      }
  } else if (!strcmp(kind, "hello")) {
    j = hello_cache.data ? cJSON_Duplicate(hello_cache.data, true) : NULL;
  } else if (!strcmp(kind, "operation") && key) {
    char *end;
    unsigned long id = strtoul(key, &end, 10);
    host_op_t *op =
        !*end && id && id <= UINT32_MAX ? host_find((uint32_t)id) : NULL;
    if (op) {
      j = cJSON_CreateObject();
      cJSON_AddNumberToObject(j, "id", op->id);
      cJSON_AddStringToObject(j, "action", op->action);
      cJSON_AddStringToObject(j, "state", op->state);
      if (op->result)
        cJSON_AddItemToObject(j, "result", cJSON_Duplicate(op->result, true));
      if (op->error)
        cJSON_AddItemToObject(j, "error", cJSON_Duplicate(op->error, true));
    }
  }
  xSemaphoreGive(cache_lock);
  return j;
}

void bt_uart_set_maintenance(bool value) {
  __atomic_store_n(&cloud_maintenance, value, __ATOMIC_RELEASE);
}
esp_err_t bt_uart_cloud_call(const char *action, const cJSON *args,
                              cJSON **result, uint32_t timeout_ms) {
  if (!result || (strncmp(action, "cloud.", 6) && strncmp(action, "ota.", 4)))
    return ESP_ERR_INVALID_ARG;
  *result = NULL;
  uint32_t id;
  esp_err_t err = bt_uart_submit(action, args, &id);
  if (err != ESP_OK) return err;
  char key[16];
  snprintf(key, sizeof(key), "%" PRIu32, id);
  uint64_t until = now_ms() + timeout_ms;
  while (now_ms() < until) {
    cJSON *op = bt_uart_get_cache("operation", key);
    if (op && !strcmp(str(op, "state"), "done")) {
      *result = cJSON_Duplicate(field(op, "result"), true);
      cJSON_Delete(op);
      return ESP_OK;
    }
    bool failed = op && !strcmp(str(op, "state"), "failed");
    cJSON_Delete(op);
    if (failed) return ESP_FAIL;
    vTaskDelay(pdMS_TO_TICKS(20));
  }
  return ESP_ERR_TIMEOUT;
}
#else
void bt_uart_set_maintenance(bool enabled) { (void)enabled; }
esp_err_t bt_uart_cloud_call(const char *action, const cJSON *args,
                              cJSON **result, uint32_t timeout_ms) {
  (void)action; (void)args; (void)result; (void)timeout_ms;
  return ESP_ERR_NOT_SUPPORTED;
}
esp_err_t bt_uart_init(void) {
  return ESP_OK;
}
bool bt_uart_enabled(void) {
  return false;
}
void bt_uart_set_output_enabled(bool enabled) {
  (void)enabled;
}
bool bt_uart_output_quiet(void) {
  return true;
}
void bt_uart_set_playing(bool playing) {
  (void)playing;
}
bool bt_uart_fill_idle_silence(int16_t *stereo, size_t frames,
                               bool calibration_pcm) {
  (void)stereo;
  (void)frames;
  (void)calibration_pcm;
  return false;
}
void bt_uart_track_update(const char *title, bool valid, uint32_t position,
                          uint32_t duration) {
  (void)title;
  (void)valid;
  (void)position;
  (void)duration;
}
void bt_uart_media_update(const char *title, const char *artist,
                          const char *album, bool valid, uint32_t position,
                          uint32_t duration) {
  (void)title;
  (void)artist;
  (void)album;
  (void)valid;
  (void)position;
  (void)duration;
}
void bt_uart_track_reset(void) {
}
void bt_uart_volume_changed(float db) {
  (void)db;
}
void bt_uart_output_progress(uint32_t rate, uint8_t bits) {
  (void)rate;
  (void)bits;
}
esp_err_t bt_uart_submit(const char *action, const cJSON *args, uint32_t *id) {
  (void)action;
  (void)args;
  (void)id;
  return ESP_ERR_NOT_SUPPORTED;
}
void bt_uart_recovery_cancel(void) {
}
cJSON *bt_uart_get_cache(const char *kind, const char *key) {
  (void)kind;
  (void)key;
  cJSON *j = cJSON_CreateObject();
  cJSON_AddBoolToObject(j, "enabled", false);
  return j;
}
#endif
