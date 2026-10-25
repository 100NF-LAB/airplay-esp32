/* Exercise the production persistence and boot-state implementation. NVS and
 * mDNS are replaced by stateful boundary stubs; no real device is contacted. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "hostname_host/platform.h"
#define PRODUCT_ID "anyplay-cube"
#include "../main/network/hostname.c"

static const uint8_t factory_mac[6] = {0xe0, 0x72, 0xa1, 0xd4, 0x0a, 0xb0};
static char persisted[128], pending[128], actual_mdns[MDNS_NAME_BUF_LEN];
static bool has_key, pending_key, namespace_exists = true;
static esp_err_t open_error, read_error, write_error, erase_error, commit_error;
static esp_err_t mac_error;
static unsigned writes, erases, commits;
/* Existing settings must never be opened as keys by this implementation. */
static const char saved_airplay_name[] = "Living Room";
static const char saved_wifi_ssid[] = "Network";

const char *esp_err_to_name(esp_err_t err) {
  (void)err;
  return "test error";
}

esp_err_t esp_read_mac(uint8_t *mac, int type) {
  assert(type == ESP_MAC_WIFI_STA);
  if (mac_error) {
    return mac_error;
  }
  memcpy(mac, factory_mac, 6);
  return ESP_OK;
}

esp_err_t nvs_open(const char *name, nvs_open_mode_t mode,
                   nvs_handle_t *handle) {
  assert(strcmp(name, "airplay") == 0);
  if (open_error) {
    return open_error;
  }
  if (!namespace_exists && mode == NVS_READONLY) {
    return ESP_ERR_NVS_NOT_FOUND;
  }
  namespace_exists = true;
  *handle = mode == NVS_READONLY ? 1 : 2;
  strcpy(pending, persisted);
  pending_key = has_key;
  return ESP_OK;
}

void nvs_close(nvs_handle_t handle) {
  assert(handle == 1 || handle == 2);
}

esp_err_t nvs_get_str(nvs_handle_t handle, const char *key, char *value,
                      size_t *length) {
  assert(handle == 1);
  assert(strcmp(key, "hostname") == 0);
  if (read_error) {
    return read_error;
  }
  if (!has_key) {
    return ESP_ERR_NVS_NOT_FOUND;
  }
  if (*length <= strlen(persisted)) {
    *length = strlen(persisted) + 1;
    return ESP_ERR_NVS_INVALID_LENGTH;
  }
  strcpy(value, persisted);
  *length = strlen(persisted) + 1;
  return ESP_OK;
}

esp_err_t nvs_set_str(nvs_handle_t handle, const char *key, const char *value) {
  assert(handle == 2);
  assert(strcmp(key, "hostname") == 0);
  ++writes;
  if (write_error) {
    return write_error;
  }
  strcpy(pending, value);
  pending_key = true;
  return ESP_OK;
}

esp_err_t nvs_erase_key(nvs_handle_t handle, const char *key) {
  assert(handle == 2);
  assert(strcmp(key, "hostname") == 0);
  ++erases;
  if (erase_error) {
    return erase_error;
  }
  if (!pending_key) {
    return ESP_ERR_NVS_NOT_FOUND;
  }
  pending_key = false;
  pending[0] = '\0';
  return ESP_OK;
}

esp_err_t nvs_commit(nvs_handle_t handle) {
  assert(handle == 2);
  ++commits;
  if (commit_error) {
    return commit_error;
  }
  strcpy(persisted, pending);
  has_key = pending_key;
  return ESP_OK;
}

esp_err_t mdns_hostname_get(char *hostname) {
  if (!actual_mdns[0]) {
    return ESP_ERR_INVALID_STATE;
  }
  strcpy(hostname, actual_mdns);
  return ESP_OK;
}

static void boot(void) {
  /* Model a CPU restart: volatile state disappears, NVS remains. */
  memset(s_boot_hostname, 0, sizeof(s_boot_hostname));
  assert(hostname_init() == ESP_OK);
  strcpy(actual_mdns, hostname_get_boot());
}

static void check_default_and_validation(void) {
  char out[HOSTNAME_MAX_LEN + 1];
  assert(hostname_get_default(out, sizeof(out)) == ESP_OK);
  assert(strcmp(out, "anyplay-cube-0ab0") == 0);
  assert(hostname_format_default("dspbox-pro", factory_mac, out, sizeof(out)) ==
         ESP_OK);
  assert(strcmp(out, "dspbox-pro-0ab0") == 0);
  const uint8_t zero_suffix[6] = {1, 2, 3, 4, 0, 1};
  assert(hostname_format_default("anyplay-cube", zero_suffix, out,
                                 sizeof(out)) == ESP_OK);
  assert(strcmp(out, "anyplay-cube-0001") == 0);
  assert(hostname_format_default("a-product-name-that-is-much-too-long",
                                 factory_mac, out,
                                 sizeof(out)) == ESP_ERR_INVALID_ARG);
  assert(hostname_format_default("", factory_mac, out, sizeof(out)) ==
         ESP_ERR_INVALID_ARG);
  const char *invalid[] = {"",         "-speaker",
                           "speaker-", "a.local",
                           "a b",      "a/b",
                           "a_b",      "a\nb",
                           "音箱",     "http://a",
                           "a:80",     " a",
                           "a ",       "01234567890123456789012345678901"};
  for (size_t i = 0; i < sizeof(invalid) / sizeof(invalid[0]); ++i) {
    assert(hostname_set(invalid[i]) == ESP_ERR_INVALID_ARG);
  }
  assert(hostname_normalize(NULL, out, sizeof(out)) == ESP_ERR_INVALID_ARG);
  assert(hostname_normalize("ok", NULL, sizeof(out)) == ESP_ERR_INVALID_ARG);
  assert(hostname_normalize("ok", out, 2) == ESP_ERR_INVALID_ARG);
  assert(hostname_normalize("0123456789012345678901234567890", out,
                            sizeof(out)) == ESP_OK);
  assert(strlen(out) == HOSTNAME_MAX_LEN);
  assert(hostname_normalize("Office-SPEAKER-2", out, sizeof(out)) == ESP_OK);
  assert(strcmp(out, "office-speaker-2") == 0);
  assert(writes == 0 && erases == 0 && commits == 0);
}

static void check_persistence_and_restarts(void) {
  hostname_status_t status;
  namespace_exists = false;
  boot();
  assert(hostname_get_status(&status) == ESP_OK);
  assert(strcmp(status.default_hostname, "anyplay-cube-0ab0") == 0);
  assert(strcmp(status.configured_hostname, status.default_hostname) == 0);
  assert(strcmp(status.active_hostname, status.default_hostname) == 0);
  assert(!status.restart_required && status.mdns_available &&
         !status.hostname_conflict);
  assert(hostname_set("Listening-ROOM") == ESP_OK);
  assert(hostname_get_status(&status) == ESP_OK);
  assert(strcmp(status.configured_hostname, "listening-room") == 0);
  assert(strcmp(status.active_hostname, status.default_hostname) == 0);
  assert(status.restart_required && !status.hostname_conflict);
  /* Reinitialising Wi-Fi must not apply a saved hostname early. */
  assert(hostname_init() == ESP_OK);
  assert(strcmp(hostname_get_boot(), "anyplay-cube-0ab0") == 0);
  boot();
  assert(hostname_get_status(&status) == ESP_OK);
  assert(strcmp(status.active_hostname, "listening-room") == 0);
  assert(!status.restart_required);
  /* mDNS collision names are runtime state, not a user configuration edit. */
  strcpy(actual_mdns, "listening-room-2");
  assert(hostname_get_status(&status) == ESP_OK);
  assert(status.hostname_conflict && !status.restart_required);
  assert(strcmp(status.configured_hostname, "listening-room") == 0);
  assert(strcmp(status.active_hostname, "listening-room-2") == 0);
  actual_mdns[0] = '\0';
  assert(hostname_get_status(&status) == ESP_OK);
  assert(!status.mdns_available && !status.active_hostname[0]);
  assert(hostname_reset() == ESP_OK);
  assert(!has_key);
  assert(hostname_get_status(&status) == ESP_OK && status.restart_required);
  boot();
  assert(hostname_get_status(&status) == ESP_OK && !status.restart_required);
  assert(strcmp(status.active_hostname, status.default_hostname) == 0);
  assert(hostname_set("different-name") == ESP_OK);
  assert(hostname_set("ANYPLAY-CUBE-0AB0") == ESP_OK);
  assert(!has_key);
  assert(hostname_reset() == ESP_OK);
  assert(strcmp(saved_airplay_name, "Living Room") == 0);
  assert(strcmp(saved_wifi_ssid, "Network") == 0);
}

static void check_failures(void) {
  hostname_status_t status;
  assert(hostname_set("stable-name") == ESP_OK);
  boot();
  open_error = ESP_FAIL;
  assert(hostname_set("new-name") == ESP_FAIL);
  assert(hostname_reset() == ESP_FAIL);
  assert(hostname_get_status(&status) == ESP_FAIL);
  open_error = ESP_OK;
  read_error = ESP_FAIL;
  assert(hostname_get_status(&status) == ESP_FAIL);
  read_error = ESP_OK;
  write_error = ESP_FAIL;
  assert(hostname_set("new-name") == ESP_FAIL);
  assert(strcmp(persisted, "stable-name") == 0);
  write_error = ESP_OK;
  commit_error = ESP_FAIL;
  assert(hostname_set("new-name") == ESP_FAIL);
  assert(strcmp(persisted, "stable-name") == 0);
  assert(hostname_reset() == ESP_FAIL);
  assert(has_key && strcmp(persisted, "stable-name") == 0);
  commit_error = ESP_OK;
  erase_error = ESP_FAIL;
  assert(hostname_reset() == ESP_FAIL);
  erase_error = ESP_OK;
  assert(hostname_get_status(&status) == ESP_OK && !status.restart_required);
  mac_error = ESP_FAIL;
  assert(hostname_set("new-name") == ESP_FAIL);
  assert(hostname_get_status(&status) == ESP_FAIL);
  mac_error = ESP_OK;
  /* Corrupt saved data never becomes a truncated or invalid network name. */
  strcpy(persisted, "name-that-is-longer-than-the-entire-supported-hostname");
  assert(hostname_get_status(&status) == ESP_OK);
  assert(strcmp(status.configured_hostname, status.default_hostname) == 0);
  assert(strcmp(persisted,
                "name-that-is-longer-than-the-entire-supported-hostname") == 0);
  strcpy(persisted, "invalid.name");
  assert(hostname_get_status(&status) == ESP_OK);
  assert(strcmp(status.configured_hostname, status.default_hostname) == 0);
  assert(hostname_reset() == ESP_OK);
  /* A boot-time NVS error retains a usable default and remains observable. */
  s_boot_hostname[0] = '\0';
  open_error = ESP_FAIL;
  assert(hostname_init() == ESP_FAIL);
  assert(strcmp(hostname_get_boot(), "anyplay-cube-0ab0") == 0);
  open_error = ESP_OK;
}

int main(void) {
  check_default_and_validation();
  check_persistence_and_restarts();
  check_failures();
  puts("Hostname checks passed: identity, validation, NVS failures, restart "
       "and mDNS state");
  return 0;
}
