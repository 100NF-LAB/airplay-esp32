#include "connect_service.h"
#include "connect_crypto.h"
#include "connect_ota.h"
#include "bt_uart.h"
#include "hostname.h"
#include "settings.h"
#include "wifi.h"
#include "web_server.h"
#include "led.h"
#include "esp_app_desc.h"
#include "esp_crt_bundle.h"
#include "esp_efuse.h"
#include "esp_efuse_table.h"
#include "esp_idf_version.h"
#if ESP_IDF_VERSION_MAJOR < 6
#include "esp_flash_encrypt.h"
#endif
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "esp_secure_boot.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "mbedtls/base64.h"
#include "nvs.h"
#include "sdkconfig.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(CONFIG_ANYPLAY_PRODUCTION) && \
    (!defined(CONFIG_SECURE_BOOT_V2_ENABLED) || \
     !defined(CONFIG_SECURE_FLASH_ENCRYPTION_MODE_RELEASE) || \
     !defined(CONFIG_NVS_ENCRYPTION))
#error "Production requires Secure Boot V2, Release Flash Encryption and NVS encryption"
#endif

static SemaphoreHandle_t lock;
static QueueHandle_t jobs;
static bool identity_ok, allowed, trusted_time, busy, developer;
static int64_t server_epoch, epoch_at, expires_at, issued_at, lease_serial;
static int64_t next_presence, next_attempt;
static char boot_nonce[33], csrf[33], channel[24] = "stable";
static char message[96] = "Starting", progress[64];
static char *lease;
static cJSON *offers, *agreement;
typedef struct { char action[20]; cJSON *args; } job_t;
static bool required(void) {
#ifdef CONFIG_ANYPLAY_PRODUCTION
  return true;
#else
  return false;
#endif
}
static const char *profile(void) {
#ifdef CONFIG_ANYPLAY_PRODUCTION
  return "production";
#elif defined(CONFIG_ANYPLAY_SECURITY_TEST)
  return "security-test";
#else
  return "development";
#endif
}
bool connect_service_authorized(void) {
  return !required() || __atomic_load_n(&allowed, __ATOMIC_ACQUIRE);
}
bool connect_service_restricted(void) {
  return required() && !connect_service_authorized();
}
static int64_t clock_now(void) {
  return trusted_time ? server_epoch + (esp_timer_get_time() - epoch_at) / 1000000 : 0;
}
static void note(const char *text) {
  xSemaphoreTake(lock, portMAX_DELAY);
  strlcpy(message, text, sizeof(message));
  xSemaphoreGive(lock);
}
static void save_text(const char *key, const char *value) {
  nvs_handle_t h;
  if (nvs_open("connect", NVS_READWRITE, &h) == ESP_OK) {
    nvs_set_str(h, key, value); nvs_commit(h); nvs_close(h);
  }
}
static char *load_text(const char *key) {
  nvs_handle_t h; size_t n = 0; char *value = NULL;
  if (nvs_open("connect", NVS_READONLY, &h) == ESP_OK) {
    if (nvs_get_str(h, key, NULL, &n) == ESP_OK && n && n < 24000) {
      value = malloc(n);
      if (value && nvs_get_str(h, key, value, &n) != ESP_OK) { free(value); value = NULL; }
    }
    nvs_close(h);
  }
  return value;
}
static char *url_for(const char *action) {
  const char *base = CONFIG_ANYPLAY_CLOUD_URL;
  if (strncmp(base, "https://", 8)) return NULL;
  size_t n = strlen(base) + strlen(action) + 20;
  char *url = malloc(n);
  if (url) snprintf(url, n, "%s/v1/device/%s", base, action);
  return url;
}
static cJSON *http_json(const char *action, const cJSON *body) {
  char *url = url_for(action), *text = cJSON_PrintUnformatted(body);
  if (!url || !text) { free(url); free(text); return NULL; }
  esp_http_client_config_t config = {.url = url, .timeout_ms = 8000,
      .crt_bundle_attach = esp_crt_bundle_attach, .disable_auto_redirect = true};
  esp_http_client_handle_t client = esp_http_client_init(&config);
  cJSON *response = NULL;
  if (!client) goto done;
  esp_http_client_set_method(client, HTTP_METHOD_POST);
  esp_http_client_set_header(client, "Content-Type", "application/json");
  if (esp_http_client_open(client, strlen(text)) != ESP_OK) goto close;
  if (esp_http_client_write(client, text, strlen(text)) != strlen(text)) goto close;
  int64_t length = esp_http_client_fetch_headers(client);
  int status = esp_http_client_get_status_code(client);
  if (status != 200 || length > 65536) goto close;
  char *buffer = calloc(1, 65537);
  if (buffer) {
    size_t used = 0;
    while (used < 65536) {
      int n = esp_http_client_read(client, buffer + used, 65536 - used);
      if (n <= 0) break;
      used += n;
    }
    if (used && (length < 0 || used == length))
      response = cJSON_ParseWithLength(buffer, used);
    free(buffer);
  }
close:
  esp_http_client_cleanup(client);
done:
  free(url); free(text);
  return response;
}
static cJSON *request_payload(const char *action, const cJSON *args) {
  cJSON *challenge = cJSON_CreateObject();
  cJSON_AddStringToObject(challenge, "device_id", connect_identity("device_id"));
  cJSON_AddStringToObject(challenge, "action", action);
  cJSON *r = http_json("challenge", challenge);
  cJSON_Delete(challenge);
  if (!r || !*connect_json_string(r, "nonce")) { cJSON_Delete(r); return NULL; }
  cJSON *payload = args ? cJSON_Duplicate(args, true) : cJSON_CreateObject();
  cJSON_AddStringToObject(payload, "action", action);
  cJSON_AddStringToObject(payload, "nonce", connect_json_string(r, "nonce"));
  cJSON_Delete(r);
  if (!strcmp(action, "verify")) {
    cJSON_AddStringToObject(payload, "pair_id", connect_identity("pair_id"));
    char *raw = cJSON_PrintUnformatted(payload);
    char *encoded = raw ? connect_base64(raw, strlen(raw)) : NULL;
    cJSON *args_peer = cJSON_CreateObject(), *proof = NULL;
    if (encoded) cJSON_AddStringToObject(args_peer, "payload", encoded);
    esp_err_t err = encoded ? bt_uart_cloud_call("cloud.proof", args_peer, &proof, 6000) : ESP_FAIL;
    free(raw); free(encoded); cJSON_Delete(args_peer);
    if (err != ESP_OK || !proof) { cJSON_Delete(proof); cJSON_Delete(payload); return NULL; }
    cJSON_AddItemToObject(payload, "peer_proof", proof);
  }
  cJSON *signed_request = connect_sign(payload);
  cJSON_Delete(payload);
  return signed_request;
}
static cJSON *request(const char *action, const cJSON *args) {
  cJSON *body = request_payload(action, args);
  cJSON *result = body ? http_json(action, body) : NULL;
  cJSON_Delete(body);
  return result;
}
static bool send_token(const char *command, const char *token) {
  cJSON *args = cJSON_CreateObject(), *reply = NULL;
  cJSON_AddStringToObject(args, "token", token);
  bool ok = bt_uart_cloud_call(command, args, &reply, 6000) == ESP_OK;
  cJSON_Delete(reply); cJSON_Delete(args);
  return ok;
}
static bool apply_lease(const char *token) {
  cJSON *j = connect_verify_token(token, connect_identity("cloud_public_key"));
  int64_t at = clock_now(), issued = connect_json_int(j, "issued_at");
  int64_t expiry = connect_json_int(j, "expires_at");
  int64_t serial = connect_json_int(j, "serial");
  bool matches = j && !strcmp(connect_json_string(j, "type"), "lease") &&
      !strcmp(connect_json_string(j, "pair_id"), connect_identity("pair_id")) &&
      !strcmp(connect_json_string(j, CONNECT_CONTROLLER_ROLE "_id"),
              connect_identity("device_id")) &&
      !strcmp(connect_json_string(j, "wroom_id"), connect_identity("peer_id")) &&
      serial >= lease_serial;
  if (matches && !strcmp(connect_json_string(j, "status"), "revoked")) {
    __atomic_store_n(&allowed, false, __ATOMIC_RELEASE);
    lease_serial = serial;
    led_set_authorization_fault(required());
    send_token("cloud.authorize", token);
    save_text("lease", token);
    note("Device authorization revoked");
    cJSON_Delete(j);
    return false;
  }
  bool valid = matches && trusted_time && issued > 0 && issued <= at + 60 &&
      expiry > at && expiry <= issued + 48 * 3600 &&
      !strcmp(connect_json_string(j, "status"), "active");
  if (valid) valid = send_token("cloud.authorize", token);
  if (valid) {
    char *copy = strdup(token);
    if (!copy) { cJSON_Delete(j); return false; }
    xSemaphoreTake(lock, portMAX_DELAY);
    free(lease); lease = copy;
    issued_at = issued; expires_at = expiry; lease_serial = serial;
    xSemaphoreGive(lock);
    save_text("lease", lease);
    __atomic_store_n(&allowed, true, __ATOMIC_RELEASE);
    led_set_authorization_fault(false);
    note("Activated");
  }
  cJSON_Delete(j);
  return valid;
}
static bool sync_time(const cJSON *hello) {
  const char *peer_nonce = connect_json_string(hello, "boot_nonce");
  if (!*peer_nonce || strcmp(connect_json_string(hello, "device_id"), connect_identity("peer_id")))
    return false;
  cJSON *args = cJSON_CreateObject();
  cJSON_AddStringToObject(args, "boot_nonce", boot_nonce);
  cJSON_AddStringToObject(args, "peer_id", connect_identity("peer_id"));
  cJSON_AddStringToObject(args, "peer_nonce", peer_nonce);
  cJSON *r = request("time", args);
  cJSON_Delete(args);
  const char *token = connect_json_string(r, "time");
  cJSON *j = connect_verify_token(token, connect_identity("cloud_public_key"));
  int64_t at = connect_json_int(j, "server_now");
  bool valid = j && !strcmp(connect_json_string(j, "type"), "time") &&
      !strcmp(connect_json_string(j, "device_id"), connect_identity("device_id")) &&
      !strcmp(connect_json_string(j, "boot_nonce"), boot_nonce) &&
      !strcmp(connect_json_string(j, "peer_id"), connect_identity("peer_id")) &&
      !strcmp(connect_json_string(j, "peer_nonce"), peer_nonce) && at > 1700000000;
  if (valid && send_token("cloud.time", token)) {
    server_epoch = at; epoch_at = esp_timer_get_time(); trusted_time = true;
  } else valid = false;
  cJSON_Delete(j); cJSON_Delete(r);
  return valid;
}
static bool restore_peer_time(const cJSON *hello) {
  if (!trusted_time) return false;
  cJSON *j = cJSON_CreateObject();
  cJSON_AddStringToObject(j, "type", "peer_time");
  cJSON_AddStringToObject(j, "device_id", connect_identity("device_id"));
  cJSON_AddStringToObject(j, "peer_id", connect_identity("peer_id"));
  cJSON_AddStringToObject(j, "peer_nonce", connect_json_string(hello, "boot_nonce"));
  cJSON_AddNumberToObject(j, "server_now", clock_now());
  cJSON_AddNumberToObject(j, "lease_serial", lease_serial);
  char *token = connect_sign_token(j);
  cJSON_Delete(j);
  bool ok = token && send_token("cloud.time", token);
  free(token);
  return ok;
}
static void check_updates(void) {
  cJSON *args = cJSON_CreateObject();
  cJSON_AddStringToObject(args, "channel", channel);
  cJSON_AddBoolToObject(args, "developer_enabled", developer);
  cJSON *r = request("updates", args);
  cJSON_Delete(args);
  if (r) {
    xSemaphoreTake(lock, portMAX_DELAY);
    cJSON_Delete(offers);
    offers = cJSON_Duplicate(cJSON_GetObjectItemCaseSensitive(r, "offers"), true);
    xSemaphoreGive(lock);
  }
  cJSON_Delete(r);
}
static void presence(void) {
  char ip[48] = "", name[128];
  hostname_status_t host;
  hostname_get_status(&host);
  wifi_get_ip_str(ip, sizeof(ip));
  settings_get_device_name(name, sizeof(name));
  cJSON *args = cJSON_CreateObject();
  cJSON_AddStringToObject(args, "name", name);
  cJSON_AddStringToObject(args, "local_ip", ip);
  cJSON_AddStringToObject(args, "hostname", host.active_hostname);
  cJSON_AddStringToObject(args, "boot_nonce", boot_nonce);
  cJSON_AddStringToObject(args, "version", esp_app_get_description()->version);
  cJSON_AddStringToObject(args, "security_profile", profile());
  cJSON_AddStringToObject(args, "channel", channel);
  cJSON_AddBoolToObject(args, "developer_enabled", developer);
  cJSON *r = request("presence", args);
  cJSON_Delete(args);
  if (r) {
    const char *revoked = connect_json_string(r, "revocation");
    if (*revoked) apply_lease(revoked);
    const cJSON *policy = cJSON_GetObjectItemCaseSensitive(r, "policy");
    const cJSON *dev = cJSON_GetObjectItemCaseSensitive(policy, "developer_enabled");
    if (cJSON_IsBool(dev)) developer = cJSON_IsTrue(dev);
    const cJSON *terms = cJSON_GetObjectItemCaseSensitive(r, "agreement");
    if (terms) {
      xSemaphoreTake(lock, portMAX_DELAY);
      cJSON_Delete(agreement); agreement = cJSON_Duplicate(terms, true);
      xSemaphoreGive(lock);
    }
  }
  cJSON_Delete(r);
}
static int http_read(void *ctx, void *buffer, size_t n) {
  return esp_http_client_read(ctx, buffer, n);
}
static bool install_artifact(const char *release_id, const char *target) {
  const bool wroom = !strcmp(target, "wroom");
  cJSON *args = cJSON_CreateObject();
  cJSON_AddStringToObject(args, "release_id", release_id);
  cJSON_AddStringToObject(args, "target_device_id", connect_identity(wroom ? "peer_id" : "device_id"));
  cJSON *body = request_payload("download", args);
  cJSON_Delete(args);
  char *text = body ? cJSON_PrintUnformatted(body) : NULL, *url = url_for("download");
  cJSON_Delete(body);
  if (!text || !url) { free(text); free(url); return false; }
  esp_http_client_config_t cfg = {.url = url, .timeout_ms = 15000,
      .crt_bundle_attach = esp_crt_bundle_attach, .disable_auto_redirect = true};
  esp_http_client_handle_t client = esp_http_client_init(&cfg);
  bool ok = false;
  if (!client) goto done;
  esp_http_client_set_method(client, HTTP_METHOD_POST);
  esp_http_client_set_header(client, "Content-Type", "application/json");
  if (esp_http_client_open(client, strlen(text)) != ESP_OK ||
      esp_http_client_write(client, text, strlen(text)) != strlen(text)) goto close;
  int64_t size = esp_http_client_fetch_headers(client);
  if (esp_http_client_get_status_code(client) != 200 || size <= 0 || size > 6 * 1024 * 1024) goto close;
  if (!wroom) {
    ok = connect_ota_install(http_read, client, size) == ESP_OK;
  } else {
    args = cJSON_CreateObject();
    cJSON_AddNumberToObject(args, "size", size);
    cJSON_AddStringToObject(args, "format", "nfota1");
    cJSON *reply = NULL;
    esp_err_t err = bt_uart_cloud_call("ota.begin", args, &reply, 10000);
    cJSON_Delete(args);
    char session[80];
    strlcpy(session, connect_json_string(reply, "session"), sizeof(session));
    cJSON_Delete(reply);
    uint8_t bytes[512]; unsigned char encoded[685];
    size_t offset = 0;
    while (err == ESP_OK && *session && offset < size) {
      size_t want = size - offset > 512 ? 512 : size - offset, have = 0;
      while (have < want) {
        int got = http_read(client, bytes + have, want - have);
        if (got <= 0) { err = ESP_FAIL; break; }
        have += got;
      }
      if (err != ESP_OK) break;
      size_t encoded_size;
      mbedtls_base64_encode(encoded, sizeof(encoded), &encoded_size, bytes, have);
      encoded[encoded_size] = 0;
      args = cJSON_CreateObject();
      cJSON_AddStringToObject(args, "session", session);
      cJSON_AddNumberToObject(args, "offset", offset);
      cJSON_AddStringToObject(args, "data", (char *)encoded);
      reply = NULL;
      err = bt_uart_cloud_call("ota.write", args, &reply, 10000);
      if (err == ESP_OK && connect_json_int(reply, "next_offset") != offset + have) err = ESP_FAIL;
      cJSON_Delete(args); cJSON_Delete(reply);
      offset += have;
      snprintf(progress, sizeof(progress), "WROOM %u%%", (unsigned)(offset * 100 / size));
    }
    args = cJSON_CreateObject();
    cJSON_AddStringToObject(args, "session", session);
    reply = NULL;
    ok = err == ESP_OK && offset == size;
    if (ok) ok = bt_uart_cloud_call("ota.end", args, &reply, 15000) == ESP_OK;
    else bt_uart_cloud_call("ota.abort", args, &reply, 6000);
    cJSON_Delete(args); cJSON_Delete(reply);
  }
close:
  esp_http_client_cleanup(client);
done:
  free(text); free(url);
  return ok;
}
static void install_release(const cJSON *args) {
  const char *id = connect_json_string(args, "release_id");
  if (!cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(args, "confirm"))) return;
  xSemaphoreTake(lock, portMAX_DELAY);
  cJSON *selected = NULL, *offer;
  cJSON_ArrayForEach(offer, offers) {
    if (!strcmp(connect_json_string(offer, "release_id"), id)) { selected = cJSON_Duplicate(offer, true); break; }
  }
  xSemaphoreGive(lock);
  if (!selected) { note("Update is no longer offered; check again"); return; }
  bool has_wroom = false, has_controller = false;
  cJSON *artifact;
  cJSON_ArrayForEach(artifact, cJSON_GetObjectItemCaseSensitive(selected, "artifacts")) {
    const char *target = connect_json_string(artifact, "target");
    if (!strcmp(target, "wroom")) {
      has_wroom = true;
    } else if (!strcmp(target, CONNECT_CONTROLLER_ROLE)) {
      has_controller = true;
    } else {
      note("Update targets a different controller");
      cJSON_Delete(selected);
      return;
    }
  }
  if (!has_controller && !has_wroom) {
    note("Update has no compatible artifacts");
    cJSON_Delete(selected);
    return;
  }
  bt_uart_set_maintenance(true); bt_uart_set_output_enabled(false);
  bool ok = !has_wroom || install_artifact(id, "wroom");
  if (ok && has_wroom) {
    /* The first new hello proves the application has rebooted; wait for self-test. */
    vTaskDelay(pdMS_TO_TICKS(5000));
    cJSON *hello = bt_uart_get_cache("hello", NULL);
    ok = hello && !strcmp(connect_json_string(hello, "device_id"), connect_identity("peer_id"));
    if (ok && trusted_time) { restore_peer_time(hello); if (lease) send_token("cloud.authorize", lease); }
    cJSON_Delete(hello);
  }
  if (ok && has_controller) ok = install_artifact(id, CONNECT_CONTROLLER_ROLE);
  bt_uart_set_maintenance(false); bt_uart_set_output_enabled(true);
  note(ok ? "Update complete" : "Update failed; installed application retained");
  cJSON_Delete(selected);
  if (ok && has_controller) { vTaskDelay(pdMS_TO_TICKS(1000)); esp_restart(); }
}
static void cloud_worker(void *unused) {
  (void)unused;
  bool confirmed = false;
  char peer_boot[80] = "";
  for (;;) {
    cJSON *hello = bt_uart_get_cache("hello", NULL);
    if (!confirmed && hello && (!required() || identity_ok)) {
      esp_ota_mark_app_valid_cancel_rollback(); confirmed = true;
    }
    int64_t ms = esp_timer_get_time() / 1000;
    if (trusted_time && expires_at && clock_now() >= expires_at) {
      __atomic_store_n(&allowed, false, __ATOMIC_RELEASE);
      led_set_authorization_fault(required());
      note("Authorization expired; connect to the Internet");
    }
    if (hello && strcmp(peer_boot, connect_json_string(hello, "boot_nonce"))) {
      strlcpy(peer_boot, connect_json_string(hello, "boot_nonce"), sizeof(peer_boot));
      if (trusted_time && lease && restore_peer_time(hello)) apply_lease(lease);
    }
    if (identity_ok && wifi_is_connected() && ms >= next_attempt) {
      next_attempt = ms + 30000;
      if (!trusted_time) {
        if (sync_time(hello)) {
          char *stored = load_text("lease");
          if (stored) apply_lease(stored);
          free(stored);
        }
      }
      if (ms >= next_presence) { presence(); next_presence = ms + 60000; }
      if (trusted_time && (!issued_at || clock_now() >= issued_at + 12 * 3600)) {
        cJSON *r = request("verify", NULL);
        if (r) apply_lease(connect_json_string(r, "lease"));
        cJSON_Delete(r);
      }
    }
    cJSON_Delete(hello);
    job_t job;
    if (xQueueReceive(jobs, &job, pdMS_TO_TICKS(500)) == pdTRUE) {
      __atomic_store_n(&busy, true, __ATOMIC_RELEASE);
      if (!strcmp(job.action, "activate")) {
        cJSON *r = request("activate", job.args);
        note(r ? "Activation recorded; checking pair" : "Activation failed; retry online");
        issued_at = 0; next_attempt = 0; cJSON_Delete(r);
      } else if (!strcmp(job.action, "channel")) {
        const char *value = connect_json_string(job.args, "channel");
        if (!strcmp(value, "stable") || !strcmp(value, "public-beta") ||
            (!strcmp(value, "developer-beta") && developer)) {
          strlcpy(channel, value, sizeof(channel)); save_text("channel", channel);
          check_updates();
        }
      } else if (!strcmp(job.action, "updates")) check_updates();
      else if (!strcmp(job.action, "install")) install_release(job.args);
      cJSON_Delete(job.args);
      __atomic_store_n(&busy, false, __ATOMIC_RELEASE);
    }
  }
}
static cJSON *factory_status(const char *nonce) {
  if (!identity_ok || strlen(nonce) != 32) return NULL;
  cJSON *j = cJSON_CreateObject();
  cJSON_AddStringToObject(j, "type", "factory_status");
  cJSON_AddStringToObject(j, "nonce", nonce);
  cJSON_AddStringToObject(j, "device_id", connect_identity("device_id"));
  cJSON_AddStringToObject(j, "mac", connect_identity("mac"));
  cJSON_AddStringToObject(j, "role", CONNECT_CONTROLLER_ROLE);
  cJSON_AddStringToObject(j, "chip", CONFIG_IDF_TARGET);
  cJSON_AddStringToObject(j, "pair_id", connect_identity("pair_id"));
  cJSON_AddStringToObject(j, "profile", profile());
  cJSON_AddBoolToObject(j, "secure_boot", esp_secure_boot_enabled());
#if ESP_IDF_VERSION_MAJOR >= 6
  cJSON_AddBoolToObject(j, "flash_encryption", esp_efuse_is_flash_encryption_enabled());
#else
  cJSON_AddBoolToObject(j, "flash_encryption", esp_flash_encryption_enabled());
#endif
  cJSON_AddBoolToObject(j, "download_disabled", esp_efuse_read_field_bit(ESP_EFUSE_DIS_DOWNLOAD_MODE));
  cJSON_AddBoolToObject(j, "jtag_disabled", esp_efuse_read_field_bit(ESP_EFUSE_DIS_PAD_JTAG) &&
                       esp_efuse_read_field_bit(ESP_EFUSE_DIS_USB_JTAG));
  cJSON *signed_status = connect_sign(j); cJSON_Delete(j); return signed_status;
}
static void serial_worker(void *unused) {
  (void)unused;
  char line[1024];
  for (;;) {
    if (!fgets(line, sizeof(line), stdin)) { clearerr(stdin); vTaskDelay(pdMS_TO_TICKS(200)); continue; }
    cJSON *j = cJSON_Parse(line), *response = NULL;
    const char *cmd = connect_json_string(j, "cmd");
    if (!strcmp(cmd, "factory.status")) response = factory_status(connect_json_string(j, "nonce"));
    else if (!strcmp(cmd, "cloud.developer.enable")) {
      developer = true; save_text("developer", "1");
      response = cJSON_CreateObject(); cJSON_AddBoolToObject(response, "developer_enabled", true);
    } else if (!strcmp(cmd, "cloud.status")) {
      response = cJSON_CreateObject();
      cJSON_AddBoolToObject(response, "authorized", connect_service_authorized());
      cJSON_AddStringToObject(response, "profile", profile());
    }
    if (response) { char *text = cJSON_PrintUnformatted(response); if (text) puts(text); free(text); }
    cJSON_Delete(response); cJSON_Delete(j);
  }
}
esp_err_t connect_service_init(void) {
  lock = xSemaphoreCreateMutex(); jobs = xQueueCreate(4, sizeof(job_t));
  if (!lock || !jobs) return ESP_ERR_NO_MEM;
  uint8_t random[16]; connect_random(NULL, random, 16);
  for (unsigned i = 0; i < 16; ++i) sprintf(boot_nonce + i * 2, "%02x", random[i]);
  connect_random(NULL, random, 16);
  for (unsigned i = 0; i < 16; ++i) sprintf(csrf + i * 2, "%02x", random[i]);
  identity_ok = connect_identity_init() == ESP_OK;
  char *saved = load_text("channel");
  if (saved) strlcpy(channel, saved, sizeof(channel));
  free(saved);
  saved = load_text("developer"); developer = saved && !strcmp(saved, "1"); free(saved);
  __atomic_store_n(&allowed, !required(), __ATOMIC_RELEASE);
  led_set_authorization_fault(required());
  note(identity_ok ? "Connect to activate or validate" : required() ? "Factory identity missing" : "Development mode");
  if (xTaskCreate(serial_worker, "connect_serial", 6144, NULL, 2, NULL) != pdPASS)
    return ESP_ERR_NO_MEM;
  return ESP_OK;
}
esp_err_t connect_service_start(void) {
  if (!lock) return ESP_ERR_INVALID_STATE;
  return xTaskCreate(cloud_worker, "connect", 16384, NULL, 3, NULL) == pdPASS ? ESP_OK : ESP_ERR_NO_MEM;
}
static esp_err_t reply(httpd_req_t *req, cJSON *j) {
  char *text = j ? cJSON_PrintUnformatted(j) : NULL;
  cJSON_Delete(j);
  if (!text) return httpd_resp_send_500(req);
  httpd_resp_set_type(req, "application/json");
  httpd_resp_set_hdr(req, "Cache-Control", "no-store");
  esp_err_t e = httpd_resp_send(req, text, HTTPD_RESP_USE_STRLEN); free(text); return e;
}
static esp_err_t status_handler(httpd_req_t *req) {
  if (!web_request_trusted(req))
    return httpd_resp_send_err(req, HTTPD_403_FORBIDDEN, "Origin denied");
  cJSON *j = cJSON_CreateObject();
  cJSON_AddBoolToObject(j, "registered", identity_ok);
  cJSON_AddBoolToObject(j, "authorization_required", required());
  cJSON_AddBoolToObject(j, "authorized", connect_service_authorized());
  cJSON_AddBoolToObject(j, "developer_enabled", developer);
  cJSON_AddBoolToObject(j, "busy", __atomic_load_n(&busy, __ATOMIC_ACQUIRE));
  cJSON_AddStringToObject(j, "csrf", csrf);
  cJSON_AddStringToObject(j, "profile", profile());
  cJSON_AddStringToObject(j, "control_center", "https://connect.100nf.top");
  cJSON_AddStringToObject(j, "channel", channel);
  cJSON_AddNumberToObject(j, "expires_at", expires_at);
  xSemaphoreTake(lock, portMAX_DELAY);
  cJSON_AddStringToObject(j, "message", message);
  cJSON_AddStringToObject(j, "progress", progress);
  cJSON_AddItemToObject(j, "offers", offers ? cJSON_Duplicate(offers, true) : cJSON_CreateArray());
  cJSON_AddItemToObject(j, "agreement", agreement ? cJSON_Duplicate(agreement, true) : cJSON_CreateNull());
  xSemaphoreGive(lock);
  return reply(req, j);
}
static bool local_host(httpd_req_t *req) {
  char host[128], ip[48], expected[128];
  if (httpd_req_get_hdr_value_str(req, "Host", host, sizeof(host)) != ESP_OK) return false;
  char *port = strchr(host, ':'); if (port) *port = 0;
  hostname_status_t h; hostname_get_status(&h);
  snprintf(expected, sizeof(expected), "%s.local", h.active_hostname);
  wifi_get_ip_str(ip, sizeof(ip));
  return !strcmp(host, ip) || !strcmp(host, "192.168.4.1") ||
         !strcmp(host, h.active_hostname) || !strcmp(host, expected);
}
static esp_err_t action_handler(httpd_req_t *req) {
  char nonce[40];
  if (!web_request_trusted(req) || !local_host(req) ||
      httpd_req_get_hdr_value_str(req, "X-Connect-Nonce", nonce, sizeof(nonce)) != ESP_OK ||
      strcmp(nonce, csrf)) return httpd_resp_send_err(req, HTTPD_403_FORBIDDEN, "Local confirmation required");
  if (!req->content_len || req->content_len > 4096) return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid request");
  char *buffer = calloc(1, req->content_len + 1);
  if (!buffer) return httpd_resp_send_500(req);
  size_t used = 0; unsigned retries = 0;
  while (used < req->content_len) {
    int n = httpd_req_recv(req, buffer + used, req->content_len - used);
    if (n == HTTPD_SOCK_ERR_TIMEOUT && ++retries <= 2) continue;
    if (n <= 0) { free(buffer); return ESP_FAIL; }
    used += n;
  }
  cJSON *args = cJSON_ParseWithLength(buffer, used); free(buffer);
  if (!cJSON_IsObject(args)) { cJSON_Delete(args); return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid JSON"); }
  job_t job = {.args = args};
  const char *last = strrchr(req->uri, '/');
  strlcpy(job.action, last ? last + 1 : "", sizeof(job.action));
  if (xQueueSend(jobs, &job, 0) != pdTRUE) {
    cJSON_Delete(args);
    httpd_resp_set_status(req, "409 Conflict");
    httpd_resp_set_type(req, "text/plain");
    return httpd_resp_sendstr(req, "Busy");
  }
  httpd_resp_set_status(req, "202 Accepted");
  return httpd_resp_sendstr(req, "{\"queued\":true}");
}
static esp_err_t discovery_handler(httpd_req_t *req) {
  char origin[128];
  if (httpd_req_get_hdr_value_str(req, "Origin", origin, sizeof(origin)) != ESP_OK ||
      strcmp(origin, "https://connect.100nf.top")) return httpd_resp_send_err(req, HTTPD_403_FORBIDDEN, "Origin denied");
  httpd_resp_set_hdr(req, "Access-Control-Allow-Origin", origin);
  httpd_resp_set_hdr(req, "Vary", "Origin");
  if (req->method == HTTP_OPTIONS) {
    httpd_resp_set_hdr(req, "Access-Control-Allow-Methods", "GET, OPTIONS");
    httpd_resp_set_hdr(req, "Access-Control-Allow-Private-Network", "true");
    return httpd_resp_sendstr(req, "");
  }
  size_t n = httpd_req_get_url_query_len(req);
  char *query = malloc(n + 1), *token = malloc(n + 1);
  if (!query || !token || n > 4096) { free(query); free(token); return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid ticket"); }
  bool valid = httpd_req_get_url_query_str(req, query, n + 1) == ESP_OK &&
      httpd_query_key_value(query, "ticket", token, n + 1) == ESP_OK;
  cJSON *ticket = valid ? connect_verify_token(token, connect_identity("cloud_public_key")) : NULL;
  valid = ticket && !strcmp(connect_json_string(ticket, "type"), "discovery") &&
      !strcmp(connect_json_string(ticket, "device_id"), connect_identity("device_id"));
  if (valid && trusted_time) valid = connect_json_int(ticket, "expires_at") >= clock_now();
  cJSON *proof = NULL;
  if (valid) { char *dot = strchr(token, '.'); *dot = 0; proof = connect_sign_payload(token); }
  cJSON_Delete(ticket); free(query); free(token);
  if (!proof) return httpd_resp_send_err(req, HTTPD_403_FORBIDDEN, "Ticket rejected");
  return reply(req, proof);
}
esp_err_t connect_service_register(httpd_handle_t server) {
  static const httpd_uri_t routes[] = {
    {.uri="/api/cloud/status",.method=HTTP_GET,.handler=status_handler},
    {.uri="/api/cloud/discovery",.method=HTTP_GET,.handler=discovery_handler},
    {.uri="/api/cloud/discovery",.method=HTTP_OPTIONS,.handler=discovery_handler},
    {.uri="/api/cloud/activate",.method=HTTP_POST,.handler=action_handler},
    {.uri="/api/cloud/channel",.method=HTTP_POST,.handler=action_handler},
    {.uri="/api/cloud/updates",.method=HTTP_POST,.handler=action_handler},
    {.uri="/api/cloud/install",.method=HTTP_POST,.handler=action_handler}
  };
  for (size_t i = 0; i < sizeof(routes)/sizeof(routes[0]); ++i) {
    esp_err_t e = httpd_register_uri_handler(server, &routes[i]); if (e != ESP_OK) return e;
  }
  return ESP_OK;
}
