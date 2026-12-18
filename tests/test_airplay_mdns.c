#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "sdkconfig.h"
#include "../main/network/mdns_airplay.c"

static char http_name[64], airplay_name[64], raop_name[64];
static char airplay_model[32], raop_model[32], hostname[32];
static unsigned hostname_sets, updates;
static int fail_update;
static const char *friendly = "\xf0\x9f\xaa\xab Room";
static const char *appearance = "AudioAccessory5,1";
const esp_app_desc_t *esp_app_get_description(void) {
  static const esp_app_desc_t app = {.version = "0.1.0"};
  return &app;
}
bool settings_airplay_v1(void) {
#ifdef CONFIG_AIRPLAY_FORCE_V1
  return true;
#else
  return false;
#endif
}
uint16_t airplay_rtsp_port(void) {
  return settings_airplay_v1() ? 5000 : 7000;
}
uint64_t airplay_features(void) {
  return UINT64_C(0x567800001234);
}
const char *esp_err_to_name(esp_err_t err) {
  (void)err;
  return "TEST";
}
const char *hostname_get_boot(void) {
  return "anyplay-cube-1234";
}
esp_err_t mdns_init(void) {
  return ESP_OK;
}
void mdns_free(void) {
}
esp_err_t mdns_hostname_set(const char *name) {
  ++hostname_sets;
  strcpy(hostname, name);
  return ESP_OK;
}
const uint8_t *hap_get_public_key(void) {
  static uint8_t key[32];
  return key;
}
void wifi_get_mac_str(char *out, size_t size) {
  assert(size >= 18);
  strcpy(out, "AA:BB:CC:DD:12:34");
}
esp_err_t esp_read_mac(uint8_t *mac, int type) {
  assert(type == ESP_MAC_WIFI_STA);
  const uint8_t value[] = {0xaa, 0xbb, 0xcc, 0xdd, 0x12, 0x34};
  memcpy(mac, value, sizeof(value));
  return ESP_OK;
}
esp_err_t settings_get_device_name(char *out, size_t size) {
  assert(size >= 5);
  strcpy(out, "Room");
  return ESP_OK;
}
esp_err_t airplay_identity_get_name(char *out, size_t size) {
  assert(size > strlen(friendly));
  strcpy(out, friendly);
  return ESP_OK;
}
const char *airplay_identity_get_model(void) {
  return appearance;
}
esp_err_t mdns_service_add(const char *name, const char *service,
                           const char *proto, uint16_t port,
                           mdns_txt_item_t *txt, size_t count) {
  (void)proto;
  assert(port == (!strcmp(service, "_http") ? 80 : airplay_rtsp_port()));
  char *destination = !strcmp(service, "_http")      ? http_name
                      : !strcmp(service, "_airplay") ? airplay_name
                                                     : raop_name;
  assert(strlen(name) <= 63);
  strcpy(destination, name);
  for (size_t i = 0; i < count; ++i) {
    if (!strcmp(txt[i].key, "model"))
      strcpy(airplay_model, txt[i].value);
    if (!strcmp(txt[i].key, "am"))
      strcpy(raop_model, txt[i].value);
  }
  return ESP_OK;
}
esp_err_t mdns_service_instance_name_set(const char *service, const char *proto,
                                         const char *name) {
  (void)proto;
  ++updates;
  if (fail_update && updates == (unsigned)fail_update)
    return ESP_FAIL;
  char *destination = !strcmp(service, "_http")      ? http_name
                      : !strcmp(service, "_airplay") ? airplay_name
                                                     : raop_name;
  assert(strlen(name) <= 63);
  strcpy(destination, name);
  return ESP_OK;
}
esp_err_t mdns_service_txt_item_set(const char *service, const char *proto,
                                    const char *key, const char *value) {
  (void)proto;
  ++updates;
  if (fail_update && updates == (unsigned)fail_update)
    return ESP_FAIL;
  assert(!strcmp(key, !strcmp(service, "_airplay") ? "model" : "am"));
  strcpy(!strcmp(service, "_airplay") ? airplay_model : raop_model, value);
  return ESP_OK;
}
int main(void) {
  assert(mdns_airplay_update_identity("Room", friendly, appearance) ==
         ESP_ERR_INVALID_STATE);
  assert(mdns_network_init(80) == ESP_OK);
  mdns_airplay_init();
  assert(!strcmp(http_name, "Room"));
  assert(!strcmp(raop_name, "AABBCCDD1234@\xf0\x9f\xaa\xab Room"));
  assert(!strcmp(raop_model, appearance));
#ifndef CONFIG_AIRPLAY_FORCE_V1
  assert(!strcmp(airplay_name, friendly) && !strcmp(airplay_model, appearance));
#else
  assert(!airplay_name[0] && !airplay_model[0]);
#endif
  appearance = "Macmini9,1";
  assert(mdns_airplay_update_identity("New Room", friendly, appearance) ==
         ESP_OK);
  assert(!strcmp(http_name, "New Room") && !strcmp(raop_model, appearance));
#ifndef CONFIG_AIRPLAY_FORCE_V1
  assert(!strcmp(airplay_model, appearance));
#endif
  assert(hostname_sets == 1 && !strcmp(hostname, "anyplay-cube-1234"));
  fail_update = updates + 2;
  assert(mdns_airplay_update_identity("Other", "Other", "AppleTV14,1") ==
         ESP_FAIL);
  fail_update = 0;
  assert(mdns_airplay_update_identity("Other", "Other", "AppleTV14,1") ==
         ESP_OK);
  assert(!strcmp(http_name, "Other") && !strcmp(raop_model, "AppleTV14,1"));
  assert(hostname_sets == 1);
  puts("AirPlay mDNS: initial and live model/name, HTTP base, hostname and "
       "retry passed");
  return 0;
}
