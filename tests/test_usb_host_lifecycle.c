/* Production host adapter: no fake TX completion or packet timing claims. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#define __atomic_load_n(pointer, order)           (*(pointer))
#define __atomic_store_n(pointer, value, order)   (*(pointer) = (value))
#define __atomic_add_fetch(pointer, value, order) (*(pointer) += (value))
static int exchange_bool(void *pointer, int value) {
  unsigned char *p = pointer;
  int old = *p;
  *p = value;
  return old;
}
#define __atomic_exchange_n(pointer, value, order) exchange_bool(pointer, value)
#include "../main/audio/usb_host_output.c"

static uint64_t clock_ms;
static bool lock_busy, lock_held, queued, disconnect_during_write;
static output_event_t queued_event;
static esp_err_t write_result, stop_result;
static unsigned stops, closes, starts, driver_writes;
static uint32_t largest_wait;
static int16_t samples[704];
int64_t esp_timer_get_time(void) {
  return clock_ms * 1000;
}
void vTaskDelay(TickType_t ticks) {
  clock_ms += ticks;
}
SemaphoreHandle_t xSemaphoreCreateMutex(void) {
  return (void *)1;
}
int xSemaphoreTake(SemaphoreHandle_t h, TickType_t ticks) {
  (void)h;
  if (ticks != portMAX_DELAY && ticks > largest_wait)
    largest_wait = ticks;
  if (lock_busy)
    return 0;
  assert(!lock_held);
  lock_held = true;
  return 1;
}
int xSemaphoreGive(SemaphoreHandle_t h) {
  (void)h;
  assert(lock_held);
  lock_held = false;
  return 1;
}
void vSemaphoreDelete(SemaphoreHandle_t h) {
  (void)h;
}
QueueHandle_t xQueueCreate(unsigned capacity, unsigned item_size) {
  assert(capacity == 24 && item_size == sizeof(output_event_t));
  return (void *)1;
}
int xQueueSend(QueueHandle_t q, const void *event, TickType_t ticks) {
  (void)q;
  assert(ticks == 0);
  if (queued)
    return 0;
  queued_event = *(const output_event_t *)event;
  queued = true;
  return 1;
}
int xQueueReceive(QueueHandle_t q, void *event, TickType_t ticks) {
  (void)q;
  (void)ticks;
  workers_running = false; /* one deterministic worker iteration */
  if (!queued)
    return 0;
  *(output_event_t *)event = queued_event;
  queued = false;
  return 1;
}
void vQueueDelete(QueueHandle_t q) {
  (void)q;
}
esp_err_t usb_host_install(const usb_host_config_t *c) {
  (void)c;
  return ESP_OK;
}
esp_err_t usb_host_uninstall(void) {
  return ESP_OK;
}
esp_err_t usb_host_client_register(const usb_host_client_config_t *c,
                                   usb_host_client_handle_t *h) {
  (void)c;
  *h = (void *)2;
  return ESP_OK;
}
esp_err_t usb_host_client_deregister(usb_host_client_handle_t h) {
  (void)h;
  return ESP_OK;
}
esp_err_t usb_host_client_handle_events(usb_host_client_handle_t h,
                                        TickType_t t) {
  (void)h;
  (void)t;
  return ESP_OK;
}
esp_err_t usb_host_lib_handle_events(TickType_t t, uint32_t *flags) {
  (void)t;
  *flags = 0;
  return ESP_OK;
}
esp_err_t usb_host_device_free_all(void) {
  return ESP_OK;
}
esp_err_t usb_host_device_open(usb_host_client_handle_t h, uint8_t a,
                               usb_device_handle_t *out) {
  (void)h;
  (void)a;
  *out = (void *)3;
  return ESP_OK;
}
esp_err_t usb_host_device_close(usb_host_client_handle_t h,
                                usb_device_handle_t d) {
  (void)h;
  (void)d;
  assert(lock_held);
  return ESP_OK;
}
esp_err_t usb_host_device_info(usb_device_handle_t d, usb_device_info_t *i) {
  (void)d;
  memset(i, 0, sizeof(*i));
  i->speed = USB_SPEED_FULL;
  return ESP_OK;
}
esp_err_t usb_host_get_device_descriptor(usb_device_handle_t d,
                                         const usb_device_desc_t **out) {
  (void)d;
  static usb_device_desc_t desc;
  *out = &desc;
  return ESP_OK;
}
esp_err_t usb_host_get_active_config_descriptor(usb_device_handle_t d,
                                                const usb_config_desc_t **out) {
  (void)d;
  (void)out;
  return ESP_FAIL;
}
esp_err_t uac_host_install(const uac_host_driver_config_t *c) {
  (void)c;
  return ESP_OK;
}
esp_err_t uac_host_uninstall(void) {
  return ESP_OK;
}
esp_err_t uac_host_device_open(const uac_host_device_config_t *c,
                               uac_host_device_handle_t *h) {
  (void)c;
  *h = (void *)4;
  return ESP_OK;
}
esp_err_t uac_host_device_close(uac_host_device_handle_t h) {
  assert(h && lock_held);
  ++closes;
  return ESP_OK;
}
esp_err_t uac_host_get_device_info(uac_host_device_handle_t h,
                                   uac_host_dev_info_t *i) {
  (void)h;
  memset(i, 0, sizeof(*i));
  return ESP_OK;
}
esp_err_t uac_host_device_start(uac_host_device_handle_t h,
                                const uac_host_stream_config_t *c) {
  assert(h && lock_held);
  assert(c->channels == 2 && c->bit_resolution == 16);
  ++starts;
  return ESP_OK;
}
esp_err_t uac_host_device_stop(uac_host_device_handle_t h) {
  assert(h && lock_held);
  ++stops;
  return stop_result;
}
esp_err_t uac_host_device_write(uac_host_device_handle_t h, uint8_t *data,
                                uint32_t length, uint32_t timeout) {
  assert(h && lock_held && data && length % 4 == 0 && timeout <= 20);
  ++driver_writes;
  if (disconnect_during_write) {
    audio_event(h, UAC_HOST_DRIVER_EVENT_DISCONNECTED, NULL);
    assert(!usb_host_output_available() &&
           closes == 0); /* callback cannot free writer's handle */
  }
  return write_result;
}
static void tick(void) {
  workers_running = true;
  output_task(NULL);
  assert(!lock_held);
}
static void reset(void) {
  audio_device = (void *)4;
  probe_device = (void *)3;
  connected = compatible = probe_allowed = true;
  streaming = ready = active_requested = true;
  stopped = false;
  rate = 48000;
  event_overflow = abort_requested = write_fault_requested = retry_requested =
      flush_requested = false;
  fault_latched = stop_failed_latched = false;
  connection_failures = faults = write_failures = lock_failures = 0;
  queued = disconnect_during_write = lock_busy = lock_held = false;
  stops = closes = starts = driver_writes = largest_wait = 0;
  retry_at = clock_ms = 0;
  write_result = stop_result = ESP_OK;
}
int main(void) {
  assert(usb_host_output_init() == ESP_OK);
  reset();
  assert(usb_host_output_write(samples, 3, 20) == ESP_ERR_INVALID_ARG &&
         !driver_writes);
  lock_busy = true;
  for (int i = 0; i < 3; ++i)
    assert(usb_host_output_write(samples, sizeof(samples), 500) ==
           ESP_ERR_TIMEOUT);
  assert(!ready && write_fault_requested && largest_wait == 20 && !stops);
  lock_busy = false;
  tick();
  assert(stops == 1 && stopped && faults == 1 && retry_at == 30000);

  reset();
  write_result = ESP_ERR_TIMEOUT;
  for (int i = 0; i < 3; ++i)
    assert(usb_host_output_write(samples, sizeof(samples), 20) ==
           ESP_ERR_TIMEOUT);
  assert(!ready && !stops);
  tick();
  assert(stopped && stops == 1); /* deferred shutdown */
  for (int failure = 2; failure <= 3; ++failure) {
    clock_ms = retry_at;
    tick();
    assert(ready);
    for (int i = 0; i < 3; ++i)
      usb_host_output_write(samples, sizeof(samples), 20);
    tick();
    assert(connection_failures == (unsigned)failure);
  }
  assert(fault_latched && !strcmp(error_code, "device_faulted"));
  unsigned started = starts;
  clock_ms += 120000;
  tick();
  assert(starts == started && !ready);
  usb_host_output_retry();
  tick();
  assert(ready && !fault_latched && !connection_failures);

  reset();
  disconnect_during_write = true;
  assert(usb_host_output_write(samples, sizeof(samples), 20) == ESP_OK &&
         !closes);
  tick();
  assert(closes == 1 && audio_device == NULL && stopped && !connected);

  reset();
  stop_result = ESP_FAIL;
  usb_host_output_set_active(false);
  tick();
  assert(stops == 1 && stop_failed_latched && !stopped &&
         !strcmp(error_code, "stop_failed"));
  stop_result = ESP_OK;
  tick();
  assert(stops == 1 && !stopped); /* no false-success second stop */
  usb_host_output_retry();
  tick();
  assert(stop_failed_latched && !stopped);
  audio_event(audio_device, UAC_HOST_DRIVER_EVENT_DISCONNECTED, NULL);
  tick();
  assert(stopped && !stop_failed_latched && closes == 1 &&
         audio_device == NULL);

  reset();
  usb_host_output_flush();
  tick();
  assert(stops == 1 && starts == 1 && ready);
  puts("USB lifecycle passed: bounded lock/write failure, deferred stop, retry "
       "latch, unplug during write, failed-stop safety, flush");
  return 0;
}
