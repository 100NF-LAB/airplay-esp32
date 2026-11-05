#include <assert.h>
#include <setjmp.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#define strtoull _strtoui64
#endif

/* A deterministic, single-thread scheduler exercises production coordinator
 * code. UART bytes, COBS/CRC and cJSON are real; radio, NVS and RTOS are stubs. */
#define __atomic_load_n(pointer, order) (*(pointer))
#define __atomic_store_n(pointer, value, order) (*(pointer) = (value))
#define __atomic_add_fetch(pointer, value, order) (*(pointer) += (value))
static int host_exchange_bool(void *pointer, int value) {
  unsigned char *p = pointer; int previous = *p; *p = (unsigned char)value; return previous;
}
#define __atomic_exchange_n(pointer, value, order) host_exchange_bool(pointer, value)

static size_t strlcpy(char *destination, const char *source, size_t capacity) {
  size_t length = strlen(source);
  if (capacity) { size_t count = length < capacity - 1 ? length : capacity - 1;
    memcpy(destination, source, count); destination[count] = 0; }
  return length;
}

#include "../main/products/anyplay_cube/bt_output_policy.c"
#include "../main/products/anyplay_cube/bt_uart.c"

struct host_queue { unsigned capacity, item_size, count; unsigned char *bytes; };
static uint64_t host_time = 100000;
static uint8_t host_night_limit = 100;
static unsigned host_user_volume_changes;
uint8_t night_mode_limit_steps(uint8_t requested, uint8_t maximum) {
  uint8_t limit = host_night_limit * maximum / 100;
  return requested > limit ? limit : requested;
}
void night_mode_user_volume_changed(void) { ++host_user_volume_changes; }
static jmp_buf scheduler_exit;
static unsigned scheduler_steps;
static uint8_t written_frames[64][UART_FRAME_MAX_WIRE];
static size_t written_lengths[64];
static unsigned written_count;

int64_t esp_timer_get_time(void) { return (int64_t)host_time * 1000; }
esp_err_t esp_read_mac(uint8_t *mac, int type) {
  assert(type == ESP_MAC_WIFI_STA);
  const uint8_t host_mac[] = {0xb8, 0x1f, 0x3f, 0xaa, 0x72, 0xd4};
  memcpy(mac, host_mac, sizeof(host_mac));
  return ESP_OK;
}
esp_err_t settings_get_volume(float *db) { *db = -15.0f; return ESP_OK; }
static bool named_connected;
static char named_address[18], named_speaker[97];
void name_follow_peer_update(bool active, const char *address, const char *name) {
  named_connected=active;strlcpy(named_address,address,sizeof(named_address));strlcpy(named_speaker,name,sizeof(named_speaker));
}
QueueHandle_t xQueueCreate(unsigned capacity, unsigned item_size) {
  struct host_queue *q = calloc(1, sizeof(*q)); assert(q);
  q->capacity = capacity; q->item_size = item_size;
  q->bytes = calloc(capacity, item_size); assert(q->bytes); return q;
}
int xQueueSend(QueueHandle_t q, const void *item, TickType_t ticks) {
  (void)ticks; if (!q || q->count == q->capacity) return pdFALSE;
  memcpy(q->bytes + q->count++ * q->item_size, item, q->item_size); return pdTRUE;
}
int xQueueReceive(QueueHandle_t q, void *item, TickType_t ticks) {
  (void)ticks; if (!q || !q->count) return pdFALSE;
  memcpy(item, q->bytes, q->item_size); --q->count;
  memmove(q->bytes, q->bytes + q->item_size, q->count * q->item_size); return pdTRUE;
}
void vQueueDelete(QueueHandle_t q) { if (q) { free(q->bytes); free(q); } }
void vTaskDelay(TickType_t ticks) {
  host_time += ticks;
  if (scheduler_steps && --scheduler_steps == 0) longjmp(scheduler_exit, 1);
}
int uart_write_bytes(int port, const void *bytes, size_t length) {
  (void)port;
  if (length > 1) {
    assert(written_count < 64 && length <= UART_FRAME_MAX_WIRE);
    memcpy(written_frames[written_count], bytes, length);
    written_lengths[written_count++] = length;
  }
  return (int)length;
}
static void run_steps(unsigned count) {
  scheduler_steps = count;
  if (!setjmp(scheduler_exit)) coordinator(NULL);
}
static void parse_message(const char *text) {
  cJSON *j = cJSON_Parse(text); assert(j); process_message(j); cJSON_Delete(j);
}
static void response(const char *phase, const char *data) {
  assert(ack); char text[2048];
  snprintf(text, sizeof(text), "{\"v\":1,\"type\":\"rsp\",\"boot\":\"%s\",\"id\":%u,\"cmd\":\"%s\",\"phase\":\"%s\",\"data\":%s}",
           boot, ack->id, ack->cmd, phase, data ? data : "{}");
  parse_message(text);
}
static void seed_cache(cache_t *cache, const char *text) {
  cJSON *j = cJSON_Parse(text); assert(j); cache_set(cache, j); cJSON_Delete(j);
}
static void reset_test(void) {
  host_night_limit = 100; host_user_volume_changes = 0;
  reset_link("0123456789abcdef");
  host_time += 10000; written_count = 0;
  online = ready = initialized = true; boot_sync = false; next_id = 10;
  identity_attempted = true; /* Identity sync has its own test below. */
  auto_connect = volume_sync = has_volume = false;
  manual_disconnect = sync_fault = gain_busy = volume_busy = gain_failed = false; gain_zero = true;
  stream_host = connect_host = 0;
  pairing_active = input_fault = false; input_retries = connect_attempt = 0;
  inhibit[0] = last_error[0] = last_peer[0] = target_peer[0] = 0;
  desired_playing = desired_previous = false; ++play_epoch; manual_stream = -1;
  track.playing = false; bt_uart_track_reset();
  last_rx = last_status = last_volume_poll = host_time;
  airplay_mdb = last_airplay_mdb = -15000; volume_changed_at = host_time - 1000;
  bt_output_policy_enable(true); bt_output_policy_airplay_volume_changed(-15.0f);
  bt_output_policy_set_mode(BT_OUTPUT_SOFTWARE); muted_handover = false;
  bt_output_policy_report_applied_q15(8192);
  seed_cache(&caches[0], "{\"ready\":true,\"bt_state\":\"disconnected\",\"conn_id\":0,\"stream_state\":\"idle\",\"discovering\":false}");
  seed_cache(&active_config, "{\"active_valid\":true,\"fault\":false,\"config\":{\"i2s\":{\"role\":\"slave\",\"format\":\"philips\",\"sample_rate\":44100,\"slot_bits\":16,\"channels\":2}}}");
  check_format(); assert(format_ok);
  for (unsigned i = 0; i < SECTION_COUNT; ++i) caches[i].wanted = false;
  for (unsigned i = 0; i < 2; ++i) seed_cache(&lists[i].cache, "{\"items\":[]}");
  commands->count = urgent->count = incoming->count = 0;
}
static void test_exact_frame_retry(void) {
  reset_test();
  assert(send_request(make_request("system.ping", one_string("cookie", "retry"), NORMAL, 0, 0)));
  assert(ack && written_count == 1); uint32_t request_id = ack->id;
  host_time += 500; run_steps(1);
  assert(ack && ack->id == request_id && ack->retries == 1 && written_count == 2);
  assert(written_lengths[0] == written_lengths[1]);
  assert(!memcmp(written_frames[0], written_frames[1], written_lengths[0]));
  host_time += 500; run_steps(1);
  assert(ack->retries == 2 && written_count == 3);
  assert(written_lengths[0] == written_lengths[2]);
  assert(!memcmp(written_frames[0], written_frames[2], written_lengths[0]));
  response("done", "{\"cookie\":\"retry\"}"); assert(!ack);
}
static void test_partial_crc_and_restart_handshake(void) {
  const char *payload = "{\"v\":1,\"id\":17}";
  uint8_t wire[UART_FRAME_MAX_WIRE];
  size_t size = uart_frame_encode((const uint8_t *)payload, strlen(payload), wire, sizeof(wire));
  assert(size > 8); uart_frame_rx_t parser = {0}; char decoded[UART_FRAME_MAX_JSON + 1]; size_t length;
  for (size_t i = 0; i < size; ++i) {
    uart_frame_result_t r = uart_frame_feed(&parser, wire[i], 10 + i, decoded, sizeof(decoded), &length);
    assert(r == (i + 1 == size ? UART_FRAME_READY : UART_FRAME_NONE));
  }
  assert(length == strlen(payload) && !strcmp(decoded, payload));
  wire[2] ^= 1; uart_frame_result_t result = UART_FRAME_NONE;
  for (size_t i = 0; i < size; ++i) result = uart_frame_feed(&parser, wire[i], 100 + i, decoded, sizeof(decoded), &length);
  assert(result == UART_FRAME_CRC_ERROR); wire[2] ^= 1;
  for (size_t i = 0; i < size / 2; ++i) uart_frame_feed(&parser, wire[i], 200, decoded, sizeof(decoded), &length);
  assert(uart_frame_tick(&parser, 1200) == UART_FRAME_TIMEOUT);
  for (size_t i = size / 2; i < size; ++i) assert(uart_frame_feed(&parser, wire[i], 1201, decoded, sizeof(decoded), &length) != UART_FRAME_READY);
  for (size_t i = 0; i < size; ++i) result = uart_frame_feed(&parser, wire[i], 1202, decoded, sizeof(decoded), &length);
  assert(result == UART_FRAME_READY);

  reset_test(); online = false;
  assert(send_request(make_request("system.hello", NULL, HELLO, 0, 0))); assert(ack->id == 0);
  response("done", "{\"ready\":true,\"protocol\":\"A2DP-UART/1.1\",\"next_id\":313,\"features\":[\"avrcp_absolute_volume\"]}");
  assert(online && next_id == 313 && has_volume && !has_metadata);
  assert(send_request(make_request("system.ping", NULL, NORMAL, 0, 0))); assert(ack->id == 313);
}
static void test_pairing_priority(void) {
  reset_test();
  assert(send_request(make_request("bt.connect", one_string("address", "68:52:10:73:8F:22"), NORMAL, 0, 0)));
  response("accepted", "{\"op_id\":55,\"timeout_ms\":30000}"); assert(pending[0] && !ack);
  parse_message("{\"v\":1,\"type\":\"evt\",\"boot\":\"0123456789abcdef\",\"seq\":1,\"at_ms\":\"1000\",\"event\":\"bt.pair.request\",\"data\":{\"pair_id\":9,\"deadline_ms\":\"11000\",\"kind\":\"confirm\"}}");
  assert(pairing_active && pairing_deadline == host_time + 10000);
  uint32_t normal_id, pair_id;
  assert(bt_uart_submit("bt.disconnect", NULL, &normal_id) == ESP_OK);
  cJSON *args = cJSON_Parse("{\"pair_id\":9,\"accept\":true,\"boot\":\"0123456789abcdef\"}");
  assert(bt_uart_submit("bt.pair.reply", args, &pair_id) == ESP_OK); cJSON_Delete(args);
  run_steps(1); assert(ack && !strcmp(ack->cmd, "bt.pair.reply"));
  assert(pending[0] && commands->count == 1 && urgent->count == 0);
  assert(!field(ack->args, "boot")); response("done", "{}");
}
static void test_missing_completion_recovery(void) {
  reset_test();
  assert(send_request(make_request("stream.start", NULL, NORMAL, 0, 0)));
  uint32_t original = ack->id;
  response("accepted", "{\"op_id\":71,\"timeout_ms\":5000}"); assert(pending[0]);
  host_time += 5300; run_steps(1);
  assert(ack && !strcmp(ack->cmd, "op.get") && num(ack->args, "op_id") == 71);
  assert(pending[0]->id == original && written_count == 2);
  response("done", "{\"op_id\":71,\"request_id\":10,\"cmd\":\"stream.start\",\"state\":\"done\",\"result\":{\"state\":\"waiting_input\"}}");
  assert(!pending[0] && !ack && caches[0].wanted);
}
static void test_restart_rejects_stale_completion(void) {
  reset_test();
  assert(send_request(make_request("bt.volume.set", one_number("volume", 64), VOLUME, 0, 0)));
  response("accepted", "{\"op_id\":72,\"timeout_ms\":2000}"); assert(pending[0]);
  parse_message("{\"v\":1,\"type\":\"evt\",\"boot\":\"1111111111111111\",\"seq\":1,\"event\":\"system.boot\",\"data\":{}}");
  assert(!online && !pending[0] && !strcmp(boot, "1111111111111111"));
  assert(bt_output_policy_get_mode() == BT_OUTPUT_HOLD);
  parse_message("{\"v\":1,\"type\":\"evt\",\"boot\":\"1111111111111111\",\"seq\":2,\"event\":\"op.complete\",\"data\":{\"op_id\":72,\"request_id\":10,\"cmd\":\"bt.volume.set\",\"ok\":true,\"result\":{}}}");
  assert(bt_output_policy_get_mode() == BT_OUTPUT_HOLD);
}
static void test_shared_pagination(void) {
  reset_test(); assert(poll_list(0));
  response("done", "{\"snapshot\":88,\"items\":[{\"address\":\"a\"}],\"next_offset\":1}");
  assert(lists[0].paging && cJSON_GetArraySize(lists[0].building) == 1);
  cJSON *browser1 = bt_uart_get_cache("devices", "discovered");
  cJSON *browser2 = bt_uart_get_cache("devices", "discovered");
  assert(lists[0].snapshot == 88 && cJSON_GetArraySize(field(browser1, "items")) == 0);
  cJSON_Delete(browser1); cJSON_Delete(browser2);
  assert(poll_list(0)); assert(num(ack->args, "snapshot") == 88 && num(ack->args, "offset") == 1);
  response("done", "{\"snapshot\":88,\"items\":[{\"address\":\"b\"}],\"next_offset\":null}");
  assert(!lists[0].paging && !lists[0].building);
  browser1 = bt_uart_get_cache("devices", "discovered"); browser2 = bt_uart_get_cache("devices", "discovered");
  assert(cJSON_GetArraySize(field(browser1, "items")) == 2);
  cJSON_DeleteItemFromArray((cJSON *)field(browser1, "items"), 0);
  assert(cJSON_GetArraySize(field(browser2, "items")) == 2);
  assert(cJSON_GetArraySize(field(lists[0].cache.data, "items")) == 2);
  cJSON_Delete(browser1); cJSON_Delete(browser2);
}
static void test_config_exclusive(void) {
  reset_test(); flow = (config_flow_t){.active = true, .step = 4, .revision = 8};
  assert(flow_step()); assert(ack && !strcmp(ack->cmd, "config.apply"));
  response("accepted", "{\"op_id\":91,\"timeout_ms\":15000}"); assert(pending[0]);
  uint32_t id; assert(bt_uart_submit("bt.scan.start", NULL, &id) == ESP_OK);
  caches[0].wanted = true; host_time += 12000; unsigned before = written_count;
  run_steps(1);
  assert(!ack && pending[0] && commands->count == 1 && written_count == before);
  assert(online); // A long apply must not trigger the ordinary 7s link timeout.
}
static void test_volume_handover_and_coalescing(void) {
  reset_test(); seed_cache(&caches[0], "{\"ready\":true,\"bt_state\":\"connected\",\"peer\":\"68:52:10:73:8F:22\",\"conn_id\":1,\"stream_state\":\"idle\"}");
  conn_id = 1; has_volume = volume_sync = gain_zero = true;
  seed_cache(&volume_cache, "{\"avrcp_connected\":true,\"absolute_volume_supported\":true,\"timed_out\":false,\"volume\":20}");
  volume_dirty = true; begin_handover();
  assert(!handle_volume(host_time) && !ack);
  bt_output_policy_report_applied_q15(0);
  assert(!handle_volume(host_time)); host_time += 49;
  assert(!handle_volume(host_time) && !ack); host_time += 1;
  assert(handle_volume(host_time) && ack && !strcmp(ack->cmd, "bt.volume.set"));
  response("accepted", "{\"op_id\":92,\"timeout_ms\":2000}");
  parse_message("{\"v\":1,\"type\":\"evt\",\"boot\":\"0123456789abcdef\",\"seq\":1,\"event\":\"op.complete\",\"data\":{\"op_id\":92,\"request_id\":10,\"cmd\":\"bt.volume.set\",\"ok\":true,\"result\":{\"volume\":64,\"avrcp_connected\":true,\"absolute_volume_supported\":true,\"timed_out\":false}}}");
  assert(bt_output_policy_get_mode() == BT_OUTPUT_PHYSICAL && !volume_dirty);
  bt_uart_volume_changed(-12.0f); assert(!handle_volume(host_time));
  host_time += 50; bt_uart_volume_changed(-9.0f); assert(!handle_volume(host_time));
  host_time += 99; assert(!handle_volume(host_time));
  ++host_time; assert(handle_volume(host_time) && ack && num(ack->args, "volume") == 89);
}
static void seed_connected(void) {
  bt_uart_output_progress(44100, 16);
  seed_cache(&caches[0], "{\"ready\":true,\"bt_state\":\"connected\",\"peer\":\"68:52:10:73:8F:22\",\"conn_id\":1,\"stream_state\":\"idle\",\"discovering\":false}");
  conn_id = 1; last_status = host_time;
}
static void complete_event(uint32_t operation, uint32_t request, const char *command) {
  char text[1024];
  snprintf(text, sizeof(text), "{\"v\":1,\"type\":\"evt\",\"boot\":\"%s\",\"seq\":%u,\"event\":\"op.complete\",\"data\":{\"op_id\":%u,\"request_id\":%u,\"cmd\":\"%s\",\"ok\":true,\"result\":{\"reported_volume\":64,\"avrcp_connected\":true,\"absolute_volume_supported\":true,\"timed_out\":false}}}",
           boot, last_seq + 1, operation, request, command);
  parse_message(text);
}
static void test_fast_play_pause(void) {
  reset_test(); seed_connected(); bt_uart_set_playing(true); run_steps(1);
  assert(ack && !strcmp(ack->cmd, "stream.start")); uint32_t start = ack->id;
  response("accepted", "{\"op_id\":101,\"timeout_ms\":5000}");
  bt_uart_set_playing(false); run_steps(1);
  assert(!ack && request_exists("stream.start")); // Wait until start can be reconciled.
  complete_event(101, start, "stream.start");
  seed_cache(&caches[0], "{\"ready\":true,\"bt_state\":\"connected\",\"conn_id\":1,\"stream_state\":\"running\"}");
  run_steps(1); assert(ack && !strcmp(ack->cmd, "stream.stop")); uint32_t stop = ack->id;
  response("accepted", "{\"op_id\":102,\"timeout_ms\":5000}");
  bt_uart_set_playing(true); run_steps(1); assert(!ack && request_exists("stream.stop"));
  complete_event(102, stop, "stream.stop"); seed_connected(); run_steps(1);
  assert(ack && !strcmp(ack->cmd, "stream.start"));
}
static void test_finite_input_retry(void) {
  reset_test(); seed_connected(); bt_uart_set_playing(true); run_steps(1);
  const uint32_t waits[] = {1000, 2000, 5000};
  for (unsigned attempt = 0; attempt < 4; ++attempt) {
    assert(ack && !strcmp(ack->cmd, "stream.start"));
    char text[512];
    snprintf(text, sizeof(text), "{\"v\":1,\"type\":\"rsp\",\"boot\":\"%s\",\"id\":%u,\"cmd\":\"stream.start\",\"phase\":\"error\",\"error\":{\"code\":\"AUDIO_ERROR\"}}", boot, ack->id);
    parse_message(text); assert(!ack && input_fault);
    if (attempt < 3) {
      assert(next_input == host_time + waits[attempt]);
      host_time = next_input; seed_connected(); run_steps(1);
      assert(input_retries == attempt + 1);
    } else assert(!next_input && !strncmp(inhibit, "I2S_INPUT", 9));
  }
  seed_connected(); run_steps(1); assert(!ack);
}
static void test_volume_late_and_fallback(void) {
  reset_test(); seed_connected(); volume_sync = has_volume = true;
  seed_cache(&volume_cache, "{\"avrcp_connected\":true,\"absolute_volume_supported\":true,\"timed_out\":false}");
  begin_handover(); bt_output_policy_report_applied_q15(0); volume_busy = true;
  request_t *request = make_request("bt.volume.set", one_number("volume", 64), VOLUME, 0, 0);
  cJSON *off = cJSON_Parse("{\"volume_sync\":false}"); commit_local_settings(off); cJSON_Delete(off);
  cJSON *result = cJSON_Parse("{\"reported_volume\":64,\"avrcp_connected\":true,\"absolute_volume_supported\":true}");
  finish_request(request, true, result, NULL); cJSON_Delete(result);
  assert(!volume_busy && bt_output_policy_get_mode() == BT_OUTPUT_HOLD);
  assert(!handle_volume(host_time)); host_time += 50; assert(!handle_volume(host_time));
  assert(bt_output_policy_get_mode() == BT_OUTPUT_SOFTWARE && !strcmp(volume_reason, "sync_disabled"));

  volume_sync = true; sync_fault = false; begin_handover();
  volume_failed("VOLUME_TIMEOUT"); bt_output_policy_report_applied_q15(0);
  assert(!handle_volume(host_time)); host_time += 50; assert(!handle_volume(host_time));
  assert(bt_output_policy_get_mode() == BT_OUTPUT_SOFTWARE && sync_fault);
  assert(!strcmp(volume_reason, "VOLUME_TIMEOUT"));
}
static void test_stale_volume_busy(void) {
  reset_test(); seed_connected(); volume_busy = true;
  assert(send_request(make_request("bt.volume.set", one_number("volume", 64), VOLUME, 0, 0)));
  response("accepted", "{\"op_id\":103,\"timeout_ms\":2000}");
  cJSON *new_connection = cJSON_Parse("{\"ready\":true,\"bt_state\":\"connected\",\"conn_id\":2,\"peer\":\"11:22:33:44:55:66\",\"stream_state\":\"idle\"}");
  update_summary(new_connection); cJSON_Delete(new_connection);
  complete_event(103, 10, "bt.volume.set");
  assert(!volume_busy && bt_output_policy_get_mode() == BT_OUTPUT_HOLD);
}
static void test_speaker_button_no_feedback_loop(void) {
  reset_test(); seed_connected(); volume_sync = has_volume = true;
  volume_dirty = false; bt_output_policy_set_mode(BT_OUTPUT_PHYSICAL);
  parse_message("{\"v\":1,\"type\":\"evt\",\"boot\":\"0123456789abcdef\",\"seq\":1,\"event\":\"bt.volume.changed\",\"data\":{\"conn_id\":1,\"reported_volume\":100,\"avrcp_connected\":true,\"absolute_volume_supported\":true,\"timed_out\":false}}");
  assert(!volume_dirty && num(volume_cache.data, "reported_volume") == 100);
  assert(!handle_volume(host_time) && !ack && bt_output_policy_get_mode() == BT_OUTPUT_PHYSICAL);
}
static void test_mode_generation_rejects_late_release(void) {
  reset_test(); seed_connected(); volume_sync = has_volume = true;
  begin_handover();
  request_t *old = make_request("bt.volume.set", one_number("volume", 64), VOLUME, 0, 0);
  cJSON *off = cJSON_Parse("{\"volume_sync\":false}"); commit_local_settings(off); cJSON_Delete(off);
  cJSON *on = cJSON_Parse("{\"volume_sync\":true}"); commit_local_settings(on); cJSON_Delete(on);
  cJSON *result = cJSON_Parse("{\"conn_id\":1,\"reported_volume\":64,\"avrcp_connected\":true,\"absolute_volume_supported\":true}");
  finish_request(old, true, result, NULL); cJSON_Delete(result);
  assert(bt_output_policy_get_mode() == BT_OUTPUT_HOLD && volume_dirty);
}
static void test_offline_settings_and_fallback(void) {
  reset_test(); online = false; auto_connect = volume_sync = true; last_hello = host_time;
  begin_handover(); bt_output_policy_report_applied_q15(0);
  cJSON *args = cJSON_Parse("{\"volume_sync\":false,\"auto_connect\":false}"); uint32_t id;
  assert(bt_uart_submit("settings.set", args, &id) == ESP_OK); cJSON_Delete(args);
  run_steps(5);
  assert(!volume_sync && !auto_connect && !strcmp(host_find(id)->state, "done"));
  assert(bt_output_policy_get_mode() == BT_OUTPUT_SOFTWARE);
}
static void test_output_health_gates_start(void) {
  reset_test(); seed_connected(); bt_uart_set_playing(true); output_progress_ms = 0;
  run_steps(1); assert(!ack);
  bt_uart_output_progress(44100, 16); run_steps(1);
  assert(ack && !strcmp(ack->cmd, "stream.start"));
}
static void test_recovered_error_and_current_reason(void) {
  reset_test(); volume_sync = true;
  strlcpy(volume_reason, "transmitter_offline", sizeof(volume_reason));
  assert(!handle_volume(host_time));
  assert(!strcmp(volume_reason, "speaker_disconnected"));
  assert(!muted_handover && bt_output_policy_get_mode() == BT_OUTPUT_SOFTWARE);
  online = false; assert(!handle_volume(host_time));
  assert(!strcmp(volume_reason, "transmitter_offline"));
  online = true; ready = false; assert(!handle_volume(host_time));
  assert(!strcmp(volume_reason, "transmitter_not_ready"));
  ready = true; assert(!handle_volume(host_time));
  assert(!strcmp(volume_reason, "speaker_disconnected"));

  finish_request(make_request("config.get", NULL, NORMAL, 0, 0), false, NULL, NULL);
  assert(!strcmp(last_error, "config.get: UART_UNCERTAIN"));
  finish_request(make_request("status.get", NULL, NORMAL, 0, 0), true, NULL, NULL);
  assert(!strcmp(last_error, "config.get: UART_UNCERTAIN"));
  finish_request(make_request("config.get", NULL, NORMAL, 0, 0), true, NULL, NULL);
  assert(!last_error[0]);

  cJSON *error = error_json("AUTH_FAILED", "test failure");
  finish_request(make_request("bt.connect", NULL, NORMAL, 0, 0), false, NULL, error); cJSON_Delete(error);
  assert(!strcmp(last_error, "bt.connect: AUTH_FAILED"));
  assert(send_request(make_request("bt.connect", NULL, NORMAL, 0, 0)));
  response("accepted", "{\"op_id\":205,\"timeout_ms\":30000}");
  assert(!strcmp(last_error, "bt.connect: AUTH_FAILED")); // ACK is not completion.
  complete_event(205, 10, "bt.connect"); assert(!last_error[0]);
}
static void test_track_progress_bridge(void) {
  reset_test(); seed_connected();
  bt_uart_track_update(NULL, true, 1200, 253000);
  bt_uart_track_update("Song A", false, 0, 0);
  uint32_t initial_position, initial_duration;
  track_snapshot(host_time, &initial_position, &initial_duration);
  assert(initial_position == 1200 && initial_duration == 253000);
  bt_uart_track_update("Song A", true, 1200, 253000);
  assert(!send_track(host_time)); /* Old firmware feature gating. */
  has_track = true; bt_uart_set_playing(true);
  assert(send_track(host_time) && ack && !strcmp(ack->cmd, "bt.track.set"));
  assert(num(ack->args, "position_ms") == 1200);
  size_t wire_size = written_lengths[0];
  bt_uart_track_update("Song A", true, 5000, 253000);
  host_time += 500; run_steps(1);
  assert(written_lengths[1] == wire_size && !memcmp(written_frames[0], written_frames[1], wire_size));
  response("done", "{\"conn_id\":1,\"position_ms\":1200,\"duration_ms\":253000}");
  assert(track_sent_generation != track_generation); /* New metadata survives old ACK. */
  host_time += 1000; last_status = last_rx = host_time;
  assert(send_track(host_time)); assert(num(ack->args, "position_ms") >= 6500);
  response("done", "{\"conn_id\":1}");
  bt_uart_set_playing(false); uint32_t position, duration;
  track_snapshot(host_time, &position, &duration); uint32_t paused = position;
  host_time += 1200000; track_snapshot(host_time, &position, &duration);
  assert(position == paused && duration == 253000);
  bt_uart_track_update("Song B", false, 0, 0);
  track_snapshot(host_time, &position, &duration);
  assert(position == MEDIA_TIME_UNKNOWN && duration == MEDIA_TIME_UNKNOWN);
  assert(send_track(host_time) && cJSON_IsNull(field(ack->args, "position_ms")));
  response("done", "{\"conn_id\":1}");
  bt_uart_track_update("Song B", true, 0, 7000);
  reset_link("2222222222222222");
  assert(!has_track && !track_sent_conn && !track_cache.data);
  track_snapshot(host_time, &position, &duration); assert(position == 0 && duration == 7000);
  bt_uart_track_reset(); track_snapshot(host_time, &position, &duration);
  assert(position == MEDIA_TIME_UNKNOWN);
  bt_uart_track_update(NULL, true, 8000, 7000);
  track_snapshot(host_time, &position, &duration);
  assert(position == MEDIA_TIME_UNKNOWN && duration == 7000);
}
static void test_connected_name_identity(void) {
  reset_test();
  seed_cache(&lists[1].cache,"{\"items\":[{\"address\":\"AA:BB:CC:DD:EE:01\",\"name\":\"Wrong speaker\"},{\"address\":\"AA:BB:CC:DD:EE:02\",\"name\":\"Correct speaker\"}]}");
  seed_cache(&caches[0],"{\"bt_state\":\"connected\",\"peer\":\"AA:BB:CC:DD:EE:02\"}");
  update_peer_name();assert(named_connected&&!strcmp(named_speaker,"Correct speaker"));
  replace(caches[0].data,"peer_name",cJSON_CreateString("Fresh remote name"));update_peer_name();assert(!strcmp(named_speaker,"Fresh remote name"));
  online=false;update_peer_name();assert(!named_connected&&!named_speaker[0]);
  online=true;seed_cache(&caches[0],"{\"bt_state\":\"connected\",\"peer\":\"AA:BB:CC:DD:EE:03\"}");
  update_peer_name();assert(named_connected&&!named_speaker[0]);
}
static void test_track_metadata_bridge(void) {
  reset_test(); seed_connected();
  bt_uart_media_update(NULL, "Artist A", "Album A", true, 1200, 9000);
  bt_uart_media_update("Song A", NULL, NULL, false, 0, 0);
  uint32_t position, duration;
  track_snapshot(host_time, &position, &duration);
  assert(position == 1200 && duration == 9000);
  assert(!strcmp(track_artist, "Artist A") && !strcmp(track_album, "Album A"));
  /* The old hook treats an absent/empty title as a progress-only update. */
  bt_uart_track_update("", false, 0, 0);assert(!strcmp(track_title, "Song A"));
  has_track = true;
  assert(send_track(host_time));
  assert(!field(ack->args, "title") && !field(ack->args, "artist") && !field(ack->args, "album"));
  response("done", "{\"conn_id\":1}");
  has_metadata = true;host_time += 1000;
  bt_uart_media_update("Song B", NULL, NULL, true, 300, 10000);
  track_snapshot(host_time, &position, &duration);
  assert(position == 300 && duration == 10000 && !track_artist[0] && !track_album[0]);
  assert(send_track(host_time));
  assert(!strcmp(str(ack->args, "title"), "Song B"));
  assert(cJSON_IsString(field(ack->args, "artist")) && !str(ack->args, "artist")[0]);
  bt_uart_media_update(NULL, "Artist B", "Album B", false, 0, 0);
  response("done", "{\"conn_id\":1}");
  assert(track_sent_generation != track_generation);
  host_time += 1000;assert(send_track(host_time));
  assert(!strcmp(str(ack->args, "artist"), "Artist B") && !strcmp(str(ack->args, "album"), "Album B"));
  response("done", "{\"conn_id\":1}");
  bt_uart_media_update(NULL, "", NULL, false, 0, 0);
  assert(!track_artist[0] && !strcmp(track_album, "Album B"));
  bt_uart_media_update("Song C", NULL, NULL, false, 0, 0);
  track_snapshot(host_time, &position, &duration);
  assert(position == MEDIA_TIME_UNKNOWN && duration == MEDIA_TIME_UNKNOWN && !track_album[0]);
  bt_uart_media_update("", NULL, NULL, false, 0, 0);assert(!track_title[0]);
  char long_title[105];memset(long_title, 'A', 95);memcpy(long_title + 95, "\xe4\xb8\xadZ", 5);
  bt_uart_media_update(long_title, "Artist", "Album", false, 0, 0);
  assert(strlen(track_title) == 95);
  bt_uart_track_reset();
  assert(!track_title[0] && !track_artist[0] && !track_album[0]);
  reset_link("3333333333333333");assert(!has_track && !has_metadata);
  assert(send_request(make_request("system.hello", NULL, HELLO, 0, 0)));
  response("done", "{\"ready\":true,\"protocol\":\"A2DP-UART/1.2\",\"next_id\":313,\"features\":[\"avrcp_playback_position\",\"avrcp_metadata\"]}");
  assert(has_track && has_metadata);
}
static void test_night_physical_volume(void) {
  reset_test(); seed_connected(); volume_sync = has_volume = true;
  volume_dirty = false; bt_output_policy_set_mode(BT_OUTPUT_PHYSICAL);
  seed_cache(&volume_cache,"{\"reported_volume\":100,\"avrcp_connected\":true,\"absolute_volume_supported\":true}");
  host_night_limit = 60;
  assert(handle_volume(host_time) && num(ack->args,"volume") == 92);
  response("done","{\"reported_volume\":92,\"avrcp_connected\":true,\"absolute_volume_supported\":true}");
  host_time += 100;
  assert(handle_volume(host_time) && num(ack->args,"volume") == 84);
  response("done","{\"reported_volume\":84,\"avrcp_connected\":true,\"absolute_volume_supported\":true}");
  host_time += 100;
  assert(handle_volume(host_time) && num(ack->args,"volume") == 76);
  response("done","{\"reported_volume\":76,\"avrcp_connected\":true,\"absolute_volume_supported\":true}");
  host_time += 100; assert(!handle_volume(host_time));
  host_night_limit = 100; assert(!handle_volume(host_time));
  parse_message("{\"v\":1,\"type\":\"evt\",\"boot\":\"0123456789abcdef\",\"seq\":1,\"event\":\"bt.volume.changed\",\"data\":{\"conn_id\":1,\"reported_volume\":77,\"reason\":\"notification\"}}");
  assert(host_user_volume_changes == 1);
  parse_message("{\"v\":1,\"type\":\"evt\",\"boot\":\"0123456789abcdef\",\"seq\":2,\"event\":\"bt.volume.changed\",\"data\":{\"conn_id\":1,\"reported_volume\":76,\"reason\":\"set_response\"}}");
  assert(host_user_volume_changes == 1);
  host_night_limit = 0; begin_handover();
  bt_output_policy_report_applied_q15(0); quiet_at = host_time - 100;
  seed_cache(&volume_cache,"{\"reported_volume\":76,\"avrcp_connected\":true,\"absolute_volume_supported\":true}");
  assert(handle_volume(host_time) && num(ack->args,"volume") == 0);
  response("done","{\"reported_volume\":0,\"avrcp_connected\":true,\"absolute_volume_supported\":true}");
  assert(!volume_dirty && bt_output_policy_get_mode() == BT_OUTPUT_PHYSICAL);
}
static void test_source_identity(void) {
  reset_test();
  assert(!strcmp(source_name, "ANYPLAY-Cube-72D4"));
  identity_attempted = false;
  seed_cache(&active_config, "{\"active_valid\":true,\"config\":{\"device_name\":\"ESP32-A2DP\",\"codec\":{\"preference\":\"sbc\"}}}");
  assert(sync_source_identity() && flow.identity && flow.active);
  assert(flow_step() && flow.step == 2 && !ack); /* Already disconnected. */
  assert(flow_step() && !strcmp(ack->cmd, "config.get"));
  response("done", "{\"revision\":4,\"config\":{\"device_name\":\"ESP32-A2DP\",\"codec\":{\"preference\":\"sbc\"}}}");
  assert(flow.step == 3 && flow_step());
  const cJSON *patch = field(ack->args, "patch");
  assert(!strcmp(str(patch, "device_name"), "ANYPLAY-Cube-72D4"));
  assert(!field(patch, "i2s") && !field(field(patch, "codec"), "preference"));
  response("done", "{\"revision\":5}");
  assert(flow_step() && !strcmp(ack->cmd, "config.apply"));
  response("done", "{}");
  assert(flow_step() && !strcmp(str(ack->args, "view"), "active"));
  response("done", "{\"revision\":5,\"active_valid\":true,\"config\":{\"device_name\":\"ANYPLAY-Cube-72D4\",\"codec\":{\"preference\":\"sbc\"}}}");
  assert(flow_step() && !strcmp(ack->cmd, "config.save"));
  response("done", "{}");
  assert(flow_step() && !strcmp(str(ack->args, "view"), "saved"));
  response("done", "{\"revision\":5,\"config\":{\"device_name\":\"ANYPLAY-Cube-72D4\"}}");
  assert(!flow.active && !sync_source_identity());
  identity_attempted = false;
  assert(!sync_source_identity() && !flow.active); /* No repeated apply/save. */
  reset_test(); identity_attempted = false;
  seed_cache(&active_config, "{\"config\":{\"device_name\":\"old\"}}");
  assert(sync_source_identity()); flow.step = 2; assert(flow_step());
  response("done", "{\"revision\":3,\"config\":{\"device_name\":\"pending edit\"}}");
  assert(!flow.active && !ack); /* Preserve somebody else's staged changes. */
}

int main(void) {
  assert(bt_uart_init() == ESP_OK);
  test_exact_frame_retry(); test_partial_crc_and_restart_handshake(); test_pairing_priority(); test_missing_completion_recovery();
  test_restart_rejects_stale_completion(); test_shared_pagination(); test_config_exclusive();
  test_volume_handover_and_coalescing();
  test_fast_play_pause(); test_finite_input_retry(); test_volume_late_and_fallback();
  test_stale_volume_busy(); test_speaker_button_no_feedback_loop();
  test_mode_generation_rejects_late_release();
  test_offline_settings_and_fallback(); test_output_health_gates_start();
  test_recovered_error_and_current_reason();
  test_track_progress_bridge();
  test_track_metadata_bridge();
  test_connected_name_identity();
  test_night_physical_volume();
  test_source_identity();
  puts("Bluetooth UART coordinator tests passed"); return 0;
}
