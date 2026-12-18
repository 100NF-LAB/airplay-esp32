// SPDX-FileCopyrightText: 2026 airplay-esp32 contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "web_server.h"

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_http_server.h"
#include "esp_system.h"
#include "cJSON.h"
#include <stdio.h>
#include <ctype.h>
#include <string.h>
#include <strings.h>
#include <stdlib.h>
#include <math.h>
#include <sys/stat.h>
#include <dirent.h>

#include "esp_wifi.h"

#include "playback_control.h"
#include "settings.h"
#include "led.h"
#include "wifi.h"
#include "hostname_api.h"
#include "airplay_identity.h"
#if defined(CONFIG_PRODUCT_ANYPLAY_CUBE) || defined(CONFIG_PRODUCT_DSPBOX_PRO)
#include "time_night_api.h"
#include "airplay_identity_api.h"
#endif
#ifdef CONFIG_PRODUCT_ANYPLAY_CUBE
#include "bt_uart.h"
#include "button.h"
#include "name_follow.h"
#include "name_follow_api.h"
#include "software_eq_api.h"
#include "calibration.h"
#include "connect_service.h"
#endif
#ifdef CONFIG_ANYPLAY_CUBE_USB_HOST
#include "output_route_api.h"
#endif
#include "display.h"
#include "ethernet.h"
#include "ota.h"
#include "log_stream.h"
#include "rtsp_server.h"
#include "playback_events.h"
#include "audio_delay.h"
#include "audio_output.h"
#include "esp_app_desc.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#ifdef CONFIG_SENDSPIN_ENABLE
#include "sendspin.h"
#endif

#ifdef CONFIG_DAC_TAS58XX
#include "dac_tas58xx.h"
#endif

#ifdef CONFIG_SOFTWARE_EQ
#include "audio_eq.h"
#endif

#ifdef CONFIG_SOFTWARE_EQ_AB
#include "eq_ab.h"
#endif

/* The /bq page and API run on the TAS58xx DSP or, for plain DACs, in
 * software. */
#if defined(CONFIG_DAC_TAS58XX) || defined(CONFIG_SOFTWARE_EQ)
#define HAS_BQ_API 1
#endif

#ifdef CONFIG_HUSB238A
#include "husb238a.h"
#endif

#ifdef CONFIG_DAC_TAS57XX
#include "dac_tas57xx.h"
#endif

/* Sub level-trim (2.1 subwoofer) is a TAS57xx concept: that driver flags one
 * device as the sub and offsets it from the master volume. The TAS58xx driver
 * trims every amplifier independently instead, through /api/bq. */
#if defined(CONFIG_DAC_TAS57XX)
#define DAC_HAS_SUB_OFFSET       1
#define DAC_SUB_OFFSET_MIN_DB    TAS57XX_SUB_OFFSET_MIN_DB
#define DAC_SUB_OFFSET_MAX_DB    TAS57XX_SUB_OFFSET_MAX_DB
#define dac_get_sub_offset_db()  dac_tas57xx_get_sub_offset_db()
#define dac_set_sub_offset_db(x) dac_tas57xx_set_sub_offset_db(x)
/* The trim only moves devices flagged is_sub, which is index > 0, so a
 * single-amplifier board has nothing for it to act on. */
#define dac_has_sub() (dac_tas57xx_get_device_count() > 1)
/* Per-channel level and mute, which only the TAS57xx driver implements. */
#define DAC_HAS_CH_TRIM    1
#define DAC_CH_TRIM_MIN_DB TAS57XX_CH_TRIM_MIN_DB
#define DAC_CH_TRIM_MAX_DB TAS57XX_CH_TRIM_MAX_DB
#endif

static const char *TAG = "web_server";
static httpd_handle_t s_server = NULL;

/* ------------------------------------------------------------------ */
/* Cross-site request guard                                            */
/* ------------------------------------------------------------------ */

/* The API has no login, so a page on any other site that a browser on the
 * LAN opens could otherwise use it: a cross-site POST of a plain-text body
 * needs no preflight, so it would reach the handler, which takes any body.
 * A browser marks such a request with an Origin that is not this device's.
 * The other route is DNS rebinding, where the other site points its own name
 * at this device and the browser treats the device as that site, so the
 * Origin matches; the Host then carries the other site's name. So the API
 * refuses a request whose Host is a name a public domain could hold, and one
 * whose Origin is not http://<Host>. A request with no Origin (curl, scripts,
 * Music Assistant) passes, so neither needs to change. */

// Suffixes home networks and their routers use; .fritz.box is AVM's, which
// AVM holds so that nobody else can.
static const char *const LOCAL_SUFFIXES[] = {
    ".local",    ".lan",         ".home",      ".home.arpa",
    ".internal", ".localdomain", ".fritz.box",
};

// Longer Host or Origin values are refused rather than truncated.
#define GUARD_HDR_MAX 128

static bool host_is_local(const char *host) {
  size_t len = strlen(host);
  if (host[0] == '[') {
    return true; // IPv6 literal
  }
  const char *colon = strrchr(host, ':');
  if (colon) {
    len = (size_t)(colon - host);
  }
  if (len > 0 && host[len - 1] == '.') {
    len--; // fully qualified form
  }
  if (len == 0) {
    return false;
  }

  bool has_dot = false;
  bool ipv4 = true;
  for (size_t i = 0; i < len; i++) {
    if (host[i] == '.') {
      has_dot = true;
    } else if (!isdigit((unsigned char)host[i])) {
      ipv4 = false;
    }
  }
  if (ipv4 || !has_dot) {
    return true; // address, or a single-label name
  }
  for (size_t i = 0; i < sizeof(LOCAL_SUFFIXES) / sizeof(LOCAL_SUFFIXES[0]);
       i++) {
    size_t n = strlen(LOCAL_SUFFIXES[i]);
    if (len > n && strncasecmp(host + len - n, LOCAL_SUFFIXES[i], n) == 0) {
      return true;
    }
  }
  return false;
}

bool web_request_trusted(httpd_req_t *req) {
  char host[GUARD_HDR_MAX] = "";
  char origin[GUARD_HDR_MAX] = "";

  size_t len = httpd_req_get_hdr_value_len(req, "Host");
  if (len > 0) {
    if (len >= sizeof(host) ||
        httpd_req_get_hdr_value_str(req, "Host", host, sizeof(host)) !=
            ESP_OK ||
        !host_is_local(host)) {
      ESP_LOGW(TAG, "Refused %s: Host is not a local name", req->uri);
      return false;
    }
  }

  len = httpd_req_get_hdr_value_len(req, "Origin");
  if (len > 0) {
    static const char scheme[] = "http://";
    if (len >= sizeof(origin) ||
        httpd_req_get_hdr_value_str(req, "Origin", origin, sizeof(origin)) !=
            ESP_OK ||
        strncasecmp(origin, scheme, sizeof(scheme) - 1) != 0 ||
        strcasecmp(origin + sizeof(scheme) - 1, host) != 0) {
      ESP_LOGW(TAG, "Refused %s: Origin %s is another site", req->uri, origin);
      return false;
    }
  }
  return true;
}

static esp_err_t api_guard(httpd_req_t *req) {
  if (!web_request_trusted(req)) {
    httpd_resp_send_err(req, HTTPD_403_FORBIDDEN,
                        "Refused: only this device's own pages may use its "
                        "API. Open them by IP address or <name>.local.");
    // Close rather than drain what may be a whole firmware image.
    return ESP_FAIL;
  }
  const httpd_uri_t *route = req->user_ctx;
  return route->handler(req);
}

#define SPIFFS_CHUNK_SIZE 1024

static esp_err_t serve_spiffs_file(httpd_req_t *req, const char *path,
                                   const char *content_type) {
  // Product images carry plain files. Generic images use gzip and allow a
  // plain file uploaded over /api/fs to override the packaged version.
  bool gzipped = false;
  FILE *f = fopen(path, "r");
  if (!f) {
    char gz_path[96];
    snprintf(gz_path, sizeof(gz_path), "%s.gz", path);
    gzipped = true;
    f = fopen(gz_path, "r");
  }
  if (!f) {
    ESP_LOGE(TAG, "Failed to open %s", path);
    httpd_resp_send_err(req, HTTPD_404_NOT_FOUND, "File not found");
    return ESP_FAIL;
  }
  httpd_resp_set_type(req, content_type);
  if (gzipped) {
    httpd_resp_set_hdr(req, "Content-Encoding", "gzip");
  }
  char buf[SPIFFS_CHUNK_SIZE];
  size_t n;
  do {
    n = fread(buf, 1, sizeof(buf), f);
    if (n > 0 && httpd_resp_send_chunk(req, buf, (ssize_t)n) != ESP_OK) {
      fclose(f);
      httpd_resp_send_chunk(req, NULL, 0);
      return ESP_FAIL;
    }
  } while (n == sizeof(buf));
  fclose(f);
  httpd_resp_send_chunk(req, NULL, 0);
  return ESP_OK;
}

/* The settings pages, the log viewer, and the stylesheet and script every
 * page shares. Each is a file in SPIFFS, so it can be replaced on its own
 * over /api/fs/upload. */
typedef struct {
  const char *uri;
  const char *path;
  const char *type;
} static_file_t;

static const static_file_t STATIC_FILES[] = {
    {"/", "/spiffs/www/index.html", "text/html"},
    {"/logs", "/spiffs/www/logs.html", "text/html"},
#if defined(CONFIG_PRODUCT_ANYPLAY_CUBE) || defined(CONFIG_PRODUCT_DSPBOX_PRO)
    {"/speedtest", "/spiffs/www/speedtest.html", "text/html"},
    {"/lang.js", "/spiffs/www/lang.js", "application/javascript"},
    {"/theme.css", "/spiffs/www/theme.css", "text/css"},
    {"/ui.js", "/spiffs/www/ui.js", "application/javascript"},
    {"/device-features.js", "/spiffs/www/device-features.js",
     "application/javascript"},
#ifdef CONFIG_PRODUCT_ANYPLAY_CUBE
    {"/connect", "/spiffs/www/connect.html", "text/html"},
    {"/anyplay.js", "/spiffs/www/anyplay.js", "application/javascript"},
    {"/eq", "/spiffs/www/software-eq.html", "text/html"},
    {"/software-eq.js", "/spiffs/www/software-eq.js", "application/javascript"},
    {"/software-eq.css", "/spiffs/www/software-eq.css", "text/css"},
#endif
#else
    // Playback and audio settings are on the main page now.
    {"/config", "/spiffs/www/index.html", "text/html"},
    {"/network", "/spiffs/www/network.html", "text/html"},
    // The speed test is part of the Network page now; keep old links working.
    {"/speedtest", "/spiffs/www/network.html", "text/html"},
    {"/app.css", "/spiffs/www/app.css", "text/css; charset=utf-8"},
    {"/shell.js", "/spiffs/www/shell.js", "text/javascript; charset=utf-8"},
#endif
};

static esp_err_t static_file_handler(httpd_req_t *req) {
  const static_file_t *file = req->user_ctx;
  return serve_spiffs_file(req, file->path, file->type);
}

// API handlers
static esp_err_t favicon_handler(httpd_req_t *req) {
  httpd_resp_set_status(req, "204 No Content");
  httpd_resp_send(req, NULL, 0);
  return ESP_OK;
}

// Tiny endpoint used by JS for RTT timing. Returns minimal body.
static esp_err_t speedtest_ping_handler(httpd_req_t *req) {
  httpd_resp_set_type(req, "text/plain");
  httpd_resp_set_hdr(req, "Cache-Control", "no-store");
  httpd_resp_send(req, "ok", 2);
  return ESP_OK;
}

// Streams `bytes` octets of filler data so the browser can measure DL speed.
// Capped to avoid pathological requests starving audio.
#define SPEEDTEST_MAX_BYTES ((size_t)16 * 1024 * 1024)
#define SPEEDTEST_CHUNK     2048

static esp_err_t speedtest_download_handler(httpd_req_t *req) {
  size_t bytes = (size_t)1024 * 1024;
  char qbuf[64];
  if (httpd_req_get_url_query_str(req, qbuf, sizeof(qbuf)) == ESP_OK) {
    char val[16];
    if (httpd_query_key_value(qbuf, "bytes", val, sizeof(val)) == ESP_OK) {
      long v = strtol(val, NULL, 10);
      if (v > 0) {
        bytes = (size_t)v;
      }
    }
  }
  if (bytes > SPEEDTEST_MAX_BYTES) {
    bytes = SPEEDTEST_MAX_BYTES;
  }

  // Reuse a single buffer of filler bytes. Static so we don't repeatedly
  // hammer the heap; content is irrelevant but non-zero to thwart any
  // compression along the way.
  static uint8_t filler[SPEEDTEST_CHUNK];
  static bool filler_init = false;
  if (!filler_init) {
    for (size_t i = 0; i < sizeof(filler); i++) {
      filler[i] = (uint8_t)(i * 37);
    }
    filler_init = true;
  }

  httpd_resp_set_type(req, "application/octet-stream");
  httpd_resp_set_hdr(req, "Cache-Control", "no-store");

  size_t remaining = bytes;
  while (remaining > 0) {
    ssize_t n =
        remaining < SPEEDTEST_CHUNK ? (ssize_t)remaining : SPEEDTEST_CHUNK;
    if (httpd_resp_send_chunk(req, (const char *)filler, n) != ESP_OK) {
      return ESP_FAIL;
    }
    remaining -= (size_t)n;
  }
  httpd_resp_send_chunk(req, NULL, 0);
  return ESP_OK;
}

// Consumes a POST body and reports how many bytes were received.
static esp_err_t speedtest_upload_handler(httpd_req_t *req) {
  size_t total = req->content_len;
  size_t got = 0;
  uint8_t buf[SPEEDTEST_CHUNK];
  while (got < total) {
    size_t want = total - got;
    if (want > sizeof(buf)) {
      want = sizeof(buf);
    }
    int r = httpd_req_recv(req, (char *)buf, want);
    if (r <= 0) {
      if (r == HTTPD_SOCK_ERR_TIMEOUT) {
        continue;
      }
      return ESP_FAIL;
    }
    got += (size_t)r;
  }
  char reply[64];
  int n = snprintf(reply, sizeof(reply), "received=%u", (unsigned)got);
  httpd_resp_set_type(req, "text/plain");
  httpd_resp_send(req, reply, n);
  return ESP_OK;
}

// Captive portal detection handlers
// These endpoints are requested by various OS to detect captive portals
static esp_err_t captive_portal_redirect(httpd_req_t *req) {
  // Straight to the Wi-Fi setup: it is what the setup network is for
  httpd_resp_set_status(req, "302 Found");
#if defined(CONFIG_PRODUCT_ANYPLAY_CUBE) || defined(CONFIG_PRODUCT_DSPBOX_PRO)
  httpd_resp_set_hdr(req, "Location", "http://192.168.4.1/");
#else
  httpd_resp_set_hdr(req, "Location", "http://192.168.4.1/network");
#endif
  httpd_resp_send(req, NULL, 0);
  return ESP_OK;
}

// Apple devices (iOS/macOS) check these
static esp_err_t captive_apple_handler(httpd_req_t *req) {
  // Apple expects specific response, redirect instead
  return captive_portal_redirect(req);
}

// Android checks this
static esp_err_t captive_android_handler(httpd_req_t *req) {
  // Android expects 204 for no captive portal, anything else triggers portal
  return captive_portal_redirect(req);
}

// Windows checks this
static esp_err_t captive_windows_handler(httpd_req_t *req) {
  return captive_portal_redirect(req);
}

static esp_err_t wifi_scan_handler(httpd_req_t *req) {
  wifi_ap_record_t *ap_list = NULL;
  uint16_t ap_count = 0;
  bool scanning = false;
  bool refresh = false;

  char qbuf[64];
  if (httpd_req_get_url_query_str(req, qbuf, sizeof(qbuf)) == ESP_OK) {
    char val[8];
    if (httpd_query_key_value(qbuf, "refresh", val, sizeof(val)) == ESP_OK &&
        (val[0] == '1' || val[0] == 't' || val[0] == 'T')) {
      refresh = true;
    }
  }

  cJSON *json = cJSON_CreateObject();
  esp_err_t err = wifi_scan_poll(refresh, &scanning, &ap_list, &ap_count);

  if (err != ESP_OK) {
    cJSON_AddBoolToObject(json, "success", false);
    cJSON_AddBoolToObject(json, "scanning", false);
    cJSON_AddStringToObject(json, "error", esp_err_to_name(err));
  } else if (scanning) {
    cJSON_AddBoolToObject(json, "success", true);
    cJSON_AddBoolToObject(json, "scanning", true);
    cJSON_AddItemToObject(json, "networks", cJSON_CreateArray());
  } else {
    cJSON *networks = cJSON_CreateArray();
    for (uint16_t i = 0; i < ap_count; i++) {
      cJSON *net = cJSON_CreateObject();
      cJSON_AddStringToObject(net, "ssid", (char *)ap_list[i].ssid);
      cJSON_AddNumberToObject(net, "rssi", ap_list[i].rssi);
      cJSON_AddNumberToObject(net, "channel", ap_list[i].primary);
      cJSON_AddItemToArray(networks, net);
    }
    cJSON_AddItemToObject(json, "networks", networks);
    cJSON_AddBoolToObject(json, "success", true);
    cJSON_AddBoolToObject(json, "scanning", false);
    free(ap_list);
  }

  char *json_str = cJSON_Print(json);
  httpd_resp_set_type(req, "application/json");
  httpd_resp_send(req, json_str, HTTPD_RESP_USE_STRLEN);
  free(json_str);
  cJSON_Delete(json);

  return ESP_OK;
}

static void url_decode_inplace(char *s) {
  char *src = s;
  char *dst = s;
  while (*src) {
    if (*src == '%' && src[1] && src[2]) {
      char hex[3] = {src[1], src[2], 0};
      *dst++ = (char)strtol(hex, NULL, 16);
      src += 3;
    } else if (*src == '+') {
      *dst++ = ' ';
      src++;
    } else {
      *dst++ = *src++;
    }
  }
  *dst = '\0';
}

static esp_err_t wifi_config_apply(httpd_req_t *req, const char *ssid,
                                   const char *password) {
  cJSON *response = cJSON_CreateObject();
  bool do_restart = false;

  if (ssid && ssid[0]) {
    esp_err_t err =
        settings_set_wifi_credentials(ssid, password ? password : "");
    if (err == ESP_OK) {
      cJSON_AddBoolToObject(response, "success", true);
      do_restart = true;
      ESP_LOGI(TAG, "WiFi credentials saved for SSID '%s' — restarting", ssid);
    } else {
      cJSON_AddBoolToObject(response, "success", false);
      cJSON_AddStringToObject(response, "error", esp_err_to_name(err));
    }
  } else {
    cJSON_AddBoolToObject(response, "success", false);
    cJSON_AddStringToObject(response, "error", "Invalid SSID");
  }

  char *json_str = cJSON_Print(response);
  httpd_resp_set_type(req, "application/json");
  httpd_resp_set_hdr(req, "Connection", "close");
  httpd_resp_send(req, json_str, HTTPD_RESP_USE_STRLEN);
  free(json_str);
  cJSON_Delete(response);

  if (do_restart) {
    vTaskDelay(pdMS_TO_TICKS(800));
    esp_restart();
  }
  return ESP_OK;
}

static char *recv_body(httpd_req_t *req, size_t max_len);

static esp_err_t wifi_config_handler(httpd_req_t *req) {
  char *content = recv_body(req, 512);
  if (!content) {
    httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Incomplete request body");
    return ESP_FAIL;
  }

  cJSON *json = cJSON_Parse(content);
  free(content);
  if (!json) {
    httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid JSON");
    return ESP_FAIL;
  }

  cJSON *ssid_json = cJSON_GetObjectItem(json, "ssid");
  cJSON *password_json = cJSON_GetObjectItem(json, "password");
  const char *ssid = ssid_json && cJSON_IsString(ssid_json)
                         ? cJSON_GetStringValue(ssid_json)
                         : "";
  const char *password = password_json && cJSON_IsString(password_json)
                             ? cJSON_GetStringValue(password_json)
                             : "";
  esp_err_t err = wifi_config_apply(req, ssid, password);
  cJSON_Delete(json);
  return err;
}

/** SoftAP-friendly: GET /api/wifi/config?ssid=...&password=... (no POST body).
 */
static esp_err_t wifi_config_get_handler(httpd_req_t *req) {
  char qbuf[256];
  char ssid[64] = {0};
  char password[64] = {0};
  if (httpd_req_get_url_query_str(req, qbuf, sizeof(qbuf)) != ESP_OK) {
    httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "missing query");
    return ESP_FAIL;
  }
  if (httpd_query_key_value(qbuf, "ssid", ssid, sizeof(ssid)) != ESP_OK) {
    httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "missing ssid");
    return ESP_FAIL;
  }
  httpd_query_key_value(qbuf, "password", password, sizeof(password));
  url_decode_inplace(ssid);
  url_decode_inplace(password);
  return wifi_config_apply(req, ssid, password);
}

static esp_err_t device_name_handler(httpd_req_t *req) {
  char *content = recv_body(req, 512);
  if (!content) {
    httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Incomplete request body");
    return ESP_FAIL;
  }
  cJSON *json =
      memchr(content, '\0', req->content_len) || strstr(content, "\\u0000")
          ? NULL
          : cJSON_ParseWithLengthOpts(content, req->content_len + 1, NULL,
                                      true);
  free(content);
  if (!json) {
    httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid JSON");
    return ESP_FAIL;
  }

  cJSON *name_json = cJSON_GetObjectItem(json, "name");
  cJSON *response = cJSON_CreateObject();

  if (name_json && cJSON_IsString(name_json)) {
    const char *name = cJSON_GetStringValue(name_json);
#ifdef CONFIG_PRODUCT_ANYPLAY_CUBE
    esp_err_t err = name_follow_set_manual_name(name);
#else
    esp_err_t err = settings_set_device_name(name);
#ifdef CONFIG_PRODUCT_DSPBOX_PRO
    /* A failed commit may already be durable. Refresh from the saved base
     * name while preserving the error response for the caller. */
    airplay_identity_name_changed();
#endif
#endif
    if (err == ESP_OK) {
#ifdef CONFIG_PRODUCT_DSPBOX_PRO
      display_request_redraw();
#endif
      cJSON_AddBoolToObject(response, "success", true);
#ifdef CONFIG_PRODUCT_ANYPLAY_CUBE
      cJSON_AddStringToObject(response, "name", name);
      cJSON_AddBoolToObject(response, "restart_required", false);
#endif
    } else {
      cJSON_AddBoolToObject(response, "success", false);
      cJSON_AddStringToObject(response, "error", esp_err_to_name(err));
    }
  } else {
    cJSON_AddBoolToObject(response, "success", false);
    cJSON_AddStringToObject(response, "error", "Invalid name");
  }

  char *json_str = cJSON_Print(response);
  httpd_resp_set_type(req, "application/json");
  httpd_resp_send(req, json_str, HTTPD_RESP_USE_STRLEN);
  free(json_str);
  cJSON_Delete(json);
  cJSON_Delete(response);

  return ESP_OK;
}

/* Copy a JSON string field into a fixed metadata slot. Absent or non-string
 * fields are left zeroed, which listeners treat as "unchanged". */
static void metadata_copy_field(const cJSON *json, const char *key, char *dst) {
  const cJSON *item = cJSON_GetObjectItem(json, key);
  if (cJSON_IsString(item) && item->valuestring != NULL) {
    snprintf(dst, METADATA_STRING_MAX, "%s", item->valuestring);
  }
}

static uint32_t metadata_uint_field(const cJSON *json, const char *key) {
  const cJSON *item = cJSON_GetObjectItem(json, key);
  if (cJSON_IsNumber(item) && item->valuedouble > 0) {
    return (uint32_t)item->valuedouble;
  }
  return 0;
}

/* Push now-playing info from an external source, e.g. a host-side helper
 * feeding metadata for USB audio, which UAC itself cannot carry. */
static esp_err_t metadata_post_handler(httpd_req_t *req) {
  char content[512];
  int ret = httpd_req_recv(req, content, sizeof(content) - 1);
  if (ret <= 0) {
    httpd_resp_send_500(req);
    return ESP_FAIL;
  }
  content[ret] = '\0';

  cJSON *json = cJSON_Parse(content);
  if (!json) {
    httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid JSON");
    return ESP_FAIL;
  }

  playback_event_data_t data = {0};
  metadata_copy_field(json, "title", data.metadata.title);
  metadata_copy_field(json, "artist", data.metadata.artist);
  metadata_copy_field(json, "album", data.metadata.album);
  metadata_copy_field(json, "genre", data.metadata.genre);
  data.metadata.duration_secs = metadata_uint_field(json, "duration");
  data.metadata.position_secs = metadata_uint_field(json, "position");
  cJSON_Delete(json);

  // Debug/manual injection: attribute it to whichever input owns the display
  // so it is not filtered out, or to AirPlay when the device is idle.
  const playback_source_t active = playback_events_active_source();
  playback_events_emit(active == PLAYBACK_SOURCE_NONE ? PLAYBACK_SOURCE_AIRPLAY
                                                      : active,
                       PLAYBACK_EVENT_METADATA, &data);

  httpd_resp_set_type(req, "application/json");
  httpd_resp_send(req, "{\"success\":true}", HTTPD_RESP_USE_STRLEN);
  return ESP_OK;
}

static esp_err_t led_brightness_get_handler(httpd_req_t *req) {
  cJSON *json = cJSON_CreateObject();
  cJSON_AddNumberToObject(json, "brightness", led_get_brightness());
#ifdef CONFIG_PRODUCT_ANYPLAY_CUBE
  cJSON_AddNumberToObject(json, "indicator_brightness",
                          led_get_indicator_brightness());
#endif
  cJSON_AddBoolToObject(json, "success", true);
  char *json_str = cJSON_Print(json);
  httpd_resp_set_type(req, "application/json");
  httpd_resp_send(req, json_str, HTTPD_RESP_USE_STRLEN);
  free(json_str);
  cJSON_Delete(json);
  return ESP_OK;
}

static esp_err_t led_brightness_post_handler(httpd_req_t *req) {
  char content[64];
  int ret = httpd_req_recv(req, content, sizeof(content) - 1);
  if (ret <= 0) {
    httpd_resp_send_500(req);
    return ESP_FAIL;
  }
  content[ret] = '\0';

  cJSON *json = cJSON_Parse(content);
  if (!json) {
    httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid JSON");
    return ESP_FAIL;
  }

  cJSON *response = cJSON_CreateObject();
  cJSON *val = cJSON_GetObjectItem(json, "brightness");
#ifdef CONFIG_PRODUCT_ANYPLAY_CUBE
  bool indicator = !val;
  if (indicator)
    val = cJSON_GetObjectItem(json, "indicator_brightness");
#endif
  if (val && cJSON_IsNumber(val)) {
    int b = (int)val->valuedouble;
    if (b < 0) {
      b = 0;
    }
    if (b > 255) {
      b = 255;
    }
    esp_err_t err;
#ifdef CONFIG_PRODUCT_ANYPLAY_CUBE
    if (indicator)
      err = led_set_indicator_brightness((uint8_t)b);
    else
#endif
      err = led_set_brightness((uint8_t)b);
    if (err == ESP_OK) {
      cJSON_AddBoolToObject(response, "success", true);
    } else {
      cJSON_AddBoolToObject(response, "success", false);
      cJSON_AddStringToObject(response, "error", esp_err_to_name(err));
    }
  } else {
    cJSON_AddBoolToObject(response, "success", false);
    cJSON_AddStringToObject(response, "error",
                            "Expected {\"brightness\": 0-255}");
  }

  char *json_str = cJSON_Print(response);
  httpd_resp_set_type(req, "application/json");
  httpd_resp_send(req, json_str, HTTPD_RESP_USE_STRLEN);
  free(json_str);
  cJSON_Delete(json);
  cJSON_Delete(response);
  return ESP_OK;
}

#ifdef CONFIG_PRODUCT_DSPBOX_PRO
static esp_err_t volume_protection_get_handler(httpd_req_t *req) {
  uint8_t pct = 100;
  if (settings_get_volume_protection(&pct) != ESP_OK) {
    pct = 100;
  }
  if (pct < 1) {
    pct = 1;
  }
  if (pct > 100) {
    pct = 100;
  }
  cJSON *json = cJSON_CreateObject();
  cJSON_AddNumberToObject(json, "percent", pct);
  cJSON_AddBoolToObject(json, "success", true);
  char *json_str = cJSON_Print(json);
  httpd_resp_set_type(req, "application/json");
  httpd_resp_send(req, json_str, HTTPD_RESP_USE_STRLEN);
  free(json_str);
  cJSON_Delete(json);
  return ESP_OK;
}

static esp_err_t volume_protection_post_handler(httpd_req_t *req) {
  char content[64];
  int ret = httpd_req_recv(req, content, sizeof(content) - 1);
  if (ret <= 0) {
    httpd_resp_send_500(req);
    return ESP_FAIL;
  }
  content[ret] = '\0';

  cJSON *json = cJSON_Parse(content);
  if (!json) {
    httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid JSON");
    return ESP_FAIL;
  }

  cJSON *response = cJSON_CreateObject();
  cJSON *val = cJSON_GetObjectItem(json, "percent");
  if (val && cJSON_IsNumber(val)) {
    int p = (int)val->valuedouble;
    if (p < 1) {
      p = 1;
    }
    if (p > 100) {
      p = 100;
    }
    esp_err_t err = settings_set_volume_protection((uint8_t)p);
    if (err == ESP_OK) {
      cJSON_AddBoolToObject(response, "success", true);
      cJSON_AddNumberToObject(response, "percent", p);
    } else {
      cJSON_AddBoolToObject(response, "success", false);
      cJSON_AddStringToObject(response, "error", esp_err_to_name(err));
    }
  } else {
    cJSON_AddBoolToObject(response, "success", false);
    cJSON_AddStringToObject(response, "error", "Expected {\"percent\": 1-100}");
  }

  char *json_str = cJSON_Print(response);
  httpd_resp_set_type(req, "application/json");
  httpd_resp_send(req, json_str, HTTPD_RESP_USE_STRLEN);
  free(json_str);
  cJSON_Delete(json);
  cJSON_Delete(response);
  return ESP_OK;
}
#endif

/* Read a whole request body into a NUL-terminated heap buffer. httpd_req_recv()
 * can return a short read, so keep going until the declared length arrives. */
static char *recv_body(httpd_req_t *req, size_t max_len) {
  size_t len = req->content_len;
  if (len == 0 || len > max_len) {
    return NULL;
  }
  char *buf = malloc(len + 1);
  if (!buf) {
    return NULL;
  }
  size_t got = 0;
  while (got < len) {
    int r = httpd_req_recv(req, buf + got, len - got);
    if (r <= 0) {
      free(buf);
      return NULL;
    }
    got += (size_t)r;
  }
  buf[len] = '\0';
  return buf;
}

/* True for a JSON number that is a whole value inside [lo, hi]. */
static bool json_int_in_range(const cJSON *v, int lo, int hi) {
  return cJSON_IsNumber(v) && v->valuedouble == (double)v->valueint &&
         v->valueint >= lo && v->valueint <= hi;
}

#ifdef CONFIG_PRODUCT_ANYPLAY_CUBE
/* Bluetooth HTTP handlers only copy caches or queue work. They never wait for
 * the control UART, pairing, or a remote configuration operation. */
static esp_err_t bt_json_response(httpd_req_t *req, const char *status,
                                  cJSON *json) {
  if (!json) {
    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_status(req, "500 Internal Server Error");
    return httpd_resp_sendstr(
        req, "{\"success\":false,\"error\":\"ESP_ERR_NO_MEM\"}");
  }
  char *body = cJSON_PrintUnformatted(json);
  cJSON_Delete(json);
  if (!body) {
    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_status(req, "500 Internal Server Error");
    return httpd_resp_sendstr(
        req, "{\"success\":false,\"error\":\"ESP_ERR_NO_MEM\"}");
  }
  httpd_resp_set_status(req, status);
  httpd_resp_set_type(req, "application/json");
  httpd_resp_set_hdr(req, "Cache-Control", "no-store");
  esp_err_t err = httpd_resp_send(req, body, HTTPD_RESP_USE_STRLEN);
  free(body);
  return err;
}

static esp_err_t bt_http_error(httpd_req_t *req, const char *status,
                               const char *error) {
  cJSON *json = cJSON_CreateObject();
  if (json) {
    cJSON_AddBoolToObject(json, "success", false);
    cJSON_AddStringToObject(json, "error", error);
  }
  return bt_json_response(req, status, json);
}

static bool bt_query_value(httpd_req_t *req, const char *name, char *value,
                           size_t size) {
  char query[128];
  size_t length = httpd_req_get_url_query_len(req);
  if (!length || length >= sizeof(query) ||
      httpd_req_get_url_query_str(req, query, sizeof(query)) != ESP_OK) {
    return false;
  }
  return httpd_query_key_value(query, name, value, size) == ESP_OK;
}

static esp_err_t bt_status_get_handler(httpd_req_t *req) {
  return bt_json_response(req, "200 OK", bt_uart_get_cache("status", NULL));
}

static esp_err_t bt_devices_get_handler(httpd_req_t *req) {
  char type[16];
  if (!bt_query_value(req, "type", type, sizeof(type)) ||
      (strcmp(type, "discovered") && strcmp(type, "bonded"))) {
    return bt_http_error(req, "400 Bad Request",
                         "type must be discovered or bonded");
  }
  return bt_json_response(req, "200 OK", bt_uart_get_cache("devices", type));
}

static esp_err_t bt_diagnostics_get_handler(httpd_req_t *req) {
  static const char *const sections[] = {"summary",
                                         "link",
                                         "sbc",
                                         "audio.input",
                                         "audio.encoder",
                                         "audio.packet",
                                         "transport.queue",
                                         "transport.timing",
                                         "system",
                                         "uart",
                                         NULL};
  char section[24] = "link";
  if (httpd_req_get_url_query_len(req) &&
      !bt_query_value(req, "section", section, sizeof(section))) {
    return bt_http_error(req, "400 Bad Request", "Invalid section query");
  }
  for (unsigned i = 0; sections[i]; ++i) {
    if (!strcmp(section, sections[i])) {
      return bt_json_response(req, "200 OK",
                              bt_uart_get_cache("diagnostics", section));
    }
  }
  return bt_http_error(req, "400 Bad Request", "Unknown diagnostic section");
}

static esp_err_t bt_settings_get_handler(httpd_req_t *req) {
  return bt_json_response(req, "200 OK", bt_uart_get_cache("settings", NULL));
}

static esp_err_t bt_operation_get_handler(httpd_req_t *req) {
  char id[11];
  if (!bt_query_value(req, "id", id, sizeof(id)) || !id[0]) {
    return bt_http_error(req, "400 Bad Request", "Expected an operation id");
  }
  for (unsigned i = 0; id[i]; ++i) {
    if (id[i] < '0' || id[i] > '9') {
      return bt_http_error(req, "400 Bad Request", "Invalid operation id");
    }
  }
  unsigned long long number = strtoull(id, NULL, 10);
  if (!number || number > UINT32_MAX) {
    return bt_http_error(req, "400 Bad Request", "Invalid operation id");
  }
  cJSON *operation = bt_uart_get_cache("operation", id);
  if (!operation) {
    return bt_http_error(req, "404 Not Found", "Operation expired or unknown");
  }
  return bt_json_response(req, "200 OK", operation);
}

static esp_err_t bt_submit_response(httpd_req_t *req, const char *action,
                                    const cJSON *args) {
  uint32_t id = 0;
  esp_err_t err = bt_uart_submit(action, args, &id);
  if (err != ESP_OK) {
    const char *status = err == ESP_ERR_INVALID_ARG     ? "400 Bad Request"
                         : err == ESP_ERR_NOT_SUPPORTED ? "409 Conflict"
                         : err == ESP_ERR_INVALID_STATE
                             ? "409 Conflict"
                             : "503 Service Unavailable";
    return bt_http_error(req, status, esp_err_to_name(err));
  }
  cJSON *json = cJSON_CreateObject();
  if (json) {
    cJSON_AddNumberToObject(json, "operation_id", id);
    cJSON_AddBoolToObject(json, "success", true);
  }
  return bt_json_response(req, "202 Accepted", json);
}

static cJSON *bt_recv_json(httpd_req_t *req) {
  char *body = recv_body(req, 1024);
  if (!body)
    return NULL;
  /* Bound parser recursion to the same eight levels as the UART protocol. */
  unsigned depth = 0;
  bool in_string = false, escaped = false, valid_depth = true;
  for (size_t i = 0; i < req->content_len; ++i) {
    char ch = body[i];
    if (in_string) {
      if (escaped)
        escaped = false;
      else if (ch == '\\')
        escaped = true;
      else if (ch == '"')
        in_string = false;
    } else if (ch == '"')
      in_string = true;
    else if (ch == '{' || ch == '[') {
      if (++depth > 8) {
        valid_depth = false;
        break;
      }
    } else if (ch == '}' || ch == ']') {
      if (!depth) {
        valid_depth = false;
        break;
      }
      --depth;
    }
  }
  /* Embedded NUL must not conceal trailing bytes from cJSON. */
  cJSON *json = !valid_depth || memchr(body, '\0', req->content_len)
                    ? NULL
                    : cJSON_ParseWithOpts(body, NULL, true);
  free(body);
  if (!cJSON_IsObject(json)) {
    cJSON_Delete(json);
    return NULL;
  }
  return json;
}

static esp_err_t bt_settings_post_handler(httpd_req_t *req) {
  cJSON *json = bt_recv_json(req);
  if (!json) {
    return bt_http_error(req, "400 Bad Request",
                         "Expected a JSON object of at most 1024 bytes");
  }
  bool valid = json->child != NULL;
  const cJSON *field;
  cJSON_ArrayForEach(field, json) {
    if (!strcmp(field->string, "auto_connect") ||
        !strcmp(field->string, "volume_sync")) {
      valid = valid && cJSON_IsBool(field);
    } else if (!strcmp(field->string, "codec")) {
      valid = valid && cJSON_IsString(field) &&
              (!strcmp(field->valuestring, "sbc") ||
               !strcmp(field->valuestring, "aac") ||
               !strcmp(field->valuestring, "auto"));
    } else if (!strcmp(field->string, "aac_bitrate")) {
      valid = valid && json_int_in_range(field, 64000, 256000);
    } else {
      valid = false;
    }
    /* Duplicate settings are ambiguous even if their values happen to agree. */
    const cJSON *other;
    for (other = field->next; other; other = other->next) {
      if (!strcmp(field->string, other->string))
        valid = false;
    }
  }
  esp_err_t err = valid ? bt_submit_response(req, "settings.set", json)
                        : bt_http_error(req, "400 Bad Request",
                                        "Invalid Bluetooth settings");
  cJSON_Delete(json);
  return err;
}

static esp_err_t bt_action_post_handler(httpd_req_t *req) {
  static const char *const actions[] = {"bt.scan.start",  "bt.scan.stop",
                                        "bt.connect",     "bt.disconnect",
                                        "bt.bond.remove", "bt.pair.reply",
                                        "stream.start",   "stream.stop",
                                        "retry",          NULL};
  cJSON *json = bt_recv_json(req);
  if (!json) {
    return bt_http_error(req, "400 Bad Request",
                         "Expected a JSON object of at most 1024 bytes");
  }
  const cJSON *action = cJSON_GetObjectItemCaseSensitive(json, "action");
  const cJSON *args = cJSON_GetObjectItemCaseSensitive(json, "args");
  bool valid = cJSON_IsString(action) && (!args || cJSON_IsObject(args));
  bool allowed = false;
  const cJSON *field;
  cJSON_ArrayForEach(field, json) {
    if (strcmp(field->string, "action") && strcmp(field->string, "args"))
      valid = false;
    for (const cJSON *other = field->next; other; other = other->next) {
      if (!strcmp(field->string, other->string))
        valid = false;
    }
  }
  if (valid) {
    for (unsigned i = 0; actions[i]; ++i) {
      if (!strcmp(action->valuestring, actions[i]))
        allowed = true;
    }
  }
  esp_err_t err = valid && allowed
                      ? bt_submit_response(req, action->valuestring, args)
                      : bt_http_error(req, "400 Bad Request",
                                      "Invalid Bluetooth action or args");
  cJSON_Delete(json);
  return err;
}

static esp_err_t audio_sync_response(httpd_req_t *req, const char *error) {
  cJSON *json = cJSON_CreateObject();
  if (!json) {
    httpd_resp_send_500(req);
    return ESP_FAIL;
  }
  cJSON_AddBoolToObject(json, "success", error == NULL);
  cJSON_AddNumberToObject(json, "offset_ms",
                          settings_get_audio_sync_offset_ms());
  cJSON_AddNumberToObject(json, "min_ms", SETTINGS_AUDIO_SYNC_OFFSET_MIN_MS);
  cJSON_AddNumberToObject(json, "max_ms", SETTINGS_AUDIO_SYNC_OFFSET_MAX_MS);
  if (error) {
    cJSON_AddStringToObject(json, "error", error);
  }
  char *json_str = cJSON_PrintUnformatted(json);
  cJSON_Delete(json);
  if (!json_str) {
    httpd_resp_send_500(req);
    return ESP_FAIL;
  }
  httpd_resp_set_type(req, "application/json");
  httpd_resp_set_hdr(req, "Cache-Control", "no-store");
  esp_err_t err = httpd_resp_send(req, json_str, HTTPD_RESP_USE_STRLEN);
  free(json_str);
  return err;
}

static esp_err_t audio_sync_get_handler(httpd_req_t *req) {
  return audio_sync_response(req, NULL);
}

static esp_err_t audio_sync_post_handler(httpd_req_t *req) {
  char *content = recv_body(req, 128);
  if (!content) {
    httpd_resp_set_status(req, "400 Bad Request");
    return audio_sync_response(req,
                               "Expected a JSON body of at most 128 bytes");
  }
  cJSON *json = cJSON_ParseWithOpts(content, NULL, true);
  free(content);
  cJSON *val = cJSON_GetObjectItemCaseSensitive(json, "offset_ms");
  if (!cJSON_IsObject(json) ||
      !json_int_in_range(val, SETTINGS_AUDIO_SYNC_OFFSET_MIN_MS,
                         SETTINGS_AUDIO_SYNC_OFFSET_MAX_MS)) {
    cJSON_Delete(json);
    httpd_resp_set_status(req, "400 Bad Request");
    return audio_sync_response(
        req, "offset_ms must be an integer from -1000 to 1000");
  }
  esp_err_t err = settings_set_audio_sync_offset_ms(val->valueint);
  cJSON_Delete(json);
  if (err != ESP_OK) {
    httpd_resp_set_status(req, "500 Internal Server Error");
    return audio_sync_response(req, esp_err_to_name(err));
  }
  return audio_sync_response(req, NULL);
}

#endif

static esp_err_t channel_mode_get_handler(httpd_req_t *req) {
  cJSON *json = cJSON_CreateObject();
  cJSON_AddNumberToObject(json, "mode", audio_output_get_channel_mode());
  cJSON_AddBoolToObject(json, "locked", audio_output_channel_mode_locked());
  cJSON_AddBoolToObject(json, "dsp", audio_output_channel_mode_in_dsp());
  cJSON_AddBoolToObject(json, "success", true);
  char *json_str = cJSON_Print(json);
  httpd_resp_set_type(req, "application/json");
  httpd_resp_send(req, json_str, HTTPD_RESP_USE_STRLEN);
  free(json_str);
  cJSON_Delete(json);
  return ESP_OK;
}

static esp_err_t channel_mode_post_handler(httpd_req_t *req) {
  char *content = recv_body(req, 128);
  if (!content) {
    httpd_resp_send_500(req);
    return ESP_FAIL;
  }

  cJSON *json = cJSON_Parse(content);
  free(content);
  if (!json) {
    httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid JSON");
    return ESP_FAIL;
  }

  cJSON *response = cJSON_CreateObject();
  cJSON *val = cJSON_GetObjectItem(json, "mode");
  if (json_int_in_range(val, AUDIO_CHANNEL_STEREO, AUDIO_CHANNEL_MONO)) {
    audio_output_set_channel_mode((audio_channel_mode_t)val->valueint);
    cJSON_AddBoolToObject(response, "success", true);
    /* Boards with two amplifiers keep stereo whatever was asked for. */
    cJSON_AddNumberToObject(response, "mode", audio_output_get_channel_mode());
    cJSON_AddBoolToObject(response, "locked",
                          audio_output_channel_mode_locked());
  } else {
    cJSON_AddBoolToObject(response, "success", false);
    cJSON_AddStringToObject(response, "error", "Expected {\"mode\": 0-3}");
  }

  char *json_str = cJSON_Print(response);
  httpd_resp_set_type(req, "application/json");
  httpd_resp_send(req, json_str, HTTPD_RESP_USE_STRLEN);
  free(json_str);
  cJSON_Delete(json);
  cJSON_Delete(response);
  return ESP_OK;
}

#if defined(CONFIG_PRODUCT_DSPBOX_PRO) && defined(CONFIG_DISPLAY_ENABLED)
static esp_err_t display_sleep_get_handler(httpd_req_t *req) {
  cJSON *json = cJSON_CreateObject();
  int32_t standby = display_get_standby_sleep_timeout_s();
  int32_t playing = display_get_playing_sleep_timeout_s();
  cJSON_AddNumberToObject(json, "standby", standby);
  cJSON_AddNumberToObject(json, "playing", playing);
  // Back-compat alias for older WebUI / clients.
  cJSON_AddNumberToObject(json, "sleep", standby);
  cJSON_AddBoolToObject(json, "success", true);
  char *json_str = cJSON_Print(json);
  httpd_resp_set_type(req, "application/json");
  httpd_resp_send(req, json_str, HTTPD_RESP_USE_STRLEN);
  free(json_str);
  cJSON_Delete(json);
  return ESP_OK;
}

static esp_err_t display_sleep_post_handler(httpd_req_t *req) {
  char *content = recv_body(req, 128);
  if (!content) {
    httpd_resp_send_500(req);
    return ESP_FAIL;
  }

  cJSON *json = cJSON_Parse(content);
  free(content);
  if (!json) {
    httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid JSON");
    return ESP_FAIL;
  }

  cJSON *response = cJSON_CreateObject();
  cJSON *standby = cJSON_GetObjectItem(json, "standby");
  cJSON *playing = cJSON_GetObjectItem(json, "playing");
  cJSON *legacy = cJSON_GetObjectItem(json, "sleep");
  bool ok = false;

  if (standby && json_int_in_range(standby, -1, 3600)) {
    int32_t s = standby->valueint;
    settings_set_display_sleep(s);
    display_set_standby_sleep_timeout_s(s);
    ok = true;
  } else if (legacy && json_int_in_range(legacy, -1, 3600)) {
    int32_t s = legacy->valueint;
    settings_set_display_sleep(s);
    display_set_standby_sleep_timeout_s(s);
    ok = true;
  }

  if (playing && json_int_in_range(playing, -1, 3600)) {
    int32_t s = playing->valueint;
    settings_set_display_sleep_playing(s);
    display_set_playing_sleep_timeout_s(s);
    ok = true;
  }

  if (ok) {
    cJSON_AddBoolToObject(response, "success", true);
    cJSON_AddNumberToObject(response, "standby",
                            display_get_standby_sleep_timeout_s());
    cJSON_AddNumberToObject(response, "playing",
                            display_get_playing_sleep_timeout_s());
    cJSON_AddNumberToObject(response, "sleep",
                            display_get_standby_sleep_timeout_s());
  } else {
    cJSON_AddBoolToObject(response, "success", false);
    cJSON_AddStringToObject(response, "error",
                            "Expected {\"standby\": -1..3600} and/or "
                            "{\"playing\": -1..3600}");
  }

  char *json_str = cJSON_Print(response);
  httpd_resp_set_type(req, "application/json");
  httpd_resp_send(req, json_str, HTTPD_RESP_USE_STRLEN);
  free(json_str);
  cJSON_Delete(json);
  cJSON_Delete(response);
  return ESP_OK;
}

static esp_err_t display_title_mode_get_handler(httpd_req_t *req) {
  const char *mode =
      (display_get_title_mode() == DISPLAY_TITLE_DEVICE) ? "device" : "model";
  cJSON *json = cJSON_CreateObject();
  cJSON_AddStringToObject(json, "mode", mode);
  cJSON_AddBoolToObject(json, "success", true);
  char *json_str = cJSON_Print(json);
  httpd_resp_set_type(req, "application/json");
  httpd_resp_send(req, json_str, HTTPD_RESP_USE_STRLEN);
  free(json_str);
  cJSON_Delete(json);
  return ESP_OK;
}

static esp_err_t display_title_mode_post_handler(httpd_req_t *req) {
  char *content = recv_body(req, 64);
  if (!content) {
    httpd_resp_send_500(req);
    return ESP_FAIL;
  }

  cJSON *json = cJSON_Parse(content);
  free(content);
  if (!json) {
    httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid JSON");
    return ESP_FAIL;
  }

  cJSON *response = cJSON_CreateObject();
  cJSON *val = cJSON_GetObjectItem(json, "mode");
  if (cJSON_IsString(val) && val->valuestring &&
      (strcmp(val->valuestring, "model") == 0 ||
       strcmp(val->valuestring, "device") == 0)) {
    settings_set_title_mode(val->valuestring);
    display_set_title_mode(strcmp(val->valuestring, "device") == 0
                               ? DISPLAY_TITLE_DEVICE
                               : DISPLAY_TITLE_MODEL);
    cJSON_AddBoolToObject(response, "success", true);
    cJSON_AddStringToObject(response, "mode",
                            (display_get_title_mode() == DISPLAY_TITLE_DEVICE)
                                ? "device"
                                : "model");
  } else {
    cJSON_AddBoolToObject(response, "success", false);
    cJSON_AddStringToObject(response, "error",
                            "Expected {\"mode\": \"model\"|\"device\"}");
  }

  char *json_str = cJSON_Print(response);
  httpd_resp_set_type(req, "application/json");
  httpd_resp_send(req, json_str, HTTPD_RESP_USE_STRLEN);
  free(json_str);
  cJSON_Delete(json);
  cJSON_Delete(response);
  return ESP_OK;
}
#endif

#if defined(CONFIG_PRODUCT_DSPBOX_PRO) && defined(CONFIG_BT_SOC_UART_ENABLE)
#include "bt_soc_uart.h"

static esp_err_t bt_media_display_get_handler(httpd_req_t *req) {
  cJSON *json = cJSON_CreateObject();
  cJSON_AddBoolToObject(json, "enabled", bt_soc_get_bt_media_display());
  cJSON_AddBoolToObject(json, "success", true);
  char *json_str = cJSON_Print(json);
  httpd_resp_set_type(req, "application/json");
  httpd_resp_send(req, json_str, HTTPD_RESP_USE_STRLEN);
  free(json_str);
  cJSON_Delete(json);
  return ESP_OK;
}

static esp_err_t bt_media_display_post_handler(httpd_req_t *req) {
  char *content = recv_body(req, 64);
  if (!content) {
    httpd_resp_send_500(req);
    return ESP_FAIL;
  }

  cJSON *json = cJSON_Parse(content);
  free(content);
  if (!json) {
    httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid JSON");
    return ESP_FAIL;
  }

  cJSON *response = cJSON_CreateObject();
  cJSON *val = cJSON_GetObjectItem(json, "enabled");
  if (cJSON_IsBool(val)) {
    bool on = cJSON_IsTrue(val);
    settings_set_bt_media_display(on);
    bt_soc_set_bt_media_display(on);
    cJSON_AddBoolToObject(response, "success", true);
    cJSON_AddBoolToObject(response, "enabled", bt_soc_get_bt_media_display());
  } else {
    cJSON_AddBoolToObject(response, "success", false);
    cJSON_AddStringToObject(response, "error",
                            "Expected {\"enabled\": true|false}");
  }

  char *json_str = cJSON_Print(response);
  httpd_resp_set_type(req, "application/json");
  httpd_resp_send(req, json_str, HTTPD_RESP_USE_STRLEN);
  free(json_str);
  cJSON_Delete(json);
  cJSON_Delete(response);
  return ESP_OK;
}
#endif

#if defined(CONFIG_PRODUCT_ANYPLAY_CUBE) || defined(CONFIG_PRODUCT_DSPBOX_PRO)
static esp_err_t product_manifest_handler(httpd_req_t *req) {
  httpd_resp_set_hdr(req, "Cache-Control", "no-store");
  return serve_spiffs_file(req, "/spiffs/www/product-manifest.json",
                           "application/json");
}
#endif

static void product_metadata(cJSON *info) {
  const esp_app_desc_t *app = esp_app_get_description();
  cJSON_AddStringToObject(info, "product_id", PRODUCT_ID);
  cJSON_AddStringToObject(info, "device_model", CONFIG_DEVICE_MODEL);
  cJSON_AddStringToObject(info, "device_model_disp", CONFIG_DEVICE_MODEL_DISP);
  cJSON_AddStringToObject(info, "firmware_version", app->version);
  cJSON_AddStringToObject(info, "airplay_version", UPSTREAM_VERSION);
  cJSON_AddNumberToObject(info, "webui_schema", 3);
  cJSON *capabilities = cJSON_AddObjectToObject(info, "capabilities");
#if defined(CONFIG_PRODUCT_ANYPLAY_CUBE) || defined(CONFIG_PRODUCT_DSPBOX_PRO)
  cJSON_AddBoolToObject(capabilities, "datetime", true);
  cJSON_AddBoolToObject(capabilities, "night_mode", true);
  cJSON_AddBoolToObject(capabilities, "airplay_identity", true);
#else
  cJSON_AddBoolToObject(capabilities, "datetime", false);
  cJSON_AddBoolToObject(capabilities, "night_mode", false);
  cJSON_AddBoolToObject(capabilities, "airplay_identity", false);
#endif
#ifdef CONFIG_PRODUCT_ANYPLAY_CUBE
  cJSON_AddBoolToObject(capabilities, "software_eq", true);
  cJSON_AddBoolToObject(capabilities, "bt_transmitter", true);
  cJSON_AddBoolToObject(capabilities, "audio_sync", true);
  cJSON_AddBoolToObject(capabilities, "name_follow", true);
  cJSON_AddBoolToObject(capabilities, "button", true);
#else
  cJSON_AddBoolToObject(capabilities, "software_eq", false);
  cJSON_AddBoolToObject(capabilities, "bt_transmitter", false);
  cJSON_AddBoolToObject(capabilities, "audio_sync", false);
  cJSON_AddBoolToObject(capabilities, "name_follow", false);
  cJSON_AddBoolToObject(capabilities, "button", false);
#endif
#ifdef CONFIG_ANYPLAY_CUBE_USB_HOST
  cJSON_AddBoolToObject(capabilities, "usb_host", true);
#else
  cJSON_AddBoolToObject(capabilities, "usb_host", false);
#endif
#ifdef CONFIG_PRODUCT_DSPBOX_PRO
  cJSON_AddBoolToObject(capabilities, "bp1048", true);
  cJSON_AddBoolToObject(capabilities, "volume_protection", true);
#else
  cJSON_AddBoolToObject(capabilities, "bp1048", false);
  cJSON_AddBoolToObject(capabilities, "volume_protection", false);
#endif
#if defined(CONFIG_PRODUCT_DSPBOX_PRO) && defined(CONFIG_DISPLAY_ENABLED)
  cJSON_AddBoolToObject(capabilities, "display", true);
#else
  cJSON_AddBoolToObject(capabilities, "display", false);
#endif
}

/** Product identity is dynamic, so a shared SPIFFS does not hard-code branding.
 */
static esp_err_t brand_js_handler(httpd_req_t *req) {
  cJSON *brand = cJSON_CreateObject();
  if (!brand) {
    httpd_resp_send_500(req);
    return ESP_ERR_NO_MEM;
  }
  product_metadata(brand);
  char *json = cJSON_PrintUnformatted(brand);
  cJSON_Delete(brand);
  if (!json) {
    httpd_resp_send_500(req);
    return ESP_ERR_NO_MEM;
  }
  httpd_resp_set_type(req, "application/javascript");
  httpd_resp_set_hdr(req, "Cache-Control", "no-store");
  esp_err_t err =
      httpd_resp_send_chunk(req, "window.PRODUCT=", HTTPD_RESP_USE_STRLEN);
  if (err == ESP_OK)
    err = httpd_resp_send_chunk(req, json, HTTPD_RESP_USE_STRLEN);
  free(json);
  if (err == ESP_OK)
    err = httpd_resp_send_chunk(
        req,
        ";window.PRODUCT_ID=PRODUCT.product_id;"
        "window.DEVICE_MODEL=PRODUCT.device_model;"
        "window.DEVICE_MODEL_DISP=PRODUCT.device_model_disp;"
        "window.FIRMWARE_VERSION=PRODUCT.firmware_version;"
        "window.UPSTREAM_VERSION=PRODUCT.airplay_version;"
        "window.WEBUI_SCHEMA=PRODUCT.webui_schema;"
        "window.PRODUCT_CAPABILITIES=PRODUCT.capabilities;\n",
        HTTPD_RESP_USE_STRLEN);
  if (err == ESP_OK)
    err = httpd_resp_send_chunk(req, NULL, 0);
  return err;
}

static esp_err_t language_get_handler(httpd_req_t *req) {
  char lang[3] = "zh"; // default if NVS unset
  settings_get_language(lang, sizeof(lang));
  cJSON *json = cJSON_CreateObject();
  cJSON_AddStringToObject(json, "lang", lang);
  cJSON_AddBoolToObject(json, "success", true);
  char *json_str = cJSON_Print(json);
  httpd_resp_set_type(req, "application/json");
  httpd_resp_send(req, json_str, HTTPD_RESP_USE_STRLEN);
  free(json_str);
  cJSON_Delete(json);
  return ESP_OK;
}

static esp_err_t language_post_handler(httpd_req_t *req) {
  char *content = recv_body(req, 32);
  if (!content) {
    httpd_resp_send_500(req);
    return ESP_FAIL;
  }

  cJSON *json = cJSON_Parse(content);
  free(content);
  if (!json) {
    httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid JSON");
    return ESP_FAIL;
  }

  cJSON *response = cJSON_CreateObject();
  cJSON *val = cJSON_GetObjectItem(json, "lang");
  const char *s = cJSON_GetStringValue(val);
  if (s && (strcmp(s, "zh") == 0 || strcmp(s, "en") == 0)) {
    settings_set_language(s);
#ifdef CONFIG_PRODUCT_DSPBOX_PRO
    display_set_language(s);
#endif
    cJSON_AddBoolToObject(response, "success", true);
    char lang[3] = "zh";
    settings_get_language(lang, sizeof(lang));
    cJSON_AddStringToObject(response, "lang", lang);
  } else {
    cJSON_AddBoolToObject(response, "success", false);
    cJSON_AddStringToObject(response, "error",
                            "Expected {\"lang\": \"zh\"|\"en\"}");
  }

  char *json_str = cJSON_Print(response);
  httpd_resp_set_type(req, "application/json");
  httpd_resp_send(req, json_str, HTTPD_RESP_USE_STRLEN);
  free(json_str);
  cJSON_Delete(json);
  cJSON_Delete(response);
  return ESP_OK;
}

/* AirPlay dB scale, matching playback_control's clamp. */
#define VOLUME_UI_MIN_DB (-30.0f)
#define VOLUME_UI_MAX_DB 0.0f

static esp_err_t volume_get_handler(httpd_req_t *req) {
  float db = -15.0f;
  settings_get_volume(&db);
  cJSON *json = cJSON_CreateObject();
  cJSON_AddNumberToObject(json, "volume_db", db);
  cJSON_AddNumberToObject(json, "min", VOLUME_UI_MIN_DB);
  cJSON_AddNumberToObject(json, "max", VOLUME_UI_MAX_DB);
  cJSON_AddBoolToObject(json, "muted", playback_control_is_muted());
  cJSON_AddBoolToObject(json, "success", true);
  char *json_str = cJSON_Print(json);
  httpd_resp_set_type(req, "application/json");
  httpd_resp_send(req, json_str, HTTPD_RESP_USE_STRLEN);
  free(json_str);
  cJSON_Delete(json);
  return ESP_OK;
}

static esp_err_t volume_post_handler(httpd_req_t *req) {
  char *content = recv_body(req, 512);
  if (!content) {
    httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid body");
    return ESP_FAIL;
  }
  cJSON *json = cJSON_Parse(content);
  free(content);
  cJSON *val = json ? cJSON_GetObjectItem(json, "volume_db") : NULL;
  if (!val || !cJSON_IsNumber(val)) {
    cJSON_Delete(json);
    httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Expected volume_db");
    return ESP_FAIL;
  }
  float db = (float)val->valuedouble;
  bool persist = cJSON_IsTrue(cJSON_GetObjectItem(json, "persist"));
  cJSON_Delete(json);
  if (db < VOLUME_UI_MIN_DB) {
    db = VOLUME_UI_MIN_DB;
  }
  if (db > VOLUME_UI_MAX_DB) {
    db = VOLUME_UI_MAX_DB;
  }
  playback_control_set_volume_db(db);
  if (persist) {
    settings_persist_volume();
  }

  cJSON *response = cJSON_CreateObject();
  cJSON_AddBoolToObject(response, "success", true);
  cJSON_AddNumberToObject(response, "volume_db", db);
  char *json_str = cJSON_Print(response);
  httpd_resp_set_type(req, "application/json");
  httpd_resp_send(req, json_str, HTTPD_RESP_USE_STRLEN);
  free(json_str);
  cJSON_Delete(response);
  return ESP_OK;
}

#ifdef DAC_HAS_SUB_OFFSET
static esp_err_t sub_offset_get_handler(httpd_req_t *req) {
  cJSON *json = cJSON_CreateObject();
  cJSON_AddNumberToObject(json, "offset", dac_get_sub_offset_db());
  cJSON_AddNumberToObject(json, "min", DAC_SUB_OFFSET_MIN_DB);
  cJSON_AddNumberToObject(json, "max", DAC_SUB_OFFSET_MAX_DB);
  cJSON_AddBoolToObject(json, "available", dac_has_sub());
  cJSON_AddBoolToObject(json, "success", true);
  char *json_str = cJSON_Print(json);
  httpd_resp_set_type(req, "application/json");
  httpd_resp_send(req, json_str, HTTPD_RESP_USE_STRLEN);
  free(json_str);
  cJSON_Delete(json);
  return ESP_OK;
}

static esp_err_t sub_offset_post_handler(httpd_req_t *req) {
  char *content = recv_body(req, 2048);
  if (!content) {
    httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid body");
    return ESP_FAIL;
  }

  cJSON *json = cJSON_Parse(content);
  free(content);
  if (!json) {
    httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid JSON");
    return ESP_FAIL;
  }

  cJSON *response = cJSON_CreateObject();
  cJSON *val = cJSON_GetObjectItem(json, "offset");
  if (val && cJSON_IsNumber(val)) {
    float off = (float)val->valuedouble;
    if (off < DAC_SUB_OFFSET_MIN_DB) {
      off = DAC_SUB_OFFSET_MIN_DB;
    }
    if (off > DAC_SUB_OFFSET_MAX_DB) {
      off = DAC_SUB_OFFSET_MAX_DB;
    }
    dac_set_sub_offset_db(off);
    if (settings_set_sub_offset(off) == ESP_OK) {
      cJSON_AddBoolToObject(response, "success", true);
    } else {
      cJSON_AddBoolToObject(response, "success", false);
      cJSON_AddStringToObject(response, "error", "Applied but could not save");
    }
  } else {
    cJSON_AddBoolToObject(response, "success", false);
    cJSON_AddStringToObject(response, "error", "Expected {\"offset\": dB}");
  }

  char *json_str = cJSON_Print(response);
  httpd_resp_set_type(req, "application/json");
  httpd_resp_send(req, json_str, HTTPD_RESP_USE_STRLEN);
  free(json_str);
  cJSON_Delete(json);
  cJSON_Delete(response);
  return ESP_OK;
}
#endif /* DAC_HAS_SUB_OFFSET */

#ifdef DAC_HAS_CH_TRIM
static void ch_trim_add_state(cJSON *json) {
  cJSON *arr = cJSON_AddArrayToObject(json, "channels");
  for (int ch = 0; ch < TAS57XX_CHANNELS; ch++) {
    cJSON *o = cJSON_CreateObject();
    cJSON_AddNumberToObject(o, "trim", dac_tas57xx_get_channel_trim_db(ch));
    cJSON_AddBoolToObject(o, "mute", dac_tas57xx_get_channel_mute(ch));
    cJSON_AddItemToArray(arr, o);
  }
  cJSON_AddNumberToObject(json, "min", DAC_CH_TRIM_MIN_DB);
  cJSON_AddNumberToObject(json, "max", DAC_CH_TRIM_MAX_DB);
}

static esp_err_t ch_trim_get_handler(httpd_req_t *req) {
  cJSON *json = cJSON_CreateObject();
  ch_trim_add_state(json);
  cJSON_AddBoolToObject(json, "success", true);
  char *json_str = cJSON_Print(json);
  httpd_resp_set_type(req, "application/json");
  httpd_resp_send(req, json_str, HTTPD_RESP_USE_STRLEN);
  free(json_str);
  cJSON_Delete(json);
  return ESP_OK;
}

static esp_err_t ch_trim_post_handler(httpd_req_t *req) {
  char *content = recv_body(req, 512);
  if (!content) {
    httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid body");
    return ESP_FAIL;
  }

  cJSON *json = cJSON_Parse(content);
  free(content);
  cJSON *arr = json ? cJSON_GetObjectItem(json, "channels") : NULL;
  if (!cJSON_IsArray(arr) || cJSON_GetArraySize(arr) != TAS57XX_CHANNELS) {
    cJSON_Delete(json);
    httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST,
                        "Expected {\"channels\":[{\"trim\":dB,\"mute\":bool},"
                        "{...}]}");
    return ESP_FAIL;
  }

  /* Mute is a listening aid rather than a setting, so only the trims are
   * written back to NVS. */
  bool trim_changed = false;
  for (int ch = 0; ch < TAS57XX_CHANNELS; ch++) {
    cJSON *o = cJSON_GetArrayItem(arr, ch);
    cJSON *trim = cJSON_GetObjectItem(o, "trim");
    cJSON *mute = cJSON_GetObjectItem(o, "mute");
    if (cJSON_IsNumber(trim)) {
      dac_tas57xx_set_channel_trim_db(ch, (float)trim->valuedouble);
      trim_changed = true;
    }
    if (cJSON_IsBool(mute)) {
      dac_tas57xx_set_channel_mute(ch, cJSON_IsTrue(mute));
    }
  }
  cJSON_Delete(json);

  esp_err_t save_err = ESP_OK;
  if (trim_changed) {
    float saved[TAS57XX_CHANNELS];
    for (int ch = 0; ch < TAS57XX_CHANNELS; ch++) {
      saved[ch] = dac_tas57xx_get_channel_trim_db(ch);
    }
    save_err = settings_set_channel_trim(saved);
  }

  cJSON *response = cJSON_CreateObject();
  ch_trim_add_state(response);
  if (save_err == ESP_OK) {
    cJSON_AddBoolToObject(response, "success", true);
  } else {
    cJSON_AddBoolToObject(response, "success", false);
    cJSON_AddStringToObject(response, "error", "Applied but could not save");
  }
  char *json_str = cJSON_Print(response);
  httpd_resp_set_type(req, "application/json");
  httpd_resp_send(req, json_str, HTTPD_RESP_USE_STRLEN);
  free(json_str);
  cJSON_Delete(response);
  return ESP_OK;
}
#endif /* DAC_HAS_CH_TRIM */

#ifdef CONFIG_DAC_TAS58XX
/* How the primary amplifier is wired: bridged (PBTL) mono or a stereo pair.
 * Available on every TAS58xx board, single- or dual-DAC alike — a bridged
 * primary drives one speaker from the summed L+R. */
static esp_err_t pbtl_get_handler(httpd_req_t *req) {
  cJSON *json = cJSON_CreateObject();
  cJSON_AddNumberToObject(json, "devices", dac_tas58xx_get_device_count());
  cJSON_AddBoolToObject(json, "pbtl", dac_tas58xx_get_first_pbtl());
  cJSON_AddBoolToObject(json, "restart_required",
                        dac_tas58xx_get_first_pbtl() !=
                            dac_tas58xx_get_active_first_pbtl());
  cJSON_AddBoolToObject(json, "forced", dac_tas58xx_is_first_pbtl_forced());
  cJSON_AddBoolToObject(json, "success", true);
  char *json_str = cJSON_Print(json);
  httpd_resp_set_type(req, "application/json");
  httpd_resp_send(req, json_str, HTTPD_RESP_USE_STRLEN);
  free(json_str);
  cJSON_Delete(json);
  return ESP_OK;
}

static esp_err_t pbtl_post_handler(httpd_req_t *req) {
  char *content = recv_body(req, 128);
  if (!content) {
    httpd_resp_send_500(req);
    return ESP_FAIL;
  }

  cJSON *json = cJSON_Parse(content);
  free(content);
  if (!json) {
    httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid JSON");
    return ESP_FAIL;
  }

  cJSON *response = cJSON_CreateObject();

  if (dac_tas58xx_is_first_pbtl_forced()) {
    /* PBTL mode is forced by configuration - reject any changes */
    cJSON_AddBoolToObject(response, "success", false);
    cJSON_AddStringToObject(
        response, "error",
        "PBTL mode is forced by configuration and cannot be changed");
    cJSON_AddBoolToObject(response, "restart_required", false);
  } else {
    cJSON *val = cJSON_GetObjectItem(json, "pbtl");
    if (!val || !cJSON_IsBool(val)) {
      cJSON_AddBoolToObject(response, "success", false);
      cJSON_AddStringToObject(response, "error", "Expected {\"pbtl\": bool}");
    } else {
      const bool pbtl = cJSON_IsTrue(val);
      dac_tas58xx_set_first_pbtl(pbtl);
      settings_set_first_pbtl(pbtl);
      cJSON_AddBoolToObject(response, "success", true);
      /* PBTL is a control-port setting that can only be changed while the
       * output stage is idle, so the change lands on the next boot. */
      cJSON_AddBoolToObject(response, "restart_required", true);
    }
  }

  char *json_str = cJSON_Print(response);
  httpd_resp_set_type(req, "application/json");
  httpd_resp_send(req, json_str, HTTPD_RESP_USE_STRLEN);
  free(json_str);
  cJSON_Delete(json);
  cJSON_Delete(response);
  return ESP_OK;
}

/* How the second amplifier on a dual-DAC board is wired: bridged (PBTL) mono
 * or a stereo pair. Any crossover between the two is a matter for the biquad
 * chains, so this is the whole of the dual-DAC configuration. */
static esp_err_t dual_mode_get_handler(httpd_req_t *req) {
  cJSON *json = cJSON_CreateObject();
  cJSON_AddNumberToObject(json, "devices", dac_tas58xx_get_device_count());
  cJSON_AddBoolToObject(json, "pbtl", dac_tas58xx_get_second_pbtl());
  cJSON_AddBoolToObject(json, "restart_required",
                        dac_tas58xx_get_second_pbtl() !=
                            dac_tas58xx_get_active_second_pbtl());
  cJSON_AddBoolToObject(json, "success", true);
  char *json_str = cJSON_Print(json);
  httpd_resp_set_type(req, "application/json");
  httpd_resp_send(req, json_str, HTTPD_RESP_USE_STRLEN);
  free(json_str);
  cJSON_Delete(json);
  return ESP_OK;
}

static esp_err_t dual_mode_post_handler(httpd_req_t *req) {
  char *content = recv_body(req, 128);
  if (!content) {
    httpd_resp_send_500(req);
    return ESP_FAIL;
  }

  cJSON *json = cJSON_Parse(content);
  free(content);
  if (!json) {
    httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid JSON");
    return ESP_FAIL;
  }

  cJSON *response = cJSON_CreateObject();
  cJSON *val = cJSON_GetObjectItem(json, "pbtl");
  if (!val || !cJSON_IsBool(val)) {
    cJSON_AddBoolToObject(response, "success", false);
    cJSON_AddStringToObject(response, "error", "Expected {\"pbtl\": bool}");
  } else {
    const bool pbtl = cJSON_IsTrue(val);
    dac_tas58xx_set_second_pbtl(pbtl);
    settings_set_second_pbtl(pbtl);
    cJSON_AddBoolToObject(response, "success", true);
    /* PBTL is a control-port setting that can only be changed while the
     * output stage is idle, so the change lands on the next boot. */
    cJSON_AddBoolToObject(response, "restart_required", true);
  }

  char *json_str = cJSON_Print(response);
  httpd_resp_set_type(req, "application/json");
  httpd_resp_send(req, json_str, HTTPD_RESP_USE_STRLEN);
  free(json_str);
  cJSON_Delete(json);
  cJSON_Delete(response);
  return ESP_OK;
}

/* The two gains. The digital gain, set by hand, is the level AirPlay's full
 * volume maps to. The analog gain matches the supply where the board can read
 * it ("analog_auto"), so the one that matches each fixed USB-PD voltage
 * comes along. */
static esp_err_t send_digital_gain(httpd_req_t *req) {
  static const int volts[] = {5, 9, 12, 15, 20};
  const int supply_mv = dac_tas58xx_get_supply_mv();
  cJSON *json = cJSON_CreateObject();
  cJSON_AddBoolToObject(json, "success", true);
  cJSON_AddNumberToObject(json, "db", dac_tas58xx_get_full_volume_db());
  cJSON_AddNumberToObject(json, "min_db", TAS58XX_FULL_VOLUME_MIN_DB);
  cJSON_AddNumberToObject(json, "analog_db", dac_tas58xx_get_analog_gain_db());
  cJSON_AddNumberToObject(json, "analog_min_db", TAS58XX_ANALOG_GAIN_MIN_DB);
  cJSON_AddBoolToObject(json, "analog_auto", dac_tas58xx_get_analog_auto());
  cJSON_AddNumberToObject(json, "supply_mv", supply_mv);
  if (supply_mv > 0) {
    cJSON_AddNumberToObject(json, "clean_db", dac_tas58xx_clean_db(supply_mv));
  }
  cJSON *rec = cJSON_AddArrayToObject(json, "recommended");
  for (size_t i = 0; i < sizeof volts / sizeof volts[0]; i++) {
    cJSON *r = cJSON_CreateObject();
    cJSON_AddNumberToObject(r, "volts", volts[i]);
    cJSON_AddNumberToObject(r, "db", dac_tas58xx_clean_db(volts[i] * 1000));
    cJSON_AddItemToArray(rec, r);
  }
  char *json_str = cJSON_Print(json);
  httpd_resp_set_type(req, "application/json");
  httpd_resp_send(req, json_str, HTTPD_RESP_USE_STRLEN);
  free(json_str);
  cJSON_Delete(json);
  return ESP_OK;
}

static esp_err_t digital_gain_get_handler(httpd_req_t *req) {
  return send_digital_gain(req);
}

/* {"db": -11} sets the digital gain. {"analog_db": -11} sets the analog gain
 * by hand; {"analog_auto": true} has it match the supply, and
 * {"analog_auto": false} keeps the one it has reached. */
static esp_err_t digital_gain_post_handler(httpd_req_t *req) {
  char *content = recv_body(req, 64);
  if (!content) {
    httpd_resp_send_500(req);
    return ESP_FAIL;
  }
  cJSON *json = cJSON_Parse(content);
  free(content);
  const cJSON *db = json ? cJSON_GetObjectItem(json, "db") : NULL;
  const cJSON *analog = json ? cJSON_GetObjectItem(json, "analog_db") : NULL;
  const cJSON *automatic =
      json ? cJSON_GetObjectItem(json, "analog_auto") : NULL;
  if (cJSON_IsBool(automatic)) {
    const bool on = cJSON_IsTrue(automatic);
    cJSON_Delete(json);
    if (on) {
      dac_tas58xx_set_analog_auto(true);
    } else {
      dac_tas58xx_set_analog_gain_db(dac_tas58xx_get_analog_gain_db());
      settings_set_analog_gain_db(dac_tas58xx_get_analog_gain_db());
    }
    settings_set_analog_auto(on);
    return send_digital_gain(req);
  }
  if (cJSON_IsNumber(analog)) {
    const double analog_db = analog->valuedouble;
    cJSON_Delete(json);
    if (analog_db > 0.0 || analog_db < TAS58XX_ANALOG_GAIN_MIN_DB) {
      httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST,
                          "Expected {\"analog_db\": -15.5..0}");
      return ESP_FAIL;
    }
    dac_tas58xx_set_analog_gain_db((float)analog_db);
    settings_set_analog_gain_db(dac_tas58xx_get_analog_gain_db());
    settings_set_analog_auto(false);
    return send_digital_gain(req);
  }
  if (db == NULL || !cJSON_IsNumber(db) || db->valuedouble > 0.0 ||
      db->valuedouble < TAS58XX_FULL_VOLUME_MIN_DB) {
    cJSON_Delete(json);
    httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST,
                        "Expected {\"db\": -30..0}, {\"analog_db\": "
                        "-15.5..0} or {\"analog_auto\": bool}");
    return ESP_FAIL;
  }
  const float gain_db = (float)db->valuedouble;
  cJSON_Delete(json);

  dac_tas58xx_set_full_volume_db(gain_db);
  settings_set_full_volume_db(dac_tas58xx_get_full_volume_db());
  return send_digital_gain(req);
}
#endif /* CONFIG_DAC_TAS58XX */

#ifdef CONFIG_HUSB238A
/* The USB-PD trigger: what the charger offers, what it agreed to, and the
 * voltage the board asks it for on every boot. */
static esp_err_t send_usb_pd(httpd_req_t *req) {
  husb238a_status_t status;
  const esp_err_t err = husb238a_get_status(&status);

  cJSON *json = cJSON_CreateObject();
  cJSON_AddBoolToObject(json, "success", err == ESP_OK);
  if (err != ESP_OK) {
    cJSON_AddStringToObject(json, "error", esp_err_to_name(err));
  }
  cJSON_AddBoolToObject(json, "attached", status.attached);
  cJSON_AddBoolToObject(json, "pd", status.pd);
  cJSON_AddBoolToObject(json, "auto", settings_get_usb_pd_auto());
  cJSON_AddNumberToObject(json, "volts", status.requested_volts);
  cJSON_AddNumberToObject(json, "max_volts", status.max_volts);
  cJSON_AddNumberToObject(json, "supply_mv", status.supply_mv);
  cJSON *choices = cJSON_AddArrayToObject(json, "choices");
  cJSON *offers = cJSON_AddArrayToObject(json, "offers");
  for (int i = 0; i < HUSB238A_FIXED_PDOS; i++) {
    const int volts = husb238a_fixed_volts[i];
    if (volts <= status.max_volts) {
      cJSON_AddItemToArray(choices, cJSON_CreateNumber(volts));
    }
    if (status.offer_ma[i] > 0) {
      cJSON *offer = cJSON_CreateObject();
      cJSON_AddNumberToObject(offer, "volts", volts);
      cJSON_AddNumberToObject(offer, "ma", status.offer_ma[i]);
      cJSON_AddItemToArray(offers, offer);
    }
  }

  char *json_str = cJSON_Print(json);
  httpd_resp_set_type(req, "application/json");
  httpd_resp_send(req, json_str, HTTPD_RESP_USE_STRLEN);
  free(json_str);
  cJSON_Delete(json);
  return ESP_OK;
}

static esp_err_t usb_pd_get_handler(httpd_req_t *req) {
  return send_usb_pd(req);
}

/* Asking the charger for another voltage takes it a second or two, and the
 * reply waits for it, so it reports the supply that resulted. {"volts": 12}
 * sets one by hand; {"auto": true} asks for the highest the charger offers,
 * now and on every boot; {"auto": false} keeps the one it is running at. */
static esp_err_t usb_pd_post_handler(httpd_req_t *req) {
  char *content = recv_body(req, 64);
  if (!content) {
    httpd_resp_send_500(req);
    return ESP_FAIL;
  }
  cJSON *json = cJSON_Parse(content);
  free(content);
  const cJSON *val = json ? cJSON_GetObjectItem(json, "volts") : NULL;
  const cJSON *automatic = json ? cJSON_GetObjectItem(json, "auto") : NULL;
  if (cJSON_IsBool(automatic)) {
    const bool on = cJSON_IsTrue(automatic);
    cJSON_Delete(json);
    husb238a_status_t status;
    if (!husb238a_present() || husb238a_get_status(&status) != ESP_OK) {
      httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST,
                          "This board has no USB-PD trigger");
      return ESP_FAIL;
    }
    if (on) {
      husb238a_request(status.max_volts);
    } else {
      settings_set_usb_pd_volts(status.supply_mv > 0 ? status.supply_mv / 1000
                                                     : status.requested_volts);
    }
    settings_set_usb_pd_auto(on);
    return send_usb_pd(req);
  }
  if (val == NULL || !cJSON_IsNumber(val)) {
    cJSON_Delete(json);
    httpd_resp_send_err(
        req, HTTPD_400_BAD_REQUEST,
        "Expected {\"volts\": 5, 9, 12, 15 or 20} or {\"auto\": bool}");
    return ESP_FAIL;
  }
  const int volts = val->valueint;
  cJSON_Delete(json);

  const esp_err_t err = husb238a_request(volts);
  if (err == ESP_ERR_INVALID_ARG || err == ESP_ERR_INVALID_STATE) {
    httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST,
                        err == ESP_ERR_INVALID_ARG
                            ? "Not a voltage this board can ask for"
                            : "This board has no USB-PD trigger");
    return ESP_FAIL;
  }
  /* Kept even if this charger cannot give it, for one that can. */
  settings_set_usb_pd_volts(volts);
  settings_set_usb_pd_auto(false);
  return send_usb_pd(req);
}
#endif /* CONFIG_HUSB238A */

static esp_err_t airplay_mode_get_handler(httpd_req_t *req) {
  cJSON *json = cJSON_CreateObject();
  cJSON_AddBoolToObject(json, "v1", settings_airplay_v1_configured());
  cJSON_AddNumberToObject(json, "port", airplay_rtsp_port());
  cJSON_AddBoolToObject(json, "restart_required",
                        settings_airplay_v1_configured() !=
                            settings_airplay_v1());
  cJSON_AddBoolToObject(json, "success", true);
  char *json_str = cJSON_Print(json);
  httpd_resp_set_type(req, "application/json");
  httpd_resp_send(req, json_str, HTTPD_RESP_USE_STRLEN);
  free(json_str);
  cJSON_Delete(json);
  return ESP_OK;
}

static esp_err_t airplay_mode_post_handler(httpd_req_t *req) {
  char *content = recv_body(req, 128);
  if (!content) {
    httpd_resp_send_500(req);
    return ESP_FAIL;
  }

  cJSON *json = cJSON_Parse(content);
  free(content);
  if (!json) {
    httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid JSON");
    return ESP_FAIL;
  }

  cJSON *response = cJSON_CreateObject();
  cJSON *val = cJSON_GetObjectItem(json, "v1");
  if (!val || !cJSON_IsBool(val)) {
    cJSON_AddBoolToObject(response, "success", false);
    cJSON_AddStringToObject(response, "error", "Expected {\"v1\": bool}");
  } else {
    const bool v1 = cJSON_IsTrue(val);
    esp_err_t err = settings_set_airplay_v1(v1);
    cJSON_AddBoolToObject(response, "success", err == ESP_OK);
    if (err != ESP_OK) {
      cJSON_AddStringToObject(response, "error", esp_err_to_name(err));
    } else {
      // The mDNS records and the RTSP listener are both built at startup.
      cJSON_AddBoolToObject(response, "restart_required",
                            v1 != settings_airplay_v1());
    }
  }

  char *json_str = cJSON_Print(response);
  httpd_resp_set_type(req, "application/json");
  httpd_resp_send(req, json_str, HTTPD_RESP_USE_STRLEN);
  free(json_str);
  cJSON_Delete(json);
  cJSON_Delete(response);
  return ESP_OK;
}

static esp_err_t ota_update_handler(httpd_req_t *req) {
  if (req->content_len == 0) {
    httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "No firmware uploaded");
    return ESP_FAIL;
  }

  // Stop AirPlay to free resources during OTA
  ESP_LOGI(TAG, "Stopping AirPlay for OTA update");
  rtsp_server_stop();

  esp_err_t err = ota_start_from_http(req);

  if (err != ESP_OK) {
    bool invalid_image = err == ESP_ERR_INVALID_ARG ||
                         err == ESP_ERR_INVALID_SIZE ||
                         err == ESP_ERR_INVALID_STATE;
    const char *message =
        err == ESP_ERR_INVALID_ARG
            ? "Firmware belongs to another product or has a legacy identity"
        : invalid_image ? "Invalid or truncated firmware image"
                        : esp_err_to_name(err);
    httpd_resp_send_err(req,
                        invalid_image ? HTTPD_400_BAD_REQUEST
                                      : HTTPD_500_INTERNAL_SERVER_ERROR,
                        message);
    // A rejected image must leave the device available for a corrected upload
    // and a new AirPlay connection, without rebooting the installed firmware.
    esp_err_t restart_err = rtsp_server_start();
    if (restart_err != ESP_OK) {
      ESP_LOGE(TAG, "Could not restore AirPlay after failed OTA: %s",
               esp_err_to_name(restart_err));
    }
    return ESP_FAIL;
  }

  // Send response before restarting
  httpd_resp_sendstr(req, "Firmware update complete, rebooting now!\n");
  vTaskDelay(pdMS_TO_TICKS(500));
  esp_restart();

  return ESP_OK;
}

static const char *reset_reason_str(esp_reset_reason_t r) {
  switch (r) {
  case ESP_RST_POWERON:
    return "poweron";
  case ESP_RST_EXT:
    return "external";
  case ESP_RST_SW:
    return "software";
  case ESP_RST_PANIC:
    return "panic";
  case ESP_RST_INT_WDT:
    return "int_wdt";
  case ESP_RST_TASK_WDT:
    return "task_wdt";
  case ESP_RST_WDT:
    return "other_wdt";
  case ESP_RST_DEEPSLEEP:
    return "deepsleep";
  case ESP_RST_BROWNOUT:
    return "brownout";
  case ESP_RST_SDIO:
    return "sdio";
  default:
    return "unknown";
  }
}

static esp_err_t system_info_handler(httpd_req_t *req) {
  cJSON *json = cJSON_CreateObject();
  cJSON *info = cJSON_CreateObject();

  char ip_str[16] = {0};
  char mac_str[18] = {0};
  char device_name[65] = {0};
  bool wifi_connected = wifi_is_connected();
  bool eth_connected = ethernet_is_connected();

  // Show IP and MAC for the active interface
  if (eth_connected) {
    ethernet_get_ip_str(ip_str, sizeof(ip_str));
    ethernet_get_mac_str(mac_str, sizeof(mac_str));
  } else if (wifi_connected) {
    wifi_get_ip_str(ip_str, sizeof(ip_str));
    wifi_get_mac_str(mac_str, sizeof(mac_str));
  } else {
    // SoftAP provisioning: STA has no address yet — show the AP gateway.
    if (wifi_get_ap_ip_str(ip_str, sizeof(ip_str)) != ESP_OK) {
      snprintf(ip_str, sizeof(ip_str), "192.168.4.1");
    }
    wifi_get_mac_str(mac_str, sizeof(mac_str));
  }
  settings_get_device_name(device_name, sizeof(device_name));

  if (hostname_api_add_status(info) != ESP_OK) {
    cJSON_Delete(info);
    cJSON_Delete(json);
    httpd_resp_send_500(req);
    return ESP_FAIL;
  }

  cJSON_AddStringToObject(info, "ip", ip_str);
  cJSON_AddStringToObject(info, "mac", mac_str);
  cJSON_AddStringToObject(info, "device_name", device_name);
  char airplay_name[51];
  if (airplay_identity_get_name(airplay_name, sizeof(airplay_name)) == ESP_OK)
    cJSON_AddStringToObject(info, "airplay_name", airplay_name);
  cJSON_AddStringToObject(info, "airplay_model", airplay_identity_get_model());
  cJSON_AddBoolToObject(info, "wifi_connected", wifi_connected);
  cJSON_AddBoolToObject(info, "eth_connected", eth_connected);
#ifdef CONFIG_ETH_W5500_ENABLED
  cJSON_AddBoolToObject(info, "eth_supported", true);
#else
  cJSON_AddBoolToObject(info, "eth_supported", false);
#endif
  cJSON_AddNumberToObject(info, "free_heap", esp_get_free_heap_size());
  /* free_heap counts PSRAM too, so it says nothing about the internal RAM
   * that tasks, DMA and the USB stack need. The minimum is the low-water mark
   * since boot, which is what shows whether a board has headroom. */
  cJSON_AddNumberToObject(info, "internal_free",
                          heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
  cJSON_AddNumberToObject(info, "internal_min_free",
                          heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL));
  cJSON_AddNumberToObject(
      info, "internal_largest",
      heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL));

  // WiFi link diagnostics (only meaningful when associated as STA)
  if (wifi_connected) {
    wifi_ap_record_t ap;
    if (esp_wifi_sta_get_ap_info(&ap) == ESP_OK) {
      char ssid_buf[33];
      size_t slen = strnlen((const char *)ap.ssid, sizeof(ap.ssid));
      if (slen > sizeof(ssid_buf) - 1) {
        slen = sizeof(ssid_buf) - 1;
      }
      memcpy(ssid_buf, ap.ssid, slen);
      ssid_buf[slen] = '\0';
      char bssid_buf[18];
      snprintf(bssid_buf, sizeof(bssid_buf), "%02x:%02x:%02x:%02x:%02x:%02x",
               ap.bssid[0], ap.bssid[1], ap.bssid[2], ap.bssid[3], ap.bssid[4],
               ap.bssid[5]);
      const char *phy = "?";
      if (ap.phy_11n) {
        phy = "11n";
      } else if (ap.phy_11g) {
        phy = "11g";
      } else if (ap.phy_11b) {
        phy = "11b";
      } else if (ap.phy_lr) {
        phy = "LR";
      }
      cJSON_AddStringToObject(info, "wifi_ssid", ssid_buf);
      cJSON_AddStringToObject(info, "wifi_bssid", bssid_buf);
      cJSON_AddNumberToObject(info, "wifi_rssi", ap.rssi);
      cJSON_AddNumberToObject(info, "wifi_channel", ap.primary);
      cJSON_AddStringToObject(info, "wifi_phy", phy);
    }
  }
  product_metadata(info);
#ifdef CONFIG_PRODUCT_ANYPLAY_CUBE
  cJSON *name_status = name_follow_api_status();
  cJSON_AddItemToObject(info, "name_follow",
                        name_status ? name_status : cJSON_CreateNull());
#endif
  cJSON_AddStringToObject(info, "reset_reason",
                          reset_reason_str(esp_reset_reason()));
  const int64_t uptime_s = esp_timer_get_time() / 1000000;
  cJSON_AddNumberToObject(info, "uptime_s", (double)uptime_s);
#if defined(HAS_BQ_API) || defined(CONFIG_PRODUCT_ANYPLAY_CUBE)
  cJSON_AddBoolToObject(info, "eq_supported", true);
#else
  cJSON_AddBoolToObject(info, "eq_supported", false);
#endif
#ifdef DAC_HAS_SUB_OFFSET
  cJSON_AddBoolToObject(info, "sub_supported", dac_has_sub());
#else
  cJSON_AddBoolToObject(info, "sub_supported", false);
#endif
#ifdef CONFIG_DAC_TAS58XX
  cJSON_AddBoolToObject(info, "dual_supported", true);
  /* As a USB-PD trigger agreed it or a TAS5825M measures it; 0 if unknown. */
  cJSON_AddNumberToObject(info, "supply_mv", dac_tas58xx_get_supply_mv());
#else
  cJSON_AddBoolToObject(info, "dual_supported", false);
#endif
#ifdef CONFIG_HUSB238A
  cJSON_AddBoolToObject(info, "usb_pd_supported", husb238a_present());
#else
  cJSON_AddBoolToObject(info, "usb_pd_supported", false);
#endif
#ifdef CONFIG_DAC_TAS57XX
  cJSON_AddBoolToObject(info, "hf1_supported", dac_tas57xx_hf1_available());
  cJSON_AddBoolToObject(info, "hf3_supported", dac_tas57xx_hf3_available());
#else
  cJSON_AddBoolToObject(info, "hf1_supported", false);
  cJSON_AddBoolToObject(info, "hf3_supported", false);
#endif
#ifdef CONFIG_SENDSPIN_ENABLE
  cJSON_AddBoolToObject(info, "sendspin_supported", true);
  cJSON_AddBoolToObject(info, "sendspin_enabled",
                        settings_sendspin_enabled_configured());
  cJSON_AddBoolToObject(info, "sendspin_active", settings_sendspin_enabled());
  /* The two secrets a server needs to adopt this device: the PIN an operator
   * types into a pairing prompt, and the token a server enrols itself with.
   * Anyone who can read either can pair, so they ride on the same
   * authentication as the rest of this API.  Both read empty while Sendspin
   * is switched off, because no identity has been derived. */
  cJSON_AddStringToObject(info, "sendspin_pairing_token",
                          sendspin_pairing_token());
  cJSON_AddStringToObject(info, "sendspin_pairing_pin", sendspin_pairing_pin());
  cJSON_AddNumberToObject(info, "sendspin_paired", sendspin_paired_count());
#else
  cJSON_AddBoolToObject(info, "sendspin_supported", false);
#endif

  cJSON_AddItemToObject(json, "info", info);
  cJSON_AddBoolToObject(json, "success", true);

  char *json_str = cJSON_Print(json);
  httpd_resp_set_type(req, "application/json");
  httpd_resp_send(req, json_str, HTTPD_RESP_USE_STRLEN);
  free(json_str);
  cJSON_Delete(json);

  return ESP_OK;
}

// The name the services were started with; a saved name differs until the
// next boot.
static char s_boot_name[65];

static const char *source_name(playback_source_t source) {
  switch (source) {
  case PLAYBACK_SOURCE_AIRPLAY:
    return "airplay";
  case PLAYBACK_SOURCE_BLUETOOTH:
    return "bluetooth";
  case PLAYBACK_SOURCE_USB:
    return "usb";
  case PLAYBACK_SOURCE_SENDSPIN:
    return "sendspin";
  default:
    return "";
  }
}

/* Everything the status strip at the top of each page shows, in one request,
 * so a page polls one endpoint: the link, what is playing, the volume, and
 * the saved settings that wait for a restart. */
static esp_err_t status_handler(httpd_req_t *req) {
  cJSON *json = cJSON_CreateObject();

  char name[65] = {0};
  settings_get_device_name(name, sizeof(name));
  cJSON_AddStringToObject(json, "name", name);

  char ip_str[16] = {0};
  const char *link = "none";
  if (ethernet_is_connected()) {
    link = "ethernet";
    ethernet_get_ip_str(ip_str, sizeof(ip_str));
  } else if (wifi_is_connected()) {
    link = "wifi";
    wifi_get_ip_str(ip_str, sizeof(ip_str));
    wifi_ap_record_t ap;
    if (esp_wifi_sta_get_ap_info(&ap) == ESP_OK) {
      cJSON_AddNumberToObject(json, "rssi", ap.rssi);
    }
  }
  cJSON_AddStringToObject(json, "link", link);
  cJSON_AddStringToObject(json, "ip", ip_str);

  const playback_source_t source = playback_events_active_source();
  cJSON_AddStringToObject(json, "source", source_name(source));
  cJSON_AddStringToObject(json, "state",
                          source == PLAYBACK_SOURCE_NONE  ? "idle"
                          : playback_events_any_playing() ? "playing"
                                                          : "connected");
  playback_metadata_t meta;
  if (playback_events_get_metadata(&meta)) {
    cJSON_AddStringToObject(json, "title", meta.title);
    cJSON_AddStringToObject(json, "artist", meta.artist);
    cJSON_AddStringToObject(json, "album", meta.album);
  }

  float db = -15.0f;
  settings_get_volume(&db);
  cJSON_AddNumberToObject(json, "volume_db", db);
  cJSON_AddNumberToObject(json, "volume_min", VOLUME_UI_MIN_DB);
  cJSON_AddNumberToObject(json, "volume_max", VOLUME_UI_MAX_DB);
  cJSON_AddBoolToObject(json, "muted", playback_control_is_muted());

  cJSON *restart = cJSON_AddArrayToObject(json, "restart");
#if !defined(CONFIG_PRODUCT_ANYPLAY_CUBE) && !defined(CONFIG_PRODUCT_DSPBOX_PRO)
  if (s_boot_name[0] && strcmp(name, s_boot_name) != 0) {
    cJSON_AddItemToArray(restart, cJSON_CreateString("Device name"));
  }
#endif
  if (settings_airplay_v1_configured() != settings_airplay_v1()) {
    cJSON_AddItemToArray(restart, cJSON_CreateString("AirPlay mode"));
  }
#ifdef CONFIG_SENDSPIN_ENABLE
  if (settings_sendspin_enabled_configured() != settings_sendspin_enabled()) {
    cJSON_AddItemToArray(restart, cJSON_CreateString("Sendspin"));
  }
#endif
#ifdef CONFIG_DAC_TAS58XX
  if (dac_tas58xx_get_first_pbtl() != dac_tas58xx_get_active_first_pbtl()) {
    cJSON_AddItemToArray(restart, cJSON_CreateString("Amplifier wiring"));
  }
  if (dac_tas58xx_get_device_count() > 1 &&
      dac_tas58xx_get_second_pbtl() != dac_tas58xx_get_active_second_pbtl()) {
    cJSON_AddItemToArray(restart,
                         cJSON_CreateString("Second amplifier wiring"));
  }
#endif
  cJSON_AddBoolToObject(json, "success", true);

  char *json_str = cJSON_PrintUnformatted(json);
  httpd_resp_set_type(req, "application/json");
  httpd_resp_set_hdr(req, "Cache-Control", "no-store");
  httpd_resp_send(req, json_str, HTTPD_RESP_USE_STRLEN);
  free(json_str);
  cJSON_Delete(json);
  return ESP_OK;
}

static esp_err_t system_restart_handler(httpd_req_t *req) {
  cJSON *json = cJSON_CreateObject();
  cJSON_AddBoolToObject(json, "success", true);

  char *json_str = cJSON_Print(json);
  httpd_resp_set_type(req, "application/json");
  httpd_resp_set_hdr(req, "Connection", "close");
  httpd_resp_send(req, json_str, HTTPD_RESP_USE_STRLEN);
  free(json_str);
  cJSON_Delete(json);

  ESP_LOGI(TAG, "Restart requested via web interface");
  vTaskDelay(pdMS_TO_TICKS(500));
  esp_restart();

  return ESP_OK;
}

#ifdef CONFIG_SENDSPIN_ENABLE
static esp_err_t sendspin_mode_get_handler(httpd_req_t *req) {
  cJSON *json = cJSON_CreateObject();
  cJSON_AddBoolToObject(json, "enabled",
                        settings_sendspin_enabled_configured());
  cJSON_AddBoolToObject(json, "restart_required",
                        settings_sendspin_enabled_configured() !=
                            settings_sendspin_enabled());
  cJSON_AddBoolToObject(json, "success", true);
  char *json_str = cJSON_Print(json);
  httpd_resp_set_type(req, "application/json");
  httpd_resp_send(req, json_str, HTTPD_RESP_USE_STRLEN);
  free(json_str);
  cJSON_Delete(json);
  return ESP_OK;
}

static esp_err_t sendspin_mode_post_handler(httpd_req_t *req) {
  char *content = recv_body(req, 128);
  if (!content) {
    httpd_resp_send_500(req);
    return ESP_FAIL;
  }

  cJSON *json = cJSON_Parse(content);
  free(content);
  if (!json) {
    httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid JSON");
    return ESP_FAIL;
  }

  cJSON *response = cJSON_CreateObject();
  cJSON *val = cJSON_GetObjectItem(json, "enabled");
  if (!val || !cJSON_IsBool(val)) {
    cJSON_AddBoolToObject(response, "success", false);
    cJSON_AddStringToObject(response, "error", "Expected {\"enabled\": bool}");
  } else {
    const bool enabled = cJSON_IsTrue(val);
    esp_err_t err = settings_set_sendspin_enabled(enabled);
    cJSON_AddBoolToObject(response, "success", err == ESP_OK);
    if (err != ESP_OK) {
      cJSON_AddStringToObject(response, "error", esp_err_to_name(err));
    } else {
      cJSON_AddBoolToObject(response, "restart_required",
                            enabled != settings_sendspin_enabled());
    }
  }

  char *json_str = cJSON_Print(response);
  httpd_resp_set_type(req, "application/json");
  httpd_resp_send(req, json_str, HTTPD_RESP_USE_STRLEN);
  free(json_str);
  cJSON_Delete(json);
  cJSON_Delete(response);
  return ESP_OK;
}

static esp_err_t sendspin_unpair_handler(httpd_req_t *req) {
  bool force = false;
  char qbuf[64];
  if (httpd_req_get_url_query_str(req, qbuf, sizeof(qbuf)) == ESP_OK) {
    char val[8];
    if (httpd_query_key_value(qbuf, "force", val, sizeof(val)) == ESP_OK) {
      force = strcmp(val, "1") == 0 || strcmp(val, "true") == 0;
    }
  }

  /* Forgetting only this side leaves the server offering a PSK the board can
   * no longer resolve, and that handshake fails silently at both ends.  While
   * a server is connected it can be unpaired from its own UI, which prunes
   * both records, so send the operator there rather than into the deadlock. */
  if (!force && sendspin_paired_count() > 0 && sendspin_server_connected()) {
    httpd_resp_set_status(req, "409 Conflict");
    httpd_resp_set_type(req, "application/json");
    httpd_resp_sendstr(
        req,
        "{\"success\":false,\"error\":\"a server is connected; unpair from the "
        "server so both sides forget, or repeat with ?force=1\"}");
    return ESP_OK;
  }

  const esp_err_t err = sendspin_forget_pairings();
  if (err == ESP_ERR_INVALID_STATE) {
    httpd_resp_set_status(req, "409 Conflict");
    httpd_resp_set_type(req, "application/json");
    httpd_resp_sendstr(
        req, "{\"success\":false,\"error\":\"Sendspin is not running\"}");
    return ESP_OK;
  }
  if (err != ESP_OK) {
    httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR,
                        esp_err_to_name(err));
    return ESP_FAIL;
  }

  cJSON *json = cJSON_CreateObject();
  cJSON_AddBoolToObject(json, "success", true);
  cJSON_AddNumberToObject(json, "sendspin_paired", sendspin_paired_count());

  char *json_str = cJSON_Print(json);
  httpd_resp_set_type(req, "application/json");
  httpd_resp_send(req, json_str, HTTPD_RESP_USE_STRLEN);
  free(json_str);
  cJSON_Delete(json);

  ESP_LOGI(TAG, "Sendspin pairings cleared via web interface");
  return ESP_OK;
}

static esp_err_t sendspin_reset_identity_handler(httpd_req_t *req) {
  const esp_err_t err = sendspin_reset_identity();
  if (err == ESP_ERR_INVALID_STATE) {
    httpd_resp_set_status(req, "409 Conflict");
    httpd_resp_set_type(req, "application/json");
    httpd_resp_sendstr(
        req, "{\"success\":false,\"error\":\"Sendspin is not running\"}");
    return ESP_OK;
  }
  if (err != ESP_OK) {
    httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR,
                        esp_err_to_name(err));
    return ESP_FAIL;
  }

  cJSON *json = cJSON_CreateObject();
  cJSON_AddBoolToObject(json, "success", true);
  cJSON_AddStringToObject(json, "sendspin_pairing_token",
                          sendspin_pairing_token());
  cJSON_AddNumberToObject(json, "sendspin_paired", sendspin_paired_count());

  char *json_str = cJSON_Print(json);
  httpd_resp_set_type(req, "application/json");
  httpd_resp_send(req, json_str, HTTPD_RESP_USE_STRLEN);
  free(json_str);
  cJSON_Delete(json);

  ESP_LOGI(TAG, "Sendspin identity reset via web interface");
  return ESP_OK;
}
#endif

/* ================================================================== */
/*  SPIFFS File Management API                                         */
/* ================================================================== */

// Allowed path prefixes for file upload (prevent writes outside SPIFFS)
static const char *ALLOWED_PREFIXES[] = {"/spiffs/"};

static bool is_path_allowed(const char *path) {
  for (int i = 0; i < sizeof(ALLOWED_PREFIXES) / sizeof(ALLOWED_PREFIXES[0]);
       i++) {
    if (strncmp(path, ALLOWED_PREFIXES[i], strlen(ALLOWED_PREFIXES[i])) == 0) {
      // Reject path traversal
      if (strstr(path, "..") != NULL) {
        return false;
      }
      return true;
    }
  }
  return false;
}

static esp_err_t fs_upload_handler(httpd_req_t *req) {
  // Get target path from query string
  char query[128] = {0};
  char path[64] = {0};

  if (httpd_req_get_url_query_str(req, query, sizeof(query)) != ESP_OK ||
      httpd_query_key_value(query, "path", path, sizeof(path)) != ESP_OK) {
    httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST,
                        "Missing 'path' query parameter");
    return ESP_FAIL;
  }

  if (!is_path_allowed(path)) {
    httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Path not allowed");
    return ESP_FAIL;
  }

  /* The body is streamed to the file a chunk at a time and never held whole,
   * so this is only here to keep a runaway request from filling the 1.9MB
   * SPIFFS. It has to clear the largest asset we upload, which is the display
   * background at ~110KB. */
  if (req->content_len == 0 || req->content_len > (size_t)(256 * 1024)) {
    httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST,
                        "Body required (max 256KB)");
    return ESP_FAIL;
  }

  FILE *f = fopen(path, "wb");
  if (!f) {
    ESP_LOGE(TAG, "Failed to create %s", path);
    httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR,
                        "Failed to create file");
    return ESP_FAIL;
  }

  char buf[SPIFFS_CHUNK_SIZE];
  size_t remaining = req->content_len;
  while (remaining > 0) {
    size_t to_read = remaining < sizeof(buf) ? remaining : sizeof(buf);
    int received = httpd_req_recv(req, buf, to_read);
    if (received <= 0) {
      fclose(f);
      remove(path);
      httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR,
                          "Receive failed");
      return ESP_FAIL;
    }
    fwrite(buf, 1, (size_t)received, f);
    remaining -= (size_t)received;
  }
  fclose(f);

  ESP_LOGI(TAG, "Uploaded %u bytes to %s", (unsigned)req->content_len, path);

  cJSON *json = cJSON_CreateObject();
  cJSON_AddBoolToObject(json, "success", true);
  cJSON_AddNumberToObject(json, "size", (double)req->content_len);
  cJSON_AddStringToObject(json, "path", path);
  char *json_str = cJSON_Print(json);
  httpd_resp_set_type(req, "application/json");
  httpd_resp_send(req, json_str, HTTPD_RESP_USE_STRLEN);
  free(json_str);
  cJSON_Delete(json);
  return ESP_OK;
}

static esp_err_t fs_delete_handler(httpd_req_t *req) {
  char query[128] = {0};
  char path[64] = {0};

  if (httpd_req_get_url_query_str(req, query, sizeof(query)) != ESP_OK ||
      httpd_query_key_value(query, "path", path, sizeof(path)) != ESP_OK) {
    httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST,
                        "Missing 'path' query parameter");
    return ESP_FAIL;
  }

  if (!is_path_allowed(path)) {
    httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Path not allowed");
    return ESP_FAIL;
  }

  cJSON *json = cJSON_CreateObject();
  if (remove(path) == 0) {
    ESP_LOGI(TAG, "Deleted %s", path);
    cJSON_AddBoolToObject(json, "success", true);
  } else {
    cJSON_AddBoolToObject(json, "success", false);
    cJSON_AddStringToObject(json, "error", "File not found");
  }
  char *json_str = cJSON_Print(json);
  httpd_resp_set_type(req, "application/json");
  httpd_resp_send(req, json_str, HTTPD_RESP_USE_STRLEN);
  free(json_str);
  cJSON_Delete(json);
  return ESP_OK;
}

/* Pulling a file back off the device is the only way to take an exact copy of
 * a tuned hybrid flow, whose committed coefficients live nowhere else. */
static esp_err_t fs_download_handler(httpd_req_t *req) {
  char query[128] = {0};
  char path[64] = {0};

  if (httpd_req_get_url_query_str(req, query, sizeof(query)) != ESP_OK ||
      httpd_query_key_value(query, "path", path, sizeof(path)) != ESP_OK) {
    httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST,
                        "Missing 'path' query parameter");
    return ESP_FAIL;
  }

  if (!is_path_allowed(path)) {
    httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Path not allowed");
    return ESP_FAIL;
  }

  FILE *f = fopen(path, "rb");
  if (!f) {
    httpd_resp_send_err(req, HTTPD_404_NOT_FOUND, "File not found");
    return ESP_FAIL;
  }

  httpd_resp_set_type(req, "application/octet-stream");
  char buf[SPIFFS_CHUNK_SIZE];
  size_t n;
  do {
    n = fread(buf, 1, sizeof(buf), f);
    if (n > 0 && httpd_resp_send_chunk(req, buf, (ssize_t)n) != ESP_OK) {
      fclose(f);
      return ESP_FAIL;
    }
  } while (n == sizeof(buf));
  fclose(f);
  httpd_resp_send_chunk(req, NULL, 0);
  return ESP_OK;
}

static esp_err_t fs_list_handler(httpd_req_t *req) {
  char query[128] = {0};
  char dir_path[64] = "/spiffs";

  if (httpd_req_get_url_query_str(req, query, sizeof(query)) == ESP_OK) {
    httpd_query_key_value(query, "dir", dir_path, sizeof(dir_path));
  }

  if (!is_path_allowed(dir_path) && strcmp(dir_path, "/spiffs") != 0) {
    httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Path not allowed");
    return ESP_FAIL;
  }

  DIR *d = opendir(dir_path);
  cJSON *json = cJSON_CreateObject();
  cJSON *files = cJSON_CreateArray();

  if (d) {
    struct dirent *entry;
    while ((entry = readdir(d)) != NULL) {
      cJSON *item = cJSON_CreateObject();
      cJSON_AddStringToObject(item, "name", entry->d_name);

      char full_path[320];
      snprintf(full_path, sizeof(full_path), "%s/%s", dir_path, entry->d_name);
      struct stat st;
      if (stat(full_path, &st) == 0) {
        cJSON_AddNumberToObject(item, "size", (double)st.st_size);
      }
      cJSON_AddItemToArray(files, item);
    }
    closedir(d);
    cJSON_AddBoolToObject(json, "success", true);
  } else {
    cJSON_AddBoolToObject(json, "success", false);
    cJSON_AddStringToObject(json, "error", "Cannot open directory");
  }

  cJSON_AddItemToObject(json, "files", files);
  char *json_str = cJSON_Print(json);
  httpd_resp_set_type(req, "application/json");
  httpd_resp_send(req, json_str, HTTPD_RESP_USE_STRLEN);
  free(json_str);
  cJSON_Delete(json);
  return ESP_OK;
}

/* ================================================================== */
/*  HybridFlow 1 tuning  (only when TAS57xx DAC is configured)         */
/* ================================================================== */

#ifdef CONFIG_DAC_TAS57XX

/* A float widened to double carries its representation error into the JSON
 * (0.707f becomes 0.707000017166), which then shows up in the UI's inputs. */
static double hf1_round(float v, double scale) {
  return round((double)v * scale) / scale;
}

static void hf1_add_float(cJSON *o, const char *name, float v) {
  cJSON_AddNumberToObject(o, name, hf1_round(v, 1e4));
}

static cJSON *hf1_bq_to_json(const tas57xx_bq_t *bq) {
  cJSON *o = cJSON_CreateObject();
  cJSON_AddNumberToObject(o, "type", (double)bq->type);
  cJSON_AddNumberToObject(o, "sub", (double)bq->subtype);
  hf1_add_float(o, "freq", bq->freq_hz);
  hf1_add_float(o, "q", bq->q);
  hf1_add_float(o, "gain", bq->gain_db);
  cJSON *c = cJSON_AddArrayToObject(o, "coeff");
  for (int i = 0; i < TAS57XX_BQ_WORDS; i++) {
    // 8 places keeps the DSP's 1.23 resolution, which 4 would quantise away.
    cJSON_AddItemToArray(c, cJSON_CreateNumber(hf1_round(bq->coeff[i], 1e8)));
  }
  return o;
}

static void hf1_bq_from_json(const cJSON *o, tas57xx_bq_t *bq) {
  if (!cJSON_IsObject(o)) {
    return;
  }
  const cJSON *v = cJSON_GetObjectItem(o, "type");
  if (json_int_in_range(v, 0, TAS57XX_BQ_TYPE_MAX - 1)) {
    bq->type = (tas57xx_bq_type_t)v->valueint;
  }
  v = cJSON_GetObjectItem(o, "sub");
  if (json_int_in_range(v, 0, TAS57XX_BQ_SUB_MAX - 1)) {
    bq->subtype = (tas57xx_bq_subtype_t)v->valueint;
  }
  v = cJSON_GetObjectItem(o, "freq");
  if (cJSON_IsNumber(v)) {
    bq->freq_hz = (float)v->valuedouble;
  }
  v = cJSON_GetObjectItem(o, "q");
  if (cJSON_IsNumber(v)) {
    bq->q = (float)v->valuedouble;
  }
  v = cJSON_GetObjectItem(o, "gain");
  if (cJSON_IsNumber(v)) {
    bq->gain_db = (float)v->valuedouble;
  }
  v = cJSON_GetObjectItem(o, "coeff");
  if (cJSON_IsArray(v) && cJSON_GetArraySize(v) == TAS57XX_BQ_WORDS) {
    for (int i = 0; i < TAS57XX_BQ_WORDS; i++) {
      const cJSON *n = cJSON_GetArrayItem(v, i);
      if (cJSON_IsNumber(n)) {
        bq->coeff[i] = (float)n->valuedouble;
      }
    }
  }
}

static void hf1_num_from_json(const cJSON *parent, const char *key,
                              float *dst) {
  const cJSON *v = cJSON_GetObjectItem(parent, key);
  if (cJSON_IsNumber(v)) {
    *dst = (float)v->valuedouble;
  }
}

static cJSON *hf1_config_to_json(const tas57xx_hf1_config_t *cfg) {
  cJSON *root = cJSON_CreateObject();
  cJSON_AddBoolToObject(root, "available", dac_tas57xx_hf1_available());
  cJSON_AddNumberToObject(root, "sample_rate", (double)cfg->sample_rate_hz);

  cJSON *eq = cJSON_AddArrayToObject(root, "eq");
  for (int i = 0; i < TAS57XX_HF1_EQ_BANDS; i++) {
    cJSON_AddItemToArray(eq, hf1_bq_to_json(&cfg->eq[i]));
  }

  cJSON *pbe = cJSON_AddObjectToObject(root, "pbe");
  hf1_add_float(pbe, "hpf", cfg->pbe.hpf_hz);
  cJSON_AddNumberToObject(pbe, "harmonic", cfg->pbe.harmonic);
  cJSON_AddNumberToObject(pbe, "effect", cfg->pbe.effect);
  cJSON_AddBoolToObject(pbe, "enabled", cfg->pbe_enabled);

  cJSON *dbe = cJSON_AddObjectToObject(root, "dbe");
  cJSON *hi = cJSON_AddArrayToObject(dbe, "high");
  cJSON *lo = cJSON_AddArrayToObject(dbe, "low");
  for (int i = 0; i < TAS57XX_HF1_DBE_EQ_BANDS; i++) {
    cJSON_AddItemToArray(hi, hf1_bq_to_json(&cfg->dbe_high[i]));
    cJSON_AddItemToArray(lo, hf1_bq_to_json(&cfg->dbe_low[i]));
  }
  hf1_add_float(dbe, "lower_db", cfg->dbe_lower_db);
  hf1_add_float(dbe, "upper_db", cfg->dbe_upper_db);
  hf1_add_float(dbe, "sense_lo", cfg->sense_lower_hz);
  hf1_add_float(dbe, "sense_hi", cfg->sense_upper_hz);
  hf1_add_float(dbe, "window_ms", cfg->sense_window_ms);

  cJSON *drc = cJSON_AddObjectToObject(root, "drc");
  cJSON *cross = cJSON_AddArrayToObject(drc, "cross");
  for (int i = 0; i < TAS57XX_HF1_DRC_CROSS_SECTIONS; i++) {
    cJSON_AddItemToArray(cross, hf1_bq_to_json(&cfg->drc_cross[i]));
  }
  cJSON *mix = cJSON_AddArrayToObject(drc, "mix");
  for (int i = 0; i < TAS57XX_HF1_DRC_BANDS; i++) {
    cJSON_AddItemToArray(mix,
                         cJSON_CreateNumber(hf1_round(cfg->drc_mix[i], 1e4)));
  }
  cJSON *timing = cJSON_AddArrayToObject(drc, "timing");
  for (int i = 0; i < TAS57XX_HF1_DRC_BANDS; i++) {
    cJSON *t = cJSON_CreateObject();
    hf1_add_float(t, "energy", cfg->drc_timing[i].energy_ms);
    hf1_add_float(t, "attack", cfg->drc_timing[i].attack_ms);
    hf1_add_float(t, "decay", cfg->drc_timing[i].decay_ms);
    cJSON_AddItemToArray(timing, t);
  }
  cJSON *regions = cJSON_AddArrayToObject(drc, "regions");
  for (int i = 0; i < TAS57XX_HF1_DRC_REGIONS; i++) {
    cJSON *r = cJSON_CreateObject();
    cJSON_AddNumberToObject(r, "mode", cfg->drc_region[i].mode);
    hf1_add_float(r, "ratio", cfg->drc_region[i].ratio);
    cJSON_AddItemToArray(regions, r);
  }
  hf1_add_float(drc, "thresh1", cfg->drc_thresh1_db);
  hf1_add_float(drc, "thresh2", cfg->drc_thresh2_db);

  hf1_add_float(root, "smooth_clip", cfg->smooth_clip_db);
  hf1_add_float(root, "fine_volume", cfg->fine_volume_db);
  return root;
}

/* Overlays whatever the body supplies onto the current tuning, so a client can
 * send one section without having to echo the rest back correctly. */
static void hf1_config_from_json(const cJSON *root, tas57xx_hf1_config_t *cfg) {
  const cJSON *v = cJSON_GetObjectItem(root, "sample_rate");
  if (json_int_in_range(v, 8000, 192000)) {
    cfg->sample_rate_hz = (uint32_t)v->valueint;
  }

  const cJSON *eq = cJSON_GetObjectItem(root, "eq");
  if (cJSON_IsArray(eq)) {
    int n = cJSON_GetArraySize(eq);
    for (int i = 0; i < n && i < TAS57XX_HF1_EQ_BANDS; i++) {
      hf1_bq_from_json(cJSON_GetArrayItem(eq, i), &cfg->eq[i]);
    }
  }

  const cJSON *pbe = cJSON_GetObjectItem(root, "pbe");
  if (cJSON_IsObject(pbe)) {
    hf1_num_from_json(pbe, "hpf", &cfg->pbe.hpf_hz);
    v = cJSON_GetObjectItem(pbe, "harmonic");
    if (json_int_in_range(v, 0, TAS57XX_HF1_PBE_HARMONIC_MAX)) {
      cfg->pbe.harmonic = v->valueint;
    }
    v = cJSON_GetObjectItem(pbe, "effect");
    if (json_int_in_range(v, TAS57XX_HF1_PBE_EFFECT_MIN,
                          TAS57XX_HF1_PBE_EFFECT_MAX)) {
      cfg->pbe.effect = v->valueint;
    }
    v = cJSON_GetObjectItem(pbe, "enabled");
    if (cJSON_IsBool(v)) {
      cfg->pbe_enabled = cJSON_IsTrue(v);
    }
  }

  const cJSON *dbe = cJSON_GetObjectItem(root, "dbe");
  if (cJSON_IsObject(dbe)) {
    const cJSON *hi = cJSON_GetObjectItem(dbe, "high");
    const cJSON *lo = cJSON_GetObjectItem(dbe, "low");
    for (int i = 0; i < TAS57XX_HF1_DBE_EQ_BANDS; i++) {
      if (cJSON_IsArray(hi)) {
        hf1_bq_from_json(cJSON_GetArrayItem(hi, i), &cfg->dbe_high[i]);
      }
      if (cJSON_IsArray(lo)) {
        hf1_bq_from_json(cJSON_GetArrayItem(lo, i), &cfg->dbe_low[i]);
      }
    }
    hf1_num_from_json(dbe, "lower_db", &cfg->dbe_lower_db);
    hf1_num_from_json(dbe, "upper_db", &cfg->dbe_upper_db);
    hf1_num_from_json(dbe, "sense_lo", &cfg->sense_lower_hz);
    hf1_num_from_json(dbe, "sense_hi", &cfg->sense_upper_hz);
    hf1_num_from_json(dbe, "window_ms", &cfg->sense_window_ms);
  }

  const cJSON *drc = cJSON_GetObjectItem(root, "drc");
  if (cJSON_IsObject(drc)) {
    const cJSON *cross = cJSON_GetObjectItem(drc, "cross");
    if (cJSON_IsArray(cross) &&
        cJSON_GetArraySize(cross) == TAS57XX_HF1_DRC_CROSS_SECTIONS) {
      for (int i = 0; i < TAS57XX_HF1_DRC_CROSS_SECTIONS; i++) {
        hf1_bq_from_json(cJSON_GetArrayItem(cross, i), &cfg->drc_cross[i]);
      }
    }
    const cJSON *mix = cJSON_GetObjectItem(drc, "mix");
    if (cJSON_IsArray(mix) &&
        cJSON_GetArraySize(mix) == TAS57XX_HF1_DRC_BANDS) {
      for (int i = 0; i < TAS57XX_HF1_DRC_BANDS; i++) {
        const cJSON *v = cJSON_GetArrayItem(mix, i);
        if (cJSON_IsNumber(v)) {
          cfg->drc_mix[i] = (float)v->valuedouble;
        }
      }
    }
    const cJSON *timing = cJSON_GetObjectItem(drc, "timing");
    for (int i = 0; cJSON_IsArray(timing) && i < TAS57XX_HF1_DRC_BANDS; i++) {
      const cJSON *t = cJSON_GetArrayItem(timing, i);
      if (cJSON_IsObject(t)) {
        hf1_num_from_json(t, "energy", &cfg->drc_timing[i].energy_ms);
        hf1_num_from_json(t, "attack", &cfg->drc_timing[i].attack_ms);
        hf1_num_from_json(t, "decay", &cfg->drc_timing[i].decay_ms);
      }
    }
    const cJSON *regions = cJSON_GetObjectItem(drc, "regions");
    for (int i = 0; cJSON_IsArray(regions) && i < TAS57XX_HF1_DRC_REGIONS;
         i++) {
      const cJSON *r = cJSON_GetArrayItem(regions, i);
      if (cJSON_IsObject(r)) {
        v = cJSON_GetObjectItem(r, "mode");
        if (json_int_in_range(v, 0, TAS57XX_HF1_DRC_EXPAND)) {
          cfg->drc_region[i].mode = v->valueint;
        }
        hf1_num_from_json(r, "ratio", &cfg->drc_region[i].ratio);
      }
    }
    hf1_num_from_json(drc, "thresh1", &cfg->drc_thresh1_db);
    hf1_num_from_json(drc, "thresh2", &cfg->drc_thresh2_db);
  }

  hf1_num_from_json(root, "smooth_clip", &cfg->smooth_clip_db);
  hf1_num_from_json(root, "fine_volume", &cfg->fine_volume_db);
}

static esp_err_t hf1_send_result(httpd_req_t *req, esp_err_t err) {
  cJSON *resp = cJSON_CreateObject();
  cJSON_AddBoolToObject(resp, "success", err == ESP_OK);
  if (err != ESP_OK) {
    cJSON_AddStringToObject(resp, "error", esp_err_to_name(err));
  }
  char *s = cJSON_PrintUnformatted(resp);
  httpd_resp_set_type(req, "application/json");
  httpd_resp_send(req, s, HTTPD_RESP_USE_STRLEN);
  free(s);
  cJSON_Delete(resp);
  return ESP_OK;
}

/* One page for every flow: it asks which one is loaded and shows that, and
 * offers to swap between the bases that are present. A board only ever runs
 * one at a time, so there is no reason to ship the machinery twice. */
static esp_err_t hf_page_handler(httpd_req_t *req) {
  return serve_spiffs_file(req, "/spiffs/www/hf.html", "text/html");
}

static esp_err_t hf1_get_handler(httpd_req_t *req) {
  tas57xx_hf1_config_t cfg;
  if (dac_tas57xx_hf1_get(&cfg) != ESP_OK) {
    return hf1_send_result(req, ESP_ERR_INVALID_STATE);
  }
  cJSON *root = hf1_config_to_json(&cfg);
  char *s = cJSON_PrintUnformatted(root);
  httpd_resp_set_type(req, "application/json");
  httpd_resp_send(req, s, HTTPD_RESP_USE_STRLEN);
  free(s);
  cJSON_Delete(root);
  return ESP_OK;
}

static esp_err_t hf1_post_handler(httpd_req_t *req) {
  char *content = recv_body(req, 12288);
  if (!content) {
    httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Body required (max 8KB)");
    return ESP_FAIL;
  }
  cJSON *root = cJSON_Parse(content);
  free(content);
  if (!root) {
    httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid JSON");
    return ESP_FAIL;
  }

  tas57xx_hf1_config_t cfg;
  esp_err_t err = dac_tas57xx_hf1_get(&cfg);
  if (err == ESP_OK) {
    hf1_config_from_json(root, &cfg);
    err = dac_tas57xx_hf1_set(&cfg);
  }
  cJSON_Delete(root);
  return hf1_send_result(req, err);
}

static esp_err_t hf1_commit_handler(httpd_req_t *req) {
  return hf1_send_result(req, dac_tas57xx_hf1_commit());
}

static esp_err_t hf1_revert_handler(httpd_req_t *req) {
  return hf1_send_result(req, dac_tas57xx_hf1_revert());
}

/* HF3 reuses the hf1_* JSON helpers above: a biquad is a biquad, and the two
 * flows differ only in how many of them there are and what they feed. */

static cJSON *hf3_way_to_json(const tas57xx_hf3_config_t *cfg, int w) {
  cJSON *o = cJSON_CreateObject();
  cJSON_AddItemToObject(o, "crossover", hf1_bq_to_json(&cfg->crossover[w]));
  cJSON *eq = cJSON_AddArrayToObject(o, "eq");
  for (int i = 0; i < TAS57XX_HF3_EQ_BANDS; i++) {
    cJSON_AddItemToArray(eq, hf1_bq_to_json(&cfg->eq[w][i]));
  }
  return o;
}

static cJSON *hf3_config_to_json(const tas57xx_hf3_config_t *cfg) {
  cJSON *root = cJSON_CreateObject();
  cJSON_AddBoolToObject(root, "available", dac_tas57xx_hf3_available());
  cJSON_AddNumberToObject(root, "sample_rate", (double)cfg->sample_rate_hz);

  cJSON *ways = cJSON_AddArrayToObject(root, "ways");
  for (int w = 0; w < TAS57XX_HF3_WAYS; w++) {
    cJSON_AddItemToArray(ways, hf3_way_to_json(cfg, w));
  }
  cJSON_AddNumberToObject(root, "high_delay", cfg->high_delay_samples);

  cJSON *pbe = cJSON_AddObjectToObject(root, "pbe");
  hf1_add_float(pbe, "hpf", cfg->pbe.hpf_hz);
  cJSON_AddNumberToObject(pbe, "harmonic", cfg->pbe.harmonic);
  cJSON_AddNumberToObject(pbe, "effect", cfg->pbe.effect);
  cJSON_AddBoolToObject(pbe, "enabled", cfg->pbe_enabled);

  cJSON *dbe = cJSON_AddObjectToObject(root, "dbe");
  cJSON *hi = cJSON_AddArrayToObject(dbe, "high");
  for (int i = 0; i < TAS57XX_HF3_DBE_HL_BANDS; i++) {
    cJSON_AddItemToArray(hi, hf1_bq_to_json(&cfg->dbe_high[i]));
  }
  cJSON *lo = cJSON_AddArrayToObject(dbe, "low");
  for (int i = 0; i < TAS57XX_HF3_DBE_LL_BANDS; i++) {
    cJSON_AddItemToArray(lo, hf1_bq_to_json(&cfg->dbe_low[i]));
  }
  hf1_add_float(dbe, "lower_db", cfg->dbe_lower_db);
  hf1_add_float(dbe, "upper_db", cfg->dbe_upper_db);
  hf1_add_float(dbe, "sense_lo", cfg->sense_lower_hz);
  hf1_add_float(dbe, "sense_hi", cfg->sense_upper_hz);
  hf1_add_float(dbe, "window_ms", cfg->sense_window_ms);

  cJSON *drc = cJSON_AddObjectToObject(root, "drc");
  cJSON_AddItemToObject(drc, "split_low", hf1_bq_to_json(&cfg->drc_split_low));
  cJSON_AddItemToObject(drc, "split_high",
                        hf1_bq_to_json(&cfg->drc_split_high));
  hf1_add_float(drc, "mix_low", cfg->drc_mix_low);
  hf1_add_float(drc, "mix_mid", cfg->drc_mix_mid);
  cJSON *timing = cJSON_AddArrayToObject(drc, "timing");
  for (int i = 0; i < TAS57XX_HF3_DRC_BANDS; i++) {
    cJSON *t = cJSON_CreateObject();
    hf1_add_float(t, "energy", cfg->drc_timing[i].energy_ms);
    hf1_add_float(t, "attack", cfg->drc_timing[i].attack_ms);
    hf1_add_float(t, "decay", cfg->drc_timing[i].decay_ms);
    cJSON_AddItemToArray(timing, t);
  }
  cJSON *regions = cJSON_AddArrayToObject(drc, "regions");
  for (int i = 0; i < TAS57XX_HF3_DRC_REGIONS; i++) {
    cJSON *r = cJSON_CreateObject();
    cJSON_AddNumberToObject(r, "mode", cfg->drc_region[i].mode);
    hf1_add_float(r, "ratio", cfg->drc_region[i].ratio);
    cJSON_AddItemToArray(regions, r);
  }
  hf1_add_float(drc, "thresh1", cfg->drc_thresh1_db);
  hf1_add_float(drc, "thresh2", cfg->drc_thresh2_db);

  hf1_add_float(root, "smooth_clip", cfg->smooth_clip_db);
  return root;
}

/* Overlays whatever the body supplies onto the current tuning. The input mixer
 * is deliberately absent: it selects which channel this speaker plays, and is
 * owned by the channel-mode setting rather than by a tuning. */
static void hf3_config_from_json(const cJSON *root, tas57xx_hf3_config_t *cfg) {
  const cJSON *v = cJSON_GetObjectItem(root, "sample_rate");
  if (json_int_in_range(v, 8000, 192000)) {
    cfg->sample_rate_hz = (uint32_t)v->valueint;
  }
  v = cJSON_GetObjectItem(root, "high_delay");
  if (json_int_in_range(v, 0, TAS57XX_HF3_DELAY_MAX)) {
    cfg->high_delay_samples = v->valueint;
  }

  const cJSON *ways = cJSON_GetObjectItem(root, "ways");
  for (int w = 0; cJSON_IsArray(ways) && w < TAS57XX_HF3_WAYS; w++) {
    const cJSON *way = cJSON_GetArrayItem(ways, w);
    if (!cJSON_IsObject(way)) {
      continue;
    }
    hf1_bq_from_json(cJSON_GetObjectItem(way, "crossover"), &cfg->crossover[w]);
    const cJSON *eq = cJSON_GetObjectItem(way, "eq");
    for (int i = 0; cJSON_IsArray(eq) && i < TAS57XX_HF3_EQ_BANDS; i++) {
      hf1_bq_from_json(cJSON_GetArrayItem(eq, i), &cfg->eq[w][i]);
    }
  }

  const cJSON *pbe = cJSON_GetObjectItem(root, "pbe");
  if (cJSON_IsObject(pbe)) {
    hf1_num_from_json(pbe, "hpf", &cfg->pbe.hpf_hz);
    v = cJSON_GetObjectItem(pbe, "harmonic");
    if (json_int_in_range(v, 0, TAS57XX_HF3_PBE_HARMONIC_MAX)) {
      cfg->pbe.harmonic = v->valueint;
    }
    v = cJSON_GetObjectItem(pbe, "effect");
    if (json_int_in_range(v, TAS57XX_HF3_PBE_EFFECT_MIN,
                          TAS57XX_HF3_PBE_EFFECT_MAX)) {
      cfg->pbe.effect = v->valueint;
    }
    v = cJSON_GetObjectItem(pbe, "enabled");
    if (cJSON_IsBool(v)) {
      cfg->pbe_enabled = cJSON_IsTrue(v);
    }
  }

  const cJSON *dbe = cJSON_GetObjectItem(root, "dbe");
  if (cJSON_IsObject(dbe)) {
    const cJSON *hi = cJSON_GetObjectItem(dbe, "high");
    for (int i = 0; cJSON_IsArray(hi) && i < TAS57XX_HF3_DBE_HL_BANDS; i++) {
      hf1_bq_from_json(cJSON_GetArrayItem(hi, i), &cfg->dbe_high[i]);
    }
    const cJSON *lo = cJSON_GetObjectItem(dbe, "low");
    for (int i = 0; cJSON_IsArray(lo) && i < TAS57XX_HF3_DBE_LL_BANDS; i++) {
      hf1_bq_from_json(cJSON_GetArrayItem(lo, i), &cfg->dbe_low[i]);
    }
    hf1_num_from_json(dbe, "lower_db", &cfg->dbe_lower_db);
    hf1_num_from_json(dbe, "upper_db", &cfg->dbe_upper_db);
    hf1_num_from_json(dbe, "sense_lo", &cfg->sense_lower_hz);
    hf1_num_from_json(dbe, "sense_hi", &cfg->sense_upper_hz);
    hf1_num_from_json(dbe, "window_ms", &cfg->sense_window_ms);
  }

  const cJSON *drc = cJSON_GetObjectItem(root, "drc");
  if (cJSON_IsObject(drc)) {
    hf1_bq_from_json(cJSON_GetObjectItem(drc, "split_low"),
                     &cfg->drc_split_low);
    hf1_bq_from_json(cJSON_GetObjectItem(drc, "split_high"),
                     &cfg->drc_split_high);
    hf1_num_from_json(drc, "mix_low", &cfg->drc_mix_low);
    hf1_num_from_json(drc, "mix_mid", &cfg->drc_mix_mid);
    const cJSON *timing = cJSON_GetObjectItem(drc, "timing");
    for (int i = 0; cJSON_IsArray(timing) && i < TAS57XX_HF3_DRC_BANDS; i++) {
      const cJSON *t = cJSON_GetArrayItem(timing, i);
      if (cJSON_IsObject(t)) {
        hf1_num_from_json(t, "energy", &cfg->drc_timing[i].energy_ms);
        hf1_num_from_json(t, "attack", &cfg->drc_timing[i].attack_ms);
        hf1_num_from_json(t, "decay", &cfg->drc_timing[i].decay_ms);
      }
    }
    const cJSON *regions = cJSON_GetObjectItem(drc, "regions");
    for (int i = 0; cJSON_IsArray(regions) && i < TAS57XX_HF3_DRC_REGIONS;
         i++) {
      const cJSON *r = cJSON_GetArrayItem(regions, i);
      if (cJSON_IsObject(r)) {
        v = cJSON_GetObjectItem(r, "mode");
        if (json_int_in_range(v, 0, TAS57XX_HF3_DRC_EXPAND)) {
          cfg->drc_region[i].mode = v->valueint;
        }
        hf1_num_from_json(r, "ratio", &cfg->drc_region[i].ratio);
      }
    }
    hf1_num_from_json(drc, "thresh1", &cfg->drc_thresh1_db);
    hf1_num_from_json(drc, "thresh2", &cfg->drc_thresh2_db);
  }

  hf1_num_from_json(root, "smooth_clip", &cfg->smooth_clip_db);
}

static esp_err_t hf3_get_handler(httpd_req_t *req) {
  tas57xx_hf3_config_t cfg;
  if (dac_tas57xx_hf3_get(&cfg) != ESP_OK) {
    return hf1_send_result(req, ESP_ERR_INVALID_STATE);
  }
  cJSON *root = hf3_config_to_json(&cfg);
  char *s = cJSON_PrintUnformatted(root);
  httpd_resp_set_type(req, "application/json");
  httpd_resp_send(req, s, HTTPD_RESP_USE_STRLEN);
  free(s);
  cJSON_Delete(root);
  return ESP_OK;
}

static esp_err_t hf3_post_handler(httpd_req_t *req) {
  char *content = recv_body(req, 12288);
  if (!content) {
    httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Body required (max 12KB)");
    return ESP_FAIL;
  }
  cJSON *root = cJSON_Parse(content);
  free(content);
  if (!root) {
    httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid JSON");
    return ESP_FAIL;
  }

  tas57xx_hf3_config_t cfg;
  esp_err_t err = dac_tas57xx_hf3_get(&cfg);
  if (err == ESP_OK) {
    hf3_config_from_json(root, &cfg);
    err = dac_tas57xx_hf3_set(&cfg);
  }
  cJSON_Delete(root);
  return hf1_send_result(req, err);
}

static esp_err_t hf3_commit_handler(httpd_req_t *req) {
  return hf1_send_result(req, dac_tas57xx_hf3_commit());
}

static esp_err_t hf3_revert_handler(httpd_req_t *req) {
  return hf1_send_result(req, dac_tas57xx_hf3_revert());
}

/* ---- Flow selection --------------------------------------------------- */

static esp_err_t hf_flow_get_handler(httpd_req_t *req) {
  cJSON *root = cJSON_CreateObject();
  cJSON_AddNumberToObject(root, "active", dac_tas57xx_active_flow());
  cJSON_AddNumberToObject(root, "sample_rate", dac_tas57xx_flow_sample_rate());
  cJSON *avail = cJSON_AddArrayToObject(root, "available");
  for (int flow = 1; flow <= 3; flow += 2) {
    if (dac_tas57xx_flow_base_available(flow)) {
      cJSON_AddItemToArray(avail, cJSON_CreateNumber(flow));
    }
  }
  cJSON_AddBoolToObject(root, "success", true);
  char *s = cJSON_PrintUnformatted(root);
  httpd_resp_set_type(req, "application/json");
  httpd_resp_send(req, s, HTTPD_RESP_USE_STRLEN);
  free(s);
  cJSON_Delete(root);
  return ESP_OK;
}

static esp_err_t hf_flow_post_handler(httpd_req_t *req) {
  char *body = recv_body(req, 128);
  if (body == NULL) {
    httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid body");
    return ESP_FAIL;
  }
  cJSON *root = cJSON_Parse(body);
  free(body);
  cJSON *flow = root ? cJSON_GetObjectItem(root, "flow") : NULL;
  int want = cJSON_IsNumber(flow) ? flow->valueint : -1;
  cJSON_Delete(root);
  if (want != 0 && want != 1 && want != 3) {
    httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Expected flow 0, 1 or 3");
    return ESP_FAIL;
  }

  /* Bi-amp hands the two amplifier outputs to a woofer and a tweeter, so the
   * first sound after a switch may be going somewhere it should not. Turn the
   * volume down and leave it down until whoever asked has checked. */
  if (want != dac_tas57xx_active_flow()) {
    settings_set_volume(VOLUME_UI_MIN_DB);
  }
  return hf1_send_result(req, dac_tas57xx_select_flow(want));
}

#endif /* CONFIG_DAC_TAS57XX */

/* ================================================================== */
/*  Biquad chains  (TAS58xx DSP, or the software EQ on plain DACs)     */
/* ================================================================== */

#ifdef HAS_BQ_API

/* ---------- Parametric biquad chains ---------- */

/* The /bq page drives either the TAS58xx DSP or, on plain DACs, the software
 * EQ. These wrappers are the whole of what the handlers need from either, so
 * the JSON side is shared. */
#ifdef CONFIG_DAC_TAS58XX

#define EQB_CHANNELS    TAS58XX_BQ_CHANNELS
#define EQB_SLOTS       TAS58XX_BQ_SLOTS
#define EQB_GAIN_MIN_DB TAS58XX_GAIN_MIN_DB
#define EQB_GAIN_MAX_DB TAS58XX_GAIN_MAX_DB
#define EQB_MIX_COUNT   TAS58XX_MIX_COUNT
#define EQB_MIX_STEREO  TAS58XX_MIX_STEREO

static int eqb_devices(void) {
  return dac_tas58xx_get_device_count();
}

/* Which amplifier a chain belongs to, so the page can label the columns
 * without duplicating the dual-DAC wiring logic. */
static const char *eqb_role(int dev) {
  if (dev == 0) {
    return dac_tas58xx_get_active_first_pbtl() ? "mono" : "stereo";
  }
  return dac_tas58xx_get_active_second_pbtl() ? "mono" : "stereo";
}

static bool eqb_pbtl(int dev) {
  return dac_tas58xx_is_pbtl(dev);
}
static uint32_t eqb_rate(int dev) {
  return dac_tas58xx_bq_device_sample_rate(dev);
}
static bool eqb_get_ganged(int dev) {
  return dac_tas58xx_bq_get_ganged(dev);
}
static void eqb_set_ganged(int dev, bool ganged) {
  dac_tas58xx_bq_set_ganged(dev, ganged);
}
static bool eqb_get_chain(int dev, int ch, tas58xx_bq_t out[EQB_SLOTS]) {
  return dac_tas58xx_bq_get(dev, ch, out);
}
static esp_err_t eqb_set_chain(int dev, int ch,
                               const tas58xx_bq_t in[EQB_SLOTS]) {
  return dac_tas58xx_bq_set(dev, ch, in);
}
/* The chip's coefficient words stop at 16, so a boost steep enough to need
 * more is turned away here, with a reason the page can show. */
static bool eqb_check(const tas58xx_bq_t *bq, const char **why) {
  if (!tas58xx_bq_validate(bq, why)) {
    return false;
  }
  if (!tas58xx_bq_fits(bq)) {
    *why = "too much boost for the amplifier's DSP";
    return false;
  }
  return true;
}
static esp_err_t eqb_commit(void) {
  return dac_tas58xx_bq_commit();
}
static esp_err_t eqb_revert(void) {
  return dac_tas58xx_bq_revert();
}
static float eqb_get_gain(int dev, int ch) {
  return dac_tas58xx_get_gain_db(dev, ch);
}
static bool eqb_get_mute(int dev, int ch) {
  return dac_tas58xx_get_ch_mute(dev, ch);
}
static int eqb_get_mix(int dev) {
  return (int)dac_tas58xx_get_mix(dev);
}
static bool eqb_can_route(int dev) {
  return dac_tas58xx_can_route(dev);
}

static void eqb_set_gain(int dev, int ch, float db) {
  dac_tas58xx_set_gain_db(dev, ch, db);
  float saved[SETTINGS_AMP_OUTPUTS];
  for (int i = 0; i < SETTINGS_AMP_OUTPUTS; i++) {
    saved[i] = dac_tas58xx_get_gain_db(i / SETTINGS_AMP_CHANNELS,
                                       i % SETTINGS_AMP_CHANNELS);
  }
  settings_set_amp_gain(saved);
}

static void eqb_set_mute(int dev, int ch, bool mute) {
  dac_tas58xx_set_ch_mute(dev, ch, mute);
  uint8_t saved[SETTINGS_AMP_OUTPUTS];
  for (int i = 0; i < SETTINGS_AMP_OUTPUTS; i++) {
    saved[i] = dac_tas58xx_get_ch_mute(i / SETTINGS_AMP_CHANNELS,
                                       i % SETTINGS_AMP_CHANNELS);
  }
  settings_set_amp_mute(saved);
}

static void eqb_set_mix(int dev, int mix) {
  dac_tas58xx_set_mix(dev, (tas58xx_mix_t)mix);
  uint8_t saved[SETTINGS_AMPS];
  for (int i = 0; i < SETTINGS_AMPS; i++) {
    saved[i] = (uint8_t)dac_tas58xx_get_mix(i);
  }
  settings_set_amp_mix(saved);
}
/* The DSP's filters have headroom of their own; nothing is turned down. */
static bool eqb_preamp_db(float *db) {
  (void)db;
  return false;
}

#else /* CONFIG_SOFTWARE_EQ */

#define EQB_CHANNELS    AUDIO_EQ_CHANNELS
#define EQB_SLOTS       AUDIO_EQ_SLOTS
#define EQB_GAIN_MIN_DB AUDIO_EQ_TRIM_MIN_DB
#define EQB_GAIN_MAX_DB AUDIO_EQ_TRIM_MAX_DB
#define EQB_MIX_COUNT   4
#define EQB_MIX_STEREO  0

/* The page's input routings, in its order, as output channel modes: the
 * software path already has that mixer, so both controls share it. */
static const audio_channel_mode_t eqb_mix_modes[EQB_MIX_COUNT] = {
    AUDIO_CHANNEL_STEREO,
    AUDIO_CHANNEL_MONO,
    AUDIO_CHANNEL_LEFT,
    AUDIO_CHANNEL_RIGHT,
};

static int eqb_devices(void) {
  return 1;
}
static const char *eqb_role(int dev) {
  (void)dev;
  return "stereo";
}
static bool eqb_pbtl(int dev) {
  (void)dev;
  return false;
}
static uint32_t eqb_rate(int dev) {
  (void)dev;
  return audio_eq_get_rate();
}
static bool eqb_get_ganged(int dev) {
  (void)dev;
  return audio_eq_get_ganged();
}
static void eqb_set_ganged(int dev, bool ganged) {
  (void)dev;
  audio_eq_set_ganged(ganged);
}
static bool eqb_get_chain(int dev, int ch, tas58xx_bq_t out[EQB_SLOTS]) {
  (void)dev;
  return audio_eq_get_chain(ch, out);
}
static esp_err_t eqb_set_chain(int dev, int ch,
                               const tas58xx_bq_t in[EQB_SLOTS]) {
  (void)dev;
  return audio_eq_set_chain(ch, in);
}
static bool eqb_check(const tas58xx_bq_t *bq, const char **why) {
  return tas58xx_bq_validate(bq, why);
}
static esp_err_t eqb_commit(void) {
  return audio_eq_commit();
}
static esp_err_t eqb_revert(void) {
  return audio_eq_revert();
}
static float eqb_get_gain(int dev, int ch) {
  (void)dev;
  return audio_eq_get_trim_db(ch);
}
static void eqb_set_gain(int dev, int ch, float db) {
  (void)dev;
  audio_eq_set_trim_db(ch, db);
}
static bool eqb_get_mute(int dev, int ch) {
  (void)dev;
  return audio_eq_get_mute(ch);
}
static void eqb_set_mute(int dev, int ch, bool mute) {
  (void)dev;
  audio_eq_set_mute(ch, mute);
}
static int eqb_get_mix(int dev) {
  (void)dev;
  audio_channel_mode_t mode = audio_output_get_channel_mode();
  for (int m = 0; m < EQB_MIX_COUNT; m++) {
    if (eqb_mix_modes[m] == mode) {
      return m;
    }
  }
  return 0;
}
static void eqb_set_mix(int dev, int mix) {
  (void)dev;
  audio_output_set_channel_mode(eqb_mix_modes[mix]);
}
static bool eqb_can_route(int dev) {
  (void)dev;
  return true;
}
/* What the software EQ takes off ahead of the filters to fit the boosts. */
static bool eqb_preamp_db(float *db) {
  *db = audio_eq_get_preamp_db();
  return true;
}

#endif /* CONFIG_DAC_TAS58XX */

/* Enough for 15 filters worth of JSON with room for whitespace. */
#define BQ_POST_MAX 6144

static esp_err_t bq_page_handler(httpd_req_t *req) {
  return serve_spiffs_file(req, "/spiffs/www/bq.html", "text/html");
}

static cJSON *bq_to_json(const tas58xx_bq_t *bq) {
  cJSON *o = cJSON_CreateObject();
  cJSON_AddNumberToObject(o, "type", bq->type);
  cJSON_AddNumberToObject(o, "sub", bq->sub);
  cJSON_AddNumberToObject(o, "freq", bq->freq_hz);
  cJSON_AddNumberToObject(o, "q", bq->q);
  cJSON_AddNumberToObject(o, "bw", bq->bandwidth_hz);
  cJSON_AddNumberToObject(o, "gain", bq->gain_db);
  cJSON_AddNumberToObject(o, "ripple", bq->ripple_db);
  cJSON_AddBoolToObject(o, "invert", bq->invert != 0);
  if (bq->type == TAS58XX_BQ_CUSTOM) {
    cJSON *c = cJSON_AddArrayToObject(o, "coeff");
    for (int i = 0; i < 5; i++) {
      cJSON_AddItemToArray(c, cJSON_CreateNumber(bq->coeff[i]));
    }
  }
  return o;
}

/* Missing members keep their default, so the page can send a sparse filter.
 * The values themselves are checked by the driver, which owns the limits. */
static bool bq_from_json(const cJSON *o, tas58xx_bq_t *out) {
  if (!cJSON_IsObject(o)) {
    return false;
  }
  tas58xx_bq_init_bypass(out);

  const cJSON *v = cJSON_GetObjectItem(o, "type");
  if (!json_int_in_range(v, 0, TAS58XX_BQ_TYPE_COUNT - 1)) {
    return false;
  }
  out->type = (uint8_t)v->valueint;

  v = cJSON_GetObjectItem(o, "sub");
  if (v) {
    if (!json_int_in_range(v, 0, TAS58XX_BQ_SUB_COUNT - 1)) {
      return false;
    }
    out->sub = (uint8_t)v->valueint;
  }

  v = cJSON_GetObjectItem(o, "invert");
  if (v) {
    if (!cJSON_IsBool(v)) {
      return false;
    }
    out->invert = cJSON_IsTrue(v) ? 1 : 0;
  }

  static const struct {
    const char *key;
    size_t offset;
  } floats[] = {
      {"freq", offsetof(tas58xx_bq_t, freq_hz)},
      {"q", offsetof(tas58xx_bq_t, q)},
      {"bw", offsetof(tas58xx_bq_t, bandwidth_hz)},
      {"gain", offsetof(tas58xx_bq_t, gain_db)},
      {"ripple", offsetof(tas58xx_bq_t, ripple_db)},
  };
  for (size_t i = 0; i < sizeof(floats) / sizeof(floats[0]); i++) {
    v = cJSON_GetObjectItem(o, floats[i].key);
    if (!v) {
      continue;
    }
    if (!cJSON_IsNumber(v)) {
      return false;
    }
    *(float *)((char *)out + floats[i].offset) = (float)v->valuedouble;
  }

  const cJSON *c = cJSON_GetObjectItem(o, "coeff");
  if (c) {
    if (!cJSON_IsArray(c) || cJSON_GetArraySize(c) != 5) {
      return false;
    }
    for (int i = 0; i < 5; i++) {
      const cJSON *n = cJSON_GetArrayItem(c, i);
      if (!cJSON_IsNumber(n)) {
        return false;
      }
      out->coeff[i] = (float)n->valuedouble;
    }
  }
  return true;
}

static esp_err_t bq_get_handler(httpd_req_t *req) {
  const int devices = eqb_devices();

  cJSON *json = cJSON_CreateObject();
  cJSON_AddBoolToObject(json, "success", true);
  cJSON_AddNumberToObject(json, "devices", devices);
  cJSON_AddNumberToObject(json, "channels", EQB_CHANNELS);
  cJSON_AddNumberToObject(json, "slots", EQB_SLOTS);
  /* Retain the primary rate for clients predating per-amplifier rates. */
  cJSON_AddNumberToObject(json, "rate", eqb_rate(0));
  cJSON_AddNumberToObject(json, "gain_min", EQB_GAIN_MIN_DB);
  cJSON_AddNumberToObject(json, "gain_max", EQB_GAIN_MAX_DB);
  float preamp_db;
  if (eqb_preamp_db(&preamp_db)) {
    cJSON_AddNumberToObject(json, "preamp_db", preamp_db);
  }
#ifdef CONFIG_SOFTWARE_EQ_AB
  /* Present only where the switch works. Not preamp_db, which would tell
   * the page the board has no DSP. */
  if (eq_ab_available()) {
    cJSON_AddBoolToObject(json, "software_ab", eq_ab_get());
  }
#endif

  /* Per I2S slot, so the board's rather than one amplifier's. */
  cJSON *delay = cJSON_AddObjectToObject(json, "delay");
  cJSON_AddBoolToObject(delay, "supported", audio_output_delay_supported());
  cJSON_AddNumberToObject(delay, "max_us", AUDIO_DELAY_MAX_US);
  cJSON *delay_us = cJSON_AddArrayToObject(delay, "us");
  for (int c = 0; c < AUDIO_DELAY_CHANNELS; c++) {
    cJSON_AddItemToArray(delay_us,
                         cJSON_CreateNumber(audio_output_get_delay_us(c)));
  }

  cJSON *amps = cJSON_AddArrayToObject(json, "amps");
  for (int d = 0; d < devices; d++) {
    cJSON *amp = cJSON_CreateObject();
    cJSON_AddNumberToObject(amp, "index", d);
    cJSON_AddNumberToObject(amp, "rate", eqb_rate(d));
    cJSON_AddStringToObject(amp, "role", eqb_role(d));
    cJSON_AddBoolToObject(amp, "ganged", eqb_get_ganged(d));
    cJSON_AddNumberToObject(amp, "mix", eqb_get_mix(d));
    cJSON_AddBoolToObject(amp, "pbtl", eqb_pbtl(d));
    /* A TAS5805M cannot route its inputs, so it has only the one routing. */
    cJSON_AddBoolToObject(amp, "mix_fixed", !eqb_can_route(d));

    cJSON *gains = cJSON_AddArrayToObject(amp, "gains");
    cJSON *mutes = cJSON_AddArrayToObject(amp, "mutes");
    for (int c = 0; c < EQB_CHANNELS; c++) {
      cJSON_AddItemToArray(gains, cJSON_CreateNumber(eqb_get_gain(d, c)));
      cJSON_AddItemToArray(mutes, cJSON_CreateBool(eqb_get_mute(d, c)));
    }

    cJSON *chans = cJSON_AddArrayToObject(amp, "channels");
    for (int c = 0; c < EQB_CHANNELS; c++) {
      tas58xx_bq_t chain[EQB_SLOTS];
      cJSON *slots = cJSON_CreateArray();
      if (eqb_get_chain(d, c, chain)) {
        for (int i = 0; i < EQB_SLOTS; i++) {
          cJSON_AddItemToArray(slots, bq_to_json(&chain[i]));
        }
      }
      cJSON_AddItemToArray(chans, slots);
    }
    cJSON_AddItemToArray(amps, amp);
  }

  /* Unformatted: the full set already runs to several kilobytes. */
  char *json_str = cJSON_PrintUnformatted(json);
  cJSON_Delete(json);
  if (!json_str) {
    httpd_resp_send_500(req);
    return ESP_FAIL;
  }
  httpd_resp_set_type(req, "application/json");
  httpd_resp_send(req, json_str, HTTPD_RESP_USE_STRLEN);
  free(json_str);
  return ESP_OK;
}

static esp_err_t bq_post_handler(httpd_req_t *req) {
  char *body = recv_body(req, BQ_POST_MAX);
  if (!body) {
    httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Body too large or empty");
    return ESP_FAIL;
  }

  cJSON *json = cJSON_Parse(body);
  free(body);
  if (!json) {
    httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid JSON");
    return ESP_FAIL;
  }

#ifdef CONFIG_SOFTWARE_EQ_AB
  /* Which side plays the chains is the board's, not one amplifier's, so it
   * needs no 'dev' when sent alone. */
  const cJSON *ab = cJSON_GetObjectItem(json, "software_ab");
  if (ab) {
    if (!cJSON_IsBool(ab) || eq_ab_set(cJSON_IsTrue(ab)) != ESP_OK) {
      cJSON_Delete(json);
      httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST,
                          "The software EQ cannot stand in here");
      return ESP_FAIL;
    }
    if (!cJSON_GetObjectItem(json, "dev")) {
      cJSON_Delete(json);
      httpd_resp_set_type(req, "application/json");
      httpd_resp_sendstr(req, "{\"success\":true}");
      return ESP_OK;
    }
  }
#endif

  /* A delay holds back an I2S slot, which is the board's, so like the
   * switch above it needs no 'dev' when sent alone. Saved at once, as the
   * levels are. */
  const cJSON *dly = cJSON_GetObjectItem(json, "delay_us");
  if (dly) {
    const cJSON *oc = cJSON_GetObjectItem(json, "out");
    if (!json_int_in_range(oc, 0, AUDIO_DELAY_CHANNELS - 1) ||
        !json_int_in_range(dly, 0, AUDIO_DELAY_MAX_US)) {
      cJSON_Delete(json);
      httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST,
                          "Bad 'out' or 'delay_us'");
      return ESP_FAIL;
    }
    /* 0 is always accepted, so a delay can be cleared on any layout. */
    if (dly->valueint != 0 && !audio_output_delay_supported()) {
      cJSON_Delete(json);
      httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST,
                          "This layout cannot delay one output on its own");
      return ESP_FAIL;
    }
    if (audio_output_set_delay_us(oc->valueint, (uint32_t)dly->valueint) !=
            ESP_OK &&
        dly->valueint != 0) {
      cJSON_Delete(json);
      httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR,
                          "Could not save the delay");
      return ESP_FAIL;
    }
    if (!cJSON_GetObjectItem(json, "dev")) {
      cJSON_Delete(json);
      httpd_resp_set_type(req, "application/json");
      httpd_resp_sendstr(req, "{\"success\":true}");
      return ESP_OK;
    }
  }

  const cJSON *v = cJSON_GetObjectItem(json, "dev");
  if (!json_int_in_range(v, 0, eqb_devices() - 1)) {
    cJSON_Delete(json);
    httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Bad 'dev'");
    return ESP_FAIL;
  }
  const int dev = v->valueint;

  /* Ganging is applied first: a ganged write only carries the left chain and
   * the driver mirrors it when programming. */
  const cJSON *g = cJSON_GetObjectItem(json, "ganged");
  if (cJSON_IsBool(g)) {
    eqb_set_ganged(dev, cJSON_IsTrue(g));
  }

  /* Level and mute are per output rather than per chain, so they ride along
   * with the chain edits instead of needing an endpoint of their own. */
  const cJSON *gain = cJSON_GetObjectItem(json, "gain");
  const cJSON *mute = cJSON_GetObjectItem(json, "mute");
  if (gain || mute) {
    const cJSON *oc = cJSON_GetObjectItem(json, "out");
    if (!json_int_in_range(oc, 0, EQB_CHANNELS - 1)) {
      cJSON_Delete(json);
      httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Bad 'out'");
      return ESP_FAIL;
    }
    if (gain && !cJSON_IsNumber(gain)) {
      cJSON_Delete(json);
      httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Bad 'gain'");
      return ESP_FAIL;
    }
    if (mute && !cJSON_IsBool(mute)) {
      cJSON_Delete(json);
      httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Bad 'mute'");
      return ESP_FAIL;
    }
    if (gain) {
      eqb_set_gain(dev, oc->valueint, (float)gain->valuedouble);
    }
    if (mute) {
      eqb_set_mute(dev, oc->valueint, cJSON_IsTrue(mute));
    }
  }

  const cJSON *mix = cJSON_GetObjectItem(json, "mix");
  if (mix) {
    if (!json_int_in_range(mix, 0, EQB_MIX_COUNT - 1)) {
      cJSON_Delete(json);
      httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Bad 'mix'");
      return ESP_FAIL;
    }
    if (mix->valueint != EQB_MIX_STEREO && !eqb_can_route(dev)) {
      cJSON_Delete(json);
      httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST,
                          "This amplifier cannot route its inputs");
      return ESP_FAIL;
    }
    eqb_set_mix(dev, mix->valueint);
  }

  const cJSON *filters = cJSON_GetObjectItem(json, "filters");
  if (filters) {
    v = cJSON_GetObjectItem(json, "ch");
    if (!json_int_in_range(v, 0, EQB_CHANNELS - 1)) {
      cJSON_Delete(json);
      httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Bad 'ch'");
      return ESP_FAIL;
    }
    const int ch = v->valueint;

    if (!cJSON_IsArray(filters) || cJSON_GetArraySize(filters) != EQB_SLOTS) {
      cJSON_Delete(json);
      httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST,
                          "'filters' must hold 15 entries");
      return ESP_FAIL;
    }

    tas58xx_bq_t chain[EQB_SLOTS];
    for (int i = 0; i < EQB_SLOTS; i++) {
      if (!bq_from_json(cJSON_GetArrayItem(filters, i), &chain[i])) {
        cJSON_Delete(json);
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Bad filter entry");
        return ESP_FAIL;
      }
    }

    for (int i = 0; i < EQB_SLOTS; i++) {
      const char *why = NULL;
      if (!eqb_check(&chain[i], &why)) {
        char msg[96];
        snprintf(msg, sizeof(msg), "Filter %d: %s", i + 1,
                 why ? why : "rejected");
        cJSON_Delete(json);
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, msg);
        return ESP_FAIL;
      }
    }

    if (eqb_set_chain(dev, ch, chain) != ESP_OK) {
      cJSON_Delete(json);
      httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Filter rejected");
      return ESP_FAIL;
    }
  }

  cJSON_Delete(json);
  /* The preamp follows every change, so hand it back for the page to show. */
  char resp[48] = "{\"success\":true}";
  float preamp_db;
  if (eqb_preamp_db(&preamp_db)) {
    snprintf(resp, sizeof(resp), "{\"success\":true,\"preamp_db\":%.1f}",
             (double)preamp_db);
  }
  httpd_resp_set_type(req, "application/json");
  httpd_resp_sendstr(req, resp);
  return ESP_OK;
}

/* Chain edits stay in RAM until committed, matching the hybrid-flow pages:
 * a tuning can be auditioned and walked away from by rebooting. */
static esp_err_t bq_commit_handler(httpd_req_t *req) {
  if (eqb_commit() != ESP_OK) {
    httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Write failed");
    return ESP_FAIL;
  }
  httpd_resp_set_type(req, "application/json");
  httpd_resp_sendstr(req, "{\"success\":true}");
  return ESP_OK;
}

static esp_err_t bq_revert_handler(httpd_req_t *req) {
  if (eqb_revert() != ESP_OK) {
    httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Revert failed");
    return ESP_FAIL;
  }
  httpd_resp_set_type(req, "application/json");
  httpd_resp_sendstr(req, "{\"success\":true}");
  return ESP_OK;
}

#ifdef CONFIG_DAC_TAS58XX
static void add_block_hex(cJSON *arr,
                          const uint8_t block[TAS58XX_BQ_COEFF_BYTES]) {
  char hex[TAS58XX_BQ_COEFF_BYTES * 2 + 1];
  for (int i = 0; i < TAS58XX_BQ_COEFF_BYTES; i++) {
    snprintf(&hex[i * 2], 3, "%02x", block[i]);
  }
  cJSON_AddItemToArray(arr, cJSON_CreateString(hex));
}

/* A DSP word as the chip holds it, and its value at @p frac_bits. */
static void add_coeff(cJSON *obj, const char *name, int32_t raw,
                      int frac_bits) {
  cJSON *c = cJSON_AddObjectToObject(obj, name);
  char hex[9];
  snprintf(hex, sizeof(hex), "%08lx", (unsigned long)(uint32_t)raw);
  cJSON_AddStringToObject(c, "raw", hex);
  const double v = ldexp((double)raw, -frac_bits);
  cJSON_AddNumberToObject(c, "value", v);
  if (v > 0.0) {
    cJSON_AddNumberToObject(c, "db", 20.0 * log10(v));
  }
}

/* The amplifier's limiter and clipper, which the driver leaves as it finds
 * them. Only the TAS5805M's map is known here. */
static void add_limits(cJSON *amp, int dev) {
  tas58xx_limit_readback_t lim;
  if (dac_tas58xx_limit_readback(dev, &lim) != ESP_OK) {
    return;
  }
  /* TI's note lists Enable as non-zero yet calls the AGL off by default, so
   * the flag is shown as read rather than as on or off. */
  cJSON *agl = cJSON_AddObjectToObject(amp, "agl");
  add_coeff(agl, "enable", lim.agl_enable, 31);
  add_coeff(agl, "threshold", lim.agl_threshold, 31);
  add_coeff(agl, "attack", lim.agl_attack, 31);
  add_coeff(agl, "release", lim.agl_release, 31);
  add_coeff(agl, "alpha", lim.agl_alpha, 31);
  add_coeff(agl, "omega", lim.agl_omega, 31);
  cJSON *clip = cJSON_AddObjectToObject(amp, "clipper");
  add_coeff(clip, "thd_boost", lim.thd_boost, 23);
  add_coeff(clip, "fine_volume_l", lim.fine_vol[0], 30);
  add_coeff(clip, "fine_volume_r", lim.fine_vol[1], 30);
}

/* Each section as designed next to what the part's coefficient RAM holds, so
 * a chain can be checked end to end. A mismatch only means something while
 * the amplifier is playing, which is when the chain is written. */
static esp_err_t bq_readback_handler(httpd_req_t *req) {
  static const char *const states[] = {"deep sleep", "sleep", "hi-z", "play"};
  tas58xx_bq_readback_t *rb = malloc(sizeof(*rb));
  if (!rb) {
    httpd_resp_send_500(req);
    return ESP_FAIL;
  }

  cJSON *json = cJSON_CreateObject();
  int total = 0;
  bool ok = true;
  cJSON *amps = cJSON_AddArrayToObject(json, "amps");
  for (int d = 0; d < eqb_devices() && ok; d++) {
    cJSON *amp = cJSON_CreateObject();
    cJSON_AddNumberToObject(amp, "index", d);
    cJSON *chans = cJSON_AddArrayToObject(amp, "channels");
    for (int c = 0; c < EQB_CHANNELS && ok; c++) {
      if (dac_tas58xx_bq_readback(d, c, rb) != ESP_OK) {
        ok = false;
        break;
      }
      if (c == 0) {
        cJSON_AddStringToObject(amp, "state", states[rb->ctrl2 & 0x03]);
        cJSON_AddBoolToObject(amp, "muted", (rb->ctrl2 & 0x08) != 0);
        cJSON_AddBoolToObject(amp, "eq_bypassed", rb->eq_bypassed);
        cJSON_AddNumberToObject(amp, "rate", rb->design_rate_hz);
        add_limits(amp, d);
      }
      cJSON *ch = cJSON_CreateObject();
      cJSON *mismatched = cJSON_AddArrayToObject(ch, "mismatched");
      cJSON *expected = cJSON_AddArrayToObject(ch, "expected");
      cJSON *actual = cJSON_AddArrayToObject(ch, "actual");
      for (int i = 0; i < EQB_SLOTS; i++) {
        add_block_hex(expected, rb->expected[i]);
        add_block_hex(actual, rb->actual[i]);
        if (memcmp(rb->expected[i], rb->actual[i], TAS58XX_BQ_COEFF_BYTES)) {
          cJSON_AddItemToArray(mismatched, cJSON_CreateNumber(i));
          total++;
        }
      }
      cJSON_AddItemToArray(chans, ch);
    }
    cJSON_AddItemToArray(amps, amp);
  }
  free(rb);
  cJSON_AddBoolToObject(json, "success", ok);
  cJSON_AddNumberToObject(json, "mismatches", total);

  char *json_str = cJSON_PrintUnformatted(json);
  cJSON_Delete(json);
  if (!json_str) {
    httpd_resp_send_500(req);
    return ESP_FAIL;
  }
  httpd_resp_set_type(req, "application/json");
  if (!ok) {
    httpd_resp_set_status(req, HTTPD_500);
  }
  httpd_resp_send(req, json_str, HTTPD_RESP_USE_STRLEN);
  free(json_str);
  return ESP_OK;
}
#endif

#endif /* HAS_BQ_API */

// Keep descriptors off the startup task stack and let the build-time
// feature selection determine the exact number of HTTP handler slots.
static const httpd_uri_t ROUTES[] = {
    {.uri = "/favicon.ico", .method = HTTP_GET, .handler = favicon_handler},
    {.uri = "/api/speedtest/ping",
     .method = HTTP_GET,
     .handler = speedtest_ping_handler},
    {.uri = "/api/speedtest/download",
     .method = HTTP_GET,
     .handler = speedtest_download_handler},
    {.uri = "/api/speedtest/upload",
     .method = HTTP_POST,
     .handler = speedtest_upload_handler},
    {.uri = "/api/wifi/scan", .method = HTTP_GET, .handler = wifi_scan_handler},
    {.uri = "/api/wifi/config",
     .method = HTTP_POST,
     .handler = wifi_config_handler},
    {.uri = "/api/device/name",
     .method = HTTP_POST,
     .handler = device_name_handler},
    {.uri = "/api/led/brightness",
     .method = HTTP_GET,
     .handler = led_brightness_get_handler},
    {.uri = "/api/led/brightness",
     .method = HTTP_POST,
     .handler = led_brightness_post_handler},
    {.uri = "/api/audio/channel",
     .method = HTTP_GET,
     .handler = channel_mode_get_handler},
    {.uri = "/api/audio/channel",
     .method = HTTP_POST,
     .handler = channel_mode_post_handler},
    {.uri = "/api/audio/volume",
     .method = HTTP_GET,
     .handler = volume_get_handler},
    {.uri = "/api/audio/volume",
     .method = HTTP_POST,
     .handler = volume_post_handler},
#ifdef DAC_HAS_SUB_OFFSET
    {.uri = "/api/audio/sub",
     .method = HTTP_GET,
     .handler = sub_offset_get_handler},
    {.uri = "/api/audio/sub",
     .method = HTTP_POST,
     .handler = sub_offset_post_handler},
#endif
#ifdef DAC_HAS_CH_TRIM
    {.uri = "/api/audio/channels",
     .method = HTTP_GET,
     .handler = ch_trim_get_handler},
    {.uri = "/api/audio/channels",
     .method = HTTP_POST,
     .handler = ch_trim_post_handler},
#endif
#ifdef CONFIG_DAC_TAS58XX
    {.uri = "/api/audio/pbtl", .method = HTTP_GET, .handler = pbtl_get_handler},
    {.uri = "/api/audio/pbtl",
     .method = HTTP_POST,
     .handler = pbtl_post_handler},
    {.uri = "/api/audio/dual",
     .method = HTTP_GET,
     .handler = dual_mode_get_handler},
    {.uri = "/api/audio/dual",
     .method = HTTP_POST,
     .handler = dual_mode_post_handler},
    {.uri = "/api/audio/digital-gain",
     .method = HTTP_GET,
     .handler = digital_gain_get_handler},
    {.uri = "/api/audio/digital-gain",
     .method = HTTP_POST,
     .handler = digital_gain_post_handler},
#endif
#ifdef CONFIG_HUSB238A
    {.uri = "/api/power/usb-pd",
     .method = HTTP_GET,
     .handler = usb_pd_get_handler},
    {.uri = "/api/power/usb-pd",
     .method = HTTP_POST,
     .handler = usb_pd_post_handler},
#endif
    {.uri = "/api/airplay/mode",
     .method = HTTP_GET,
     .handler = airplay_mode_get_handler},
    {.uri = "/api/airplay/mode",
     .method = HTTP_POST,
     .handler = airplay_mode_post_handler},
    {.uri = "/api/ota/update",
     .method = HTTP_POST,
     .handler = ota_update_handler},
    {.uri = "/api/metadata",
     .method = HTTP_POST,
     .handler = metadata_post_handler},
    {.uri = "/api/status", .method = HTTP_GET, .handler = status_handler},
    {.uri = "/api/system/info",
     .method = HTTP_GET,
     .handler = system_info_handler},
    {.uri = "/api/system/restart",
     .method = HTTP_POST,
     .handler = system_restart_handler},
#ifdef CONFIG_SENDSPIN_ENABLE
    {.uri = "/api/sendspin/mode",
     .method = HTTP_GET,
     .handler = sendspin_mode_get_handler},
    {.uri = "/api/sendspin/mode",
     .method = HTTP_POST,
     .handler = sendspin_mode_post_handler},
    {.uri = "/api/sendspin/unpair",
     .method = HTTP_POST,
     .handler = sendspin_unpair_handler},
    {.uri = "/api/sendspin/reset-identity",
     .method = HTTP_POST,
     .handler = sendspin_reset_identity_handler},
#endif
    {.uri = "/api/fs/upload",
     .method = HTTP_POST,
     .handler = fs_upload_handler},
    {.uri = "/api/fs/delete",
     .method = HTTP_POST,
     .handler = fs_delete_handler},
    {.uri = "/api/fs/list", .method = HTTP_GET, .handler = fs_list_handler},
    {.uri = "/api/fs/download",
     .method = HTTP_GET,
     .handler = fs_download_handler},
    {.uri = "/hotspot-detect.html",
     .method = HTTP_GET,
     .handler = captive_apple_handler},
    {.uri = "/library/test/success.html",
     .method = HTTP_GET,
     .handler = captive_apple_handler},
    {.uri = "/generate_204",
     .method = HTTP_GET,
     .handler = captive_android_handler},
    {.uri = "/connecttest.txt",
     .method = HTTP_GET,
     .handler = captive_windows_handler},
    {.uri = "/redirect",
     .method = HTTP_GET,
     .handler = captive_windows_handler},
#ifdef HAS_BQ_API
    {.uri = "/bq", .method = HTTP_GET, .handler = bq_page_handler},
#ifndef CONFIG_PRODUCT_ANYPLAY_CUBE
    {.uri = "/eq", .method = HTTP_GET, .handler = bq_page_handler},
#endif
    {.uri = "/api/bq", .method = HTTP_GET, .handler = bq_get_handler},
    {.uri = "/api/bq", .method = HTTP_POST, .handler = bq_post_handler},
    {.uri = "/api/bq/commit",
     .method = HTTP_POST,
     .handler = bq_commit_handler},
    {.uri = "/api/bq/revert",
     .method = HTTP_POST,
     .handler = bq_revert_handler},
#ifdef CONFIG_DAC_TAS58XX
    {.uri = "/api/bq/readback",
     .method = HTTP_GET,
     .handler = bq_readback_handler},
#endif
#endif
#ifdef CONFIG_DAC_TAS57XX
    {.uri = "/hf", .method = HTTP_GET, .handler = hf_page_handler},
    {.uri = "/api/hf1", .method = HTTP_GET, .handler = hf1_get_handler},
    {.uri = "/api/hf1", .method = HTTP_POST, .handler = hf1_post_handler},
    {.uri = "/api/hf1/commit",
     .method = HTTP_POST,
     .handler = hf1_commit_handler},
    {.uri = "/api/hf1/revert",
     .method = HTTP_POST,
     .handler = hf1_revert_handler},
    {.uri = "/api/hf3", .method = HTTP_GET, .handler = hf3_get_handler},
    {.uri = "/api/hf3", .method = HTTP_POST, .handler = hf3_post_handler},
    {.uri = "/api/hf3/commit",
     .method = HTTP_POST,
     .handler = hf3_commit_handler},
    {.uri = "/api/hf3/revert",
     .method = HTTP_POST,
     .handler = hf3_revert_handler},
    {.uri = "/api/hf/flow", .method = HTTP_GET, .handler = hf_flow_get_handler},
    {.uri = "/api/hf/flow",
     .method = HTTP_POST,
     .handler = hf_flow_post_handler},
#endif
    {.uri = "/brand.js", .method = HTTP_GET, .handler = brand_js_handler},
    {.uri = "/api/wifi/config",
     .method = HTTP_GET,
     .handler = wifi_config_get_handler},
    {.uri = "/api/device/hostname",
     .method = HTTP_POST,
     .handler = hostname_api_post_handler},
    {.uri = "/api/system/language",
     .method = HTTP_GET,
     .handler = language_get_handler},
    {.uri = "/api/system/language",
     .method = HTTP_POST,
     .handler = language_post_handler},
    {.uri = "/api/system/restart",
     .method = HTTP_GET,
     .handler = system_restart_handler},
#if defined(CONFIG_PRODUCT_ANYPLAY_CUBE) || defined(CONFIG_PRODUCT_DSPBOX_PRO)
    {.uri = "/product-manifest.json",
     .method = HTTP_GET,
     .handler = product_manifest_handler},
    {.uri = "/api/device/airplay",
     .method = HTTP_GET,
     .handler = airplay_identity_api_get_handler},
    {.uri = "/api/device/airplay",
     .method = HTTP_POST,
     .handler = airplay_identity_api_post_handler},
    {.uri = "/api/system/time",
     .method = HTTP_GET,
     .handler = time_api_get_handler},
    {.uri = "/api/system/time",
     .method = HTTP_POST,
     .handler = time_api_post_handler},
    {.uri = "/api/system/time/sync",
     .method = HTTP_POST,
     .handler = time_api_sync_handler},
    {.uri = "/api/system/time/zones",
     .method = HTTP_GET,
     .handler = time_api_zones_handler},
    {.uri = "/api/device/night-mode",
     .method = HTTP_GET,
     .handler = night_api_get_handler},
    {.uri = "/api/device/night-mode",
     .method = HTTP_POST,
     .handler = night_api_post_handler},
#endif
#ifdef CONFIG_PRODUCT_DSPBOX_PRO
    {.uri = "/api/audio/volume_protection",
     .method = HTTP_GET,
     .handler = volume_protection_get_handler},
    {.uri = "/api/audio/volume_protection",
     .method = HTTP_POST,
     .handler = volume_protection_post_handler},
#ifdef CONFIG_DISPLAY_ENABLED
    {.uri = "/api/display/sleep",
     .method = HTTP_GET,
     .handler = display_sleep_get_handler},
    {.uri = "/api/display/sleep",
     .method = HTTP_POST,
     .handler = display_sleep_post_handler},
    {.uri = "/api/display/title_mode",
     .method = HTTP_GET,
     .handler = display_title_mode_get_handler},
    {.uri = "/api/display/title_mode",
     .method = HTTP_POST,
     .handler = display_title_mode_post_handler},
#endif
#ifdef CONFIG_BT_SOC_UART_ENABLE
    {.uri = "/api/bt/media_display",
     .method = HTTP_GET,
     .handler = bt_media_display_get_handler},
    {.uri = "/api/bt/media_display",
     .method = HTTP_POST,
     .handler = bt_media_display_post_handler},
#endif
#endif
#ifdef CONFIG_PRODUCT_ANYPLAY_CUBE
    {.uri = "/api/audio/sync",
     .method = HTTP_GET,
     .handler = audio_sync_get_handler},
    {.uri = "/api/audio/sync",
     .method = HTTP_POST,
     .handler = audio_sync_post_handler},
    {.uri = "/api/audio/eq",
     .method = HTTP_GET,
     .handler = software_eq_api_get_handler},
    {.uri = "/api/audio/eq",
     .method = HTTP_POST,
     .handler = software_eq_api_post_handler},
    {.uri = "/api/audio/calibration",
     .method = HTTP_GET,
     .handler = cube_calibration_get},
    {.uri = "/api/audio/calibration",
     .method = HTTP_POST,
     .handler = cube_calibration_post},
    {.uri = "/api/device/name-follow",
     .method = HTTP_GET,
     .handler = name_follow_api_get_handler},
    {.uri = "/api/device/button",
     .method = HTTP_GET,
     .handler = cube_button_get_handler},
    {.uri = "/api/device/button",
     .method = HTTP_POST,
     .handler = cube_button_post_handler},
    {.uri = "/api/device/name-follow",
     .method = HTTP_POST,
     .handler = name_follow_api_post_handler},
    {.uri = "/api/bt/status",
     .method = HTTP_GET,
     .handler = bt_status_get_handler},
    {.uri = "/api/bt/devices",
     .method = HTTP_GET,
     .handler = bt_devices_get_handler},
    {.uri = "/api/bt/diagnostics",
     .method = HTTP_GET,
     .handler = bt_diagnostics_get_handler},
    {.uri = "/api/bt/settings",
     .method = HTTP_GET,
     .handler = bt_settings_get_handler},
    {.uri = "/api/bt/settings",
     .method = HTTP_POST,
     .handler = bt_settings_post_handler},
    {.uri = "/api/bt/action",
     .method = HTTP_POST,
     .handler = bt_action_post_handler},
    {.uri = "/api/bt/operation",
     .method = HTTP_GET,
     .handler = bt_operation_get_handler},
#ifdef CONFIG_ANYPLAY_CUBE_USB_HOST
    {.uri = "/api/audio/output",
     .method = HTTP_GET,
     .handler = output_route_api_get_handler},
    {.uri = "/api/audio/output",
     .method = HTTP_POST,
     .handler = output_route_api_post_handler},
#endif
#endif
};

esp_err_t web_server_start(uint16_t port) {
  if (s_server) {
    ESP_LOGW(TAG, "Web server already running");
    return ESP_OK;
  }

  httpd_config_t config = HTTPD_DEFAULT_CONFIG();
  config.server_port = port;
#ifdef CONFIG_BT_ENABLED
  config.max_open_sockets = 2;   // BT: tighter socket budget (LWIP 12)
  config.send_wait_timeout = 10; // BT/WiFi coexistence slows TCP drain
#elif CONFIG_LWIP_MAX_SOCKETS >= 24
  config.max_open_sockets = 12;
#else
  config.max_open_sockets = 3; // Limit to save lwIP socket slots for AirPlay
#endif
  config.lru_purge_enable = true; // Reclaim stale sockets when all are in use
  const size_t file_count = sizeof(STATIC_FILES) / sizeof(STATIC_FILES[0]);
  const size_t route_count = sizeof(ROUTES) / sizeof(ROUTES[0]);
  config.max_uri_handlers = file_count + route_count + 1; // /ws/logs
#ifdef CONFIG_PRODUCT_ANYPLAY_CUBE
  config.max_uri_handlers += 7; // connect_service_register
#endif
#ifdef CONFIG_SENDSPIN_ENABLE
  config.max_uri_handlers += 1; // /sendspin
  // The Sendspin server holds its WebSocket open for as long as the speaker
  // exists, so it permanently occupies a slot that the web UI would otherwise
  // reuse.  Without this, opening the config page evicts the audio session.
  config.max_open_sockets += 2;
#endif
  config.max_resp_headers = 8;
#ifdef CONFIG_SENDSPIN_OPUS
  /* libopus keeps its CELT scratch on the stack: measured peak is 11.7 KB at
   * 48 kHz stereo, on top of what serving a request already needs. */
  config.stack_size = 16384;
#else
  config.stack_size = 8192;
#endif

  if (!s_boot_name[0]) {
    settings_get_device_name(s_boot_name, sizeof(s_boot_name));
  }

  esp_err_t err = httpd_start(&s_server, &config);
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "Failed to start web server: %s", esp_err_to_name(err));
    return err;
  }

  // Register handlers (a restarted server registers them all again)
  for (size_t i = 0; i < file_count; i++) {
    httpd_uri_t file_uri = {.uri = STATIC_FILES[i].uri,
                            .method = HTTP_GET,
                            .handler = static_file_handler,
                            .user_ctx = (void *)&STATIC_FILES[i]};
    err = httpd_register_uri_handler(s_server, &file_uri);
    if (err != ESP_OK) {
      web_server_stop();
      return err;
    }
  }
  for (size_t i = 0; i < route_count; i++) {
    httpd_uri_t uri = ROUTES[i];
    if (strncmp(uri.uri, "/api/", 5) == 0) {
      uri.user_ctx = (void *)&ROUTES[i];
      uri.handler = api_guard;
    }
    err = httpd_register_uri_handler(s_server, &uri);
    if (err != ESP_OK) {
      ESP_LOGE(TAG, "Failed to register %s: %s", uri.uri, esp_err_to_name(err));
      web_server_stop();
      return err;
    }
  }
#ifdef CONFIG_PRODUCT_ANYPLAY_CUBE
  err = connect_service_register(s_server);
  if (err != ESP_OK) {
    web_server_stop();
    return err;
  }
#endif
  log_stream_register(s_server);
#ifdef CONFIG_SENDSPIN_ENABLE
  // Returns ESP_ERR_INVALID_STATE when sendspin_init() was skipped, which is
  // the disabled case rather than a failure.
  sendspin_register(s_server);
#endif

  ESP_LOGI(TAG, "Web server started on port %d with captive portal support",
           port);
  return ESP_OK;
}

void web_server_stop(void) {
  if (s_server) {
    httpd_stop(s_server);
    s_server = NULL;
    ESP_LOGI(TAG, "Web server stopped");
  }
}
