#include "hostname.h"

#include "esp_log.h"
#include "esp_mac.h"
#include "mdns.h"
#include "nvs.h"
#include <stdio.h>
#include <string.h>

static const char *TAG = "hostname";
static const char *NVS_NAMESPACE = "airplay";
static const char *NVS_KEY_HOSTNAME = "hostname";
static char s_boot_hostname[HOSTNAME_MAX_LEN + 1];

static bool ascii_alnum(char c) {
  return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
         (c >= '0' && c <= '9');
}

esp_err_t hostname_normalize(const char *name, char *out, size_t len) {
  if (!name || !out) {
    return ESP_ERR_INVALID_ARG;
  }
  size_t length = strlen(name);
  if (!length || length > HOSTNAME_MAX_LEN || len <= length ||
      !ascii_alnum(name[0]) || !ascii_alnum(name[length - 1])) {
    return ESP_ERR_INVALID_ARG;
  }
  char normalized[HOSTNAME_MAX_LEN + 1];
  for (size_t i = 0; i < length; ++i) {
    char c = name[i];
    if (!ascii_alnum(c) && c != '-') {
      return ESP_ERR_INVALID_ARG;
    }
    normalized[i] = (c >= 'A' && c <= 'Z') ? c + ('a' - 'A') : c;
  }
  normalized[length] = '\0';
  memcpy(out, normalized, length + 1);
  return ESP_OK;
}

esp_err_t hostname_format_default(const char *product_id, const uint8_t mac[6],
                                  char *out, size_t len) {
  if (!product_id || !mac || !out) {
    return ESP_ERR_INVALID_ARG;
  }
  char name[HOSTNAME_MAX_LEN + 1];
  int written =
      snprintf(name, sizeof(name), "%s-%02x%02x", product_id, mac[4], mac[5]);
  if (written < 0 || written > HOSTNAME_MAX_LEN) {
    return ESP_ERR_INVALID_ARG;
  }
  return hostname_normalize(name, out, len);
}

esp_err_t hostname_get_default(char *out, size_t len) {
  uint8_t mac[6];
  esp_err_t err = esp_read_mac(mac, ESP_MAC_WIFI_STA);
  if (err != ESP_OK) {
    return err;
  }
  /* The generic build keeps a neutral identity and never advertises a product.
   * Use the factory STA MAC even when Ethernet is the active interface. */
  const char *prefix =
      strcmp(PRODUCT_ID, "generic") == 0 ? "esp32-airplay" : PRODUCT_ID;
  return hostname_format_default(prefix, mac, out, len);
}

esp_err_t hostname_get_configured(char *out, size_t len) {
  if (!out || len < HOSTNAME_MAX_LEN + 1) {
    return ESP_ERR_INVALID_ARG;
  }
  nvs_handle_t nvs;
  esp_err_t err = nvs_open(NVS_NAMESPACE, NVS_READONLY, &nvs);
  if (err == ESP_ERR_NVS_NOT_FOUND) {
    return hostname_get_default(out, len);
  }
  if (err != ESP_OK) {
    return err;
  }
  char saved[HOSTNAME_MAX_LEN + 1];
  size_t saved_size = sizeof(saved);
  err = nvs_get_str(nvs, NVS_KEY_HOSTNAME, saved, &saved_size);
  nvs_close(nvs);
  if (err == ESP_ERR_NVS_NOT_FOUND) {
    return hostname_get_default(out, len);
  }
  if (err == ESP_OK) {
    err = hostname_normalize(saved, out, len);
  }
  if (err == ESP_ERR_INVALID_ARG || err == ESP_ERR_NVS_INVALID_LENGTH ||
      err == ESP_ERR_NVS_TYPE_MISMATCH) {
    /* Do not truncate or erase a damaged/unrecognised value during a read.
     * A reset or a valid explicit edit can replace it later. */
    ESP_LOGW(TAG, "Invalid saved hostname; using the factory default");
    return hostname_get_default(out, len);
  }
  return err;
}

esp_err_t hostname_init(void) {
  if (s_boot_hostname[0]) {
    return ESP_OK;
  }
  esp_err_t err =
      hostname_get_configured(s_boot_hostname, sizeof(s_boot_hostname));
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "Cannot read hostname settings: %s", esp_err_to_name(err));
    /* Keep the UI reachable if a settings read fails at startup. The error is
     * returned to the caller and later status reads still report read failures.
     */
    esp_err_t fallback =
        hostname_get_default(s_boot_hostname, sizeof(s_boot_hostname));
    if (fallback != ESP_OK) {
      s_boot_hostname[0] = '\0';
    }
  }
  return err;
}

const char *hostname_get_boot(void) {
  return s_boot_hostname;
}

esp_err_t hostname_set(const char *name) {
  char normalized[HOSTNAME_MAX_LEN + 1];
  esp_err_t err = hostname_normalize(name, normalized, sizeof(normalized));
  if (err != ESP_OK) {
    return err;
  }
  char default_name[HOSTNAME_MAX_LEN + 1];
  err = hostname_get_default(default_name, sizeof(default_name));
  if (err != ESP_OK) {
    return err;
  }
  if (strcmp(normalized, default_name) == 0) {
    return hostname_reset();
  }
  nvs_handle_t nvs;
  err = nvs_open(NVS_NAMESPACE, NVS_READWRITE, &nvs);
  if (err != ESP_OK) {
    return err;
  }
  err = nvs_set_str(nvs, NVS_KEY_HOSTNAME, normalized);
  if (err == ESP_OK) {
    err = nvs_commit(nvs);
  }
  nvs_close(nvs);
  return err;
}

esp_err_t hostname_reset(void) {
  nvs_handle_t nvs;
  esp_err_t err = nvs_open(NVS_NAMESPACE, NVS_READWRITE, &nvs);
  if (err != ESP_OK) {
    return err;
  }
  err = nvs_erase_key(nvs, NVS_KEY_HOSTNAME);
  if (err == ESP_ERR_NVS_NOT_FOUND) {
    err = ESP_OK;
  } else if (err == ESP_OK) {
    err = nvs_commit(nvs);
  }
  nvs_close(nvs);
  return err;
}

esp_err_t hostname_get_status(hostname_status_t *status) {
  if (!status) {
    return ESP_ERR_INVALID_ARG;
  }
  memset(status, 0, sizeof(*status));
  esp_err_t err = hostname_get_default(status->default_hostname,
                                       sizeof(status->default_hostname));
  if (err != ESP_OK) {
    return err;
  }
  err = hostname_get_configured(status->configured_hostname,
                                sizeof(status->configured_hostname));
  if (err != ESP_OK) {
    return err;
  }
  status->restart_required =
      s_boot_hostname[0] &&
      strcmp(status->configured_hostname, s_boot_hostname) != 0;
  /* mdns_hostname_get requires the component's buffer size, which can be
   * larger than a legal hostname when IPv6 reverse queries are enabled. */
  char active[MDNS_NAME_BUF_LEN];
  if (mdns_hostname_get(active) == ESP_OK && active[0] &&
      strlen(active) < sizeof(status->active_hostname)) {
    memcpy(status->active_hostname, active, strlen(active) + 1);
    status->mdns_available = true;
    status->hostname_conflict = strcmp(active, s_boot_hostname) != 0;
  }
  return ESP_OK;
}
