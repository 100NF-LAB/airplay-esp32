#include "usb_host_output.h"
#include "usb_output_policy.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "usb/usb_host.h"
#include "usb/uac_host.h"
#include <string.h>

static const char *TAG = "usb_output";
typedef enum {
  RAW_ADD,
  RAW_GONE,
  AUDIO_ADD,
  AUDIO_GONE,
  AUDIO_ERROR
} event_kind_t;
typedef struct {
  event_kind_t kind;
  uint8_t address, interface;
  void *handle;
} output_event_t;
static QueueHandle_t events;
static SemaphoreHandle_t device_lock;
static usb_host_client_handle_t probe_client;
static usb_device_handle_t probe_device;
static uac_host_device_handle_t audio_device;
static bool connected, compatible, streaming, probe_allowed;
static bool workers_running;
static TaskHandle_t control_task_handle;
static bool active_requested, ready, flush_requested, event_overflow,
    abort_requested, write_fault_requested, retry_requested;
static bool stopped = true;
static uint32_t lock_failures;
static uint8_t address;
static uint32_t rate, faults, write_failures, connection_failures;
static bool fault_latched, stop_failed_latched;
static uint64_t retry_at;
static char device_name[96];
static const char *error_code = "initializing";

static uint64_t now_ms(void) {
  return (uint64_t)esp_timer_get_time() / 1000;
}
static void post_event(output_event_t event) {
  if (!events || xQueueSend(events, &event, 0) != pdTRUE) {
    __atomic_store_n(&ready, false, __ATOMIC_RELEASE);
    __atomic_store_n(&event_overflow, true, __ATOMIC_RELEASE);
  }
}
static void raw_event(const usb_host_client_event_msg_t *event, void *arg) {
  (void)arg;
  if (event->event == USB_HOST_CLIENT_EVENT_NEW_DEV)
    post_event(
        (output_event_t){.kind = RAW_ADD, .address = event->new_dev.address});
  else {
    __atomic_store_n(&ready, false, __ATOMIC_RELEASE);
    post_event(
        (output_event_t){.kind = RAW_GONE, .handle = event->dev_gone.dev_hdl});
  }
}
static void audio_event(uac_host_device_handle_t handle,
                        uac_host_device_event_t event, void *arg) {
  (void)arg;
  if (event == UAC_HOST_DRIVER_EVENT_DISCONNECTED ||
      event == UAC_HOST_DEVICE_EVENT_TRANSFER_ERROR) {
    __atomic_store_n(&ready, false, __ATOMIC_RELEASE);
    post_event((output_event_t){
        .kind = event == UAC_HOST_DRIVER_EVENT_DISCONNECTED ? AUDIO_GONE
                                                            : AUDIO_ERROR,
        .handle = handle});
  }
}
static void driver_event(uint8_t addr, uint8_t iface,
                         uac_host_driver_event_t event, void *arg) {
  (void)arg;
  if (event == UAC_HOST_DRIVER_EVENT_TX_CONNECTED)
    post_event((output_event_t){
        .kind = AUDIO_ADD, .address = addr, .interface = iface});
}
static void stop_stream(void) {
  __atomic_store_n(&ready, false, __ATOMIC_RELEASE);
  /* Driver 1.5.0 can remain SUSPENDING after an endpoint failure. A second
   * stop may return OK without flushing; only disconnect resolves that state.
   */
  if (stop_failed_latched)
    return;
  if (audio_device && streaming &&
      uac_host_device_stop(audio_device) != ESP_OK) {
    stop_failed_latched = fault_latched = true;
    error_code = "stop_failed";
    return;
  }
  streaming = false;
  __atomic_store_n(&stopped, true, __ATOMIC_RELEASE);
}
static void close_audio(void) {
  stop_stream();
  if (stop_failed_latched)
    return;
  if (audio_device && uac_host_device_close(audio_device) != ESP_OK) {
    error_code = "close_failed";
    return;
  }
  audio_device = NULL;
  streaming = false;
  __atomic_store_n(&stopped, true, __ATOMIC_RELEASE);
}
static void fail_stream(const char *reason) {
  stop_stream();
  fault_latched = ++connection_failures >= 3 || stop_failed_latched;
  error_code = stop_failed_latched ? "stop_failed"
               : fault_latched     ? "device_faulted"
                                   : reason;
  ++faults;
  retry_at = now_ms() + 30000;
  write_failures = 0;
}
static bool probe(uint8_t addr) {
  if (probe_device)
    return addr == address && probe_allowed;
  if (usb_host_device_open(probe_client, addr, &probe_device) != ESP_OK)
    return false;
  address = addr;
  connected = true;
  compatible = false;
  probe_allowed = false;
  error_code = "unsupported_device";
  device_name[0] = 0;
  usb_device_info_t info;
  const usb_device_desc_t *desc;
  if (usb_host_device_info(probe_device, &info) != ESP_OK ||
      usb_host_get_device_descriptor(probe_device, &desc) != ESP_OK ||
      info.speed != USB_SPEED_FULL || info.parent.dev_hdl ||
      desc->bDeviceClass == 9)
    return false;
  probe_allowed = true;
  return true;
}
static void copy_product_name(const wchar_t *source) {
  /* USB strings are UTF-16 values stored in wchar_t by this driver. */
  size_t used = 0;
  for (size_t i = 0; i < UAC_STR_DESC_MAX_LENGTH && source[i]; ++i) {
    uint32_t c = (uint32_t)source[i];
    if (c >= 0xd800 && c <= 0xdfff)
      continue;
    unsigned n = c < 0x80 ? 1 : c < 0x800 ? 2 : 3;
    if (used + n >= sizeof(device_name))
      break;
    if (n == 1)
      device_name[used++] = c >= 0x20 && c != 0x7f ? (char)c : ' ';
    else if (n == 2) {
      device_name[used++] = (char)(0xc0 | (c >> 6));
      device_name[used++] = (char)(0x80 | (c & 0x3f));
    } else {
      device_name[used++] = (char)(0xe0 | (c >> 12));
      device_name[used++] = (char)(0x80 | ((c >> 6) & 0x3f));
      device_name[used++] = (char)(0x80 | (c & 0x3f));
    }
  }
  device_name[used] = 0;
  if (!used)
    strcpy(device_name, "USB Audio");
}
static void open_audio(uint8_t addr, uint8_t iface) {
  if (audio_device || !probe(addr))
    return;
  const usb_config_desc_t *config;
  usb_pcm_format_t format;
  if (usb_host_get_active_config_descriptor(probe_device, &config) != ESP_OK ||
      !usb_pcm_select((const uint8_t *)config, config->wTotalLength, iface,
                      &format)) {
    error_code = "unsupported_format";
    return;
  }
  uac_host_device_config_t setup = {
      .addr = addr,
      .iface_num = iface,
      .buffer_size = (format.sample_rate / 100) * 4 * 3,
      .buffer_threshold = (format.sample_rate / 100) * 4,
      .callback = audio_event,
  };
  if (uac_host_device_open(&setup, &audio_device) != ESP_OK) {
    error_code = "open_failed";
    return;
  }
  uac_host_dev_info_t info = {0};
  if (uac_host_get_device_info(audio_device, &info) == ESP_OK)
    copy_product_name(info.iProduct);
  else
    strcpy(device_name, "USB Audio");
  compatible = true;
  __atomic_store_n(&rate, format.sample_rate, __ATOMIC_RELEASE);
  retry_at = 0;
  error_code = NULL;
}
static bool start_stream(void) {
  uac_host_stream_config_t config = {
      .channels = 2,
      .bit_resolution = 16,
      .sample_freq = rate,
  };
  __atomic_store_n(&stopped, false, __ATOMIC_RELEASE);
  if (uac_host_device_start(audio_device, &config) != ESP_OK) {
    fail_stream("start_failed");
    return false;
  }
  streaming = true;
  error_code = NULL;
  write_failures = 0;
  __atomic_store_n(&ready, true, __ATOMIC_RELEASE);
  return true;
}
static void library_task(void *arg) {
  (void)arg;
  while (__atomic_load_n(&workers_running, __ATOMIC_ACQUIRE)) {
    uint32_t flags;
    usb_host_lib_handle_events(portMAX_DELAY, &flags);
    if (flags & USB_HOST_LIB_EVENT_FLAGS_NO_CLIENTS)
      usb_host_device_free_all();
  }
  vTaskDelete(NULL);
}
static void output_task(void *arg) {
  (void)arg;
  while (__atomic_load_n(&workers_running, __ATOMIC_ACQUIRE)) {
    usb_host_client_handle_events(probe_client, 0);
    output_event_t event;
    bool received = xQueueReceive(events, &event, pdMS_TO_TICKS(10)) == pdTRUE;
    xSemaphoreTake(device_lock, portMAX_DELAY);
    if (__atomic_exchange_n(&event_overflow, false, __ATOMIC_ACQ_REL)) {
      close_audio();
      if (!audio_device && probe_device) {
        usb_host_device_close(probe_client, probe_device);
        probe_device = NULL;
      }
      connected = compatible = probe_allowed = false;
      error_code = "event_overflow";
      ++faults;
      retry_at = now_ms() + 30000;
    }
    if (__atomic_exchange_n(&retry_requested, false, __ATOMIC_ACQ_REL) &&
        !stop_failed_latched) {
      connection_failures = 0;
      fault_latched = false;
      retry_at = 0;
      write_failures = 0;
      __atomic_store_n(&lock_failures, 0, __ATOMIC_RELAXED);
    }
    if (__atomic_exchange_n(&write_fault_requested, false, __ATOMIC_ACQ_REL))
      fail_stream("write_failed");
    if (__atomic_exchange_n(&abort_requested, false, __ATOMIC_ACQ_REL))
      fail_stream("resampler_failed");
    if (received) {
      if (event.kind == RAW_ADD)
        probe(event.address);
      else if (event.kind == AUDIO_ADD)
        open_audio(event.address, event.interface);
      else if (event.kind == AUDIO_ERROR && event.handle == audio_device)
        fail_stream("transfer_failed");
      else if ((event.kind == AUDIO_GONE && event.handle == audio_device) ||
               (event.kind == RAW_GONE && event.handle == probe_device)) {
        /* Physical removal proves the old device can no longer emit USB
         * samples, even when an earlier stop transfer failed. */
        streaming = false;
        stop_failed_latched = false;
        __atomic_store_n(&stopped, true, __ATOMIC_RELEASE);
        close_audio();
        if (probe_device)
          usb_host_device_close(probe_client, probe_device);
        probe_device = NULL;
        connected = compatible = probe_allowed = false;
        device_name[0] = 0;
        error_code = NULL;
        retry_at = 0;
        connection_failures = 0;
        fault_latched = false;
      }
    }
    bool wanted = __atomic_load_n(&active_requested, __ATOMIC_ACQUIRE);
    if (audio_device && streaming &&
        (!wanted ||
         __atomic_exchange_n(&flush_requested, false, __ATOMIC_ACQ_REL)))
      stop_stream();
    if (audio_device && wanted && !streaming && !fault_latched &&
        now_ms() >= retry_at)
      start_stream();
    xSemaphoreGive(device_lock);
  }
  control_task_handle = NULL;
  vTaskDelete(NULL);
}
esp_err_t usb_host_output_init(void) {
  if (device_lock)
    return ESP_OK;
  device_lock = xSemaphoreCreateMutex();
  events = xQueueCreate(24, sizeof(output_event_t));
  if (!device_lock || !events) {
    error_code = "no_memory";
    return ESP_ERR_NO_MEM;
  }
  usb_host_config_t config = {.intr_flags = ESP_INTR_FLAG_LEVEL1};
  esp_err_t err = usb_host_install(&config);
  if (err != ESP_OK) {
    error_code = "host_unavailable";
    return err;
  }
  usb_host_client_config_t client = {
      .max_num_event_msg = 8,
      .async = {.client_event_callback = raw_event},
  };
  err = usb_host_client_register(&client, &probe_client);
  if (err != ESP_OK) {
    error_code = "host_unavailable";
    usb_host_uninstall();
    return err;
  }
  uac_host_driver_config_t uac = {
      .create_background_task = true,
      .task_priority = 6,
      .stack_size = 4096,
      .core_id = tskNO_AFFINITY,
      .callback = driver_event,
  };
  err = uac_host_install(&uac);
  if (err != ESP_OK) {
    error_code = "driver_unavailable";
    usb_host_client_deregister(probe_client);
    usb_host_uninstall();
    return err;
  }
  __atomic_store_n(&workers_running, true, __ATOMIC_RELEASE);
  if (xTaskCreate(output_task, "usb_audio_ctl", 4096, NULL, 4,
                  &control_task_handle) != pdPASS) {
    error_code = "no_memory";
    __atomic_store_n(&workers_running, false, __ATOMIC_RELEASE);
    uac_host_uninstall();
    usb_host_client_deregister(probe_client);
    usb_host_uninstall();
    return ESP_ERR_NO_MEM;
  }
  /* Start enumeration only after both clients and the control task exist. */
  if (xTaskCreate(library_task, "usb_host", 3072, NULL, 6, NULL) != pdPASS) {
    error_code = "no_memory";
    __atomic_store_n(&workers_running, false, __ATOMIC_RELEASE);
    while (control_task_handle)
      vTaskDelay(1);
    uac_host_uninstall();
    usb_host_client_deregister(probe_client);
    usb_host_uninstall();
    return ESP_ERR_NO_MEM;
  }
  error_code = NULL;
  ESP_LOGI(TAG, "UAC1 host ready: direct stereo PCM16, 44.1/48 kHz");
  return ESP_OK;
}
void usb_host_output_set_active(bool active) {
  __atomic_store_n(&active_requested, active, __ATOMIC_RELEASE);
}
bool usb_host_output_available(void) {
  return __atomic_load_n(&ready, __ATOMIC_ACQUIRE);
}
bool usb_host_output_stopped(void) {
  return __atomic_load_n(&stopped, __ATOMIC_ACQUIRE);
}
uint32_t usb_host_output_sample_rate(void) {
  return __atomic_load_n(&rate, __ATOMIC_ACQUIRE);
}
esp_err_t usb_host_output_write(const int16_t *pcm, size_t bytes,
                                uint32_t timeout_ms) {
  if (!pcm || !bytes || bytes % 4)
    return ESP_ERR_INVALID_ARG;
  if (!device_lock || !usb_host_output_available())
    return ESP_ERR_INVALID_STATE;
  if (timeout_ms > 20)
    timeout_ms = 20;
  if (!xSemaphoreTake(device_lock, pdMS_TO_TICKS(timeout_ms))) {
    if (__atomic_add_fetch(&lock_failures, 1, __ATOMIC_RELAXED) >= 3) {
      __atomic_store_n(&ready, false, __ATOMIC_RELEASE);
      __atomic_store_n(&write_fault_requested, true, __ATOMIC_RELEASE);
    }
    return ESP_ERR_TIMEOUT;
  }
  __atomic_store_n(&lock_failures, 0, __ATOMIC_RELAXED);
  esp_err_t err = audio_device && streaming
                      ? uac_host_device_write(audio_device, (uint8_t *)pcm,
                                              bytes, pdMS_TO_TICKS(timeout_ms))
                      : ESP_ERR_INVALID_STATE;
  if (err == ESP_OK)
    write_failures = 0;
  else if (++write_failures >= 3) {
    /* Control transfers and endpoint shutdown belong to the control worker,
     * never the real-time PCM task. Its lock keeps the handle alive here. */
    __atomic_store_n(&ready, false, __ATOMIC_RELEASE);
    __atomic_store_n(&write_fault_requested, true, __ATOMIC_RELEASE);
  }
  xSemaphoreGive(device_lock);
  return err;
}
void usb_host_output_flush(void) {
  __atomic_store_n(&flush_requested, true, __ATOMIC_RELEASE);
}
void usb_host_output_abort(void) {
  __atomic_store_n(&ready, false, __ATOMIC_RELEASE);
  __atomic_store_n(&abort_requested, true, __ATOMIC_RELEASE);
}
void usb_host_output_retry(void) {
  __atomic_store_n(&retry_requested, true, __ATOMIC_RELEASE);
}
cJSON *usb_host_output_get_status(void) {
  if (!device_lock || !xSemaphoreTake(device_lock, pdMS_TO_TICKS(30)))
    return NULL;
  cJSON *json = cJSON_CreateObject();
  if (json) {
    cJSON_AddBoolToObject(json, "connected", connected);
    cJSON_AddBoolToObject(json, "compatible", compatible);
    cJSON_AddBoolToObject(json, "ready", usb_host_output_available());
    cJSON_AddStringToObject(json, "name", device_name);
    cJSON_AddNumberToObject(json, "rate", rate);
    cJSON_AddNumberToObject(json, "faults", faults);
    cJSON_AddBoolToObject(json, "fault_latched", fault_latched);
    cJSON_AddNumberToObject(json, "retry_in_ms",
                            retry_at > now_ms() ? retry_at - now_ms() : 0);
    if (error_code)
      cJSON_AddStringToObject(json, "error", error_code);
    else
      cJSON_AddNullToObject(json, "error");
  }
  xSemaphoreGive(device_lock);
  return json;
}
