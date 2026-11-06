#include "esp_log.h"
#include "esp_mac.h"
#include "mdns.h"
#include <stdio.h>
#include <string.h>

#include "hap.h"
#include "mdns_airplay.h"
#include "rtsp_handlers.h"
#include "wifi.h"
#include "settings.h"
#include "hostname.h"
#include "airplay_identity.h"

static const char *TAG = "mdns_airplay";
static bool s_network_mdns_ready;
static bool s_http_service_ready;
#ifndef CONFIG_AIRPLAY_FORCE_V1
static bool s_airplay_service_ready;
#endif
static bool s_raop_service_ready;

static void instance_name_copy(char *out, size_t size, const char *source) {
  size_t length = strlen(source), count = length < size - 1 ? length : size - 1;
  while (count && count < length &&
         (((const unsigned char *)source)[count] & 0xc0) == 0x80)
    --count;
  memcpy(out, source, count);
  out[count] = 0;
}

// Feature flags are defined in rtsp_handlers.h (shared with /info handler)

// Protocol version
#ifdef CONFIG_AIRPLAY_FORCE_V1
#define AIRPLAY_PROTOCOL_VERSION "1"
#else
#define AIRPLAY_PROTOCOL_VERSION "2"
#endif
#define AIRPLAY_SOURCE_VERSION "377.40.00"

// Flags: 0x4 = audio receiver
#define AIRPLAY_FLAGS "0x4"

// Metadata types advertised in the "md" txt record:
//   0 = text (track title/artist/album), 1 = artwork (cover art images),
//   2 = progress.
// When artwork is disabled, drop "1" so senders do not transmit cover art
// (which can stall the audio pipeline and cause drop-outs on realtime
// streams) while still sending text and progress metadata.
#ifdef CONFIG_ENABLE_AIRPLAY_ARTWORK
#define AIRPLAY_METADATA_TYPES "0,1,2"
#else
#define AIRPLAY_METADATA_TYPES "0,2"
#endif

esp_err_t mdns_network_init(uint16_t http_port) {
  if (!s_network_mdns_ready) {
    const char *hostname = hostname_get_boot();
    if (!hostname[0]) {
      ESP_LOGE(TAG, "No valid hostname available for mDNS");
      return ESP_ERR_INVALID_STATE;
    }
    esp_err_t err = mdns_init();
    if (err != ESP_OK) {
      ESP_LOGE(TAG, "Failed to initialize mDNS: %s", esp_err_to_name(err));
      return err;
    }
    err = mdns_hostname_set(hostname);
    if (err != ESP_OK) {
      ESP_LOGE(TAG, "Failed to set mDNS hostname '%s': %s", hostname,
               esp_err_to_name(err));
      mdns_free();
      return err;
    }
    s_network_mdns_ready = true;
    ESP_LOGI(TAG, "mDNS hostname: %s.local", hostname);
  }
  if (!s_http_service_ready) {
    char device_name[65];
    settings_get_device_name(device_name, sizeof(device_name));
    char instance[64];
    instance_name_copy(instance, sizeof(instance), device_name);
    mdns_txt_item_t http_txt[] = {{"path", "/"}, {"product", PRODUCT_ID}};
    esp_err_t err =
        mdns_service_add(instance, "_http", "_tcp", http_port, http_txt,
                         sizeof(http_txt) / sizeof(http_txt[0]));
    if (err != ESP_OK) {
      ESP_LOGE(TAG, "Failed to add _http._tcp service: %s",
               esp_err_to_name(err));
      return err;
    }
    s_http_service_ready = true;
  }
  return ESP_OK;
}

void mdns_airplay_init(void) {
  if (!s_network_mdns_ready) {
    ESP_LOGE(TAG, "mDNS unavailable; cannot advertise AirPlay services");
    return;
  }
  char mac_str[18];
  char device_id[18];
  char features_str[32];
  char service_name[64];
  char pk_str[65]; // 32 bytes = 64 hex chars + null
  char device_name[65];

  // AirPlay's user-facing name stays UTF-8 and is independent of the stable
  // network hostname used by the product label and DHCP.
  if (airplay_identity_get_name(device_name, sizeof(device_name)) != ESP_OK)
    settings_get_device_name(device_name, sizeof(device_name));
#ifndef CONFIG_AIRPLAY_FORCE_V1
  char instance[64];
  instance_name_copy(instance, sizeof(instance), device_name);
#endif

  // Get MAC address
  wifi_get_mac_str(mac_str, sizeof(mac_str));
  strncpy(device_id, mac_str, sizeof(device_id));

  // Get real Ed25519 public key from HAP module
  const uint8_t *pk = hap_get_public_key();
  for (int i = 0; i < 32; i++) {
    snprintf(pk_str + (size_t)i * 2, 3, "%02x", pk[i]);
  }

  // Format features as "hi,lo" hex string
  snprintf(features_str, sizeof(features_str), "0x%X,0x%X", AIRPLAY_FEATURES_LO,
           AIRPLAY_FEATURES_HI);

  // Create service name for RAOP: <mac>@<name>
  uint8_t mac[6];
  esp_read_mac(mac, ESP_MAC_WIFI_STA);
  snprintf(service_name, sizeof(service_name), "%02X%02X%02X%02X%02X%02X@",
           mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
  instance_name_copy(service_name + 13, sizeof(service_name) - 13, device_name);

#ifndef CONFIG_AIRPLAY_FORCE_V1
  // ========================================
  // _airplay._tcp service (port 7000)
  // Only registered for AirPlay 2 mode
  // ========================================
  mdns_txt_item_t airplay_txt[] = {
      {"deviceid", device_id},
      {"features", features_str},
      {"flags", AIRPLAY_FLAGS},
      {"model", airplay_identity_get_model()},
      {"pk", pk_str},
      {"pi", "00000000-0000-0000-0000-000000000000"}, // Pairing identity UUID
      {"srcvers", AIRPLAY_SOURCE_VERSION},
      {"vv", AIRPLAY_PROTOCOL_VERSION},
      {"acl", "0"},
  };

  esp_err_t err =
      mdns_service_add(instance, "_airplay", "_tcp", 7000, airplay_txt,
                       sizeof(airplay_txt) / sizeof(airplay_txt[0]));
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "Failed to add _airplay._tcp service: %s",
             esp_err_to_name(err));
  } else {
    s_airplay_service_ready = true;
  }
#endif

  // ========================================
  // _raop._tcp service (port 7000)
  // RAOP = Remote Audio Output Protocol
  // Service name format: <MAC>@<DeviceName>
  // ========================================
#ifdef CONFIG_AIRPLAY_FORCE_V1
  // AirPlay v1 (classic RAOP): match squeezelite-esp32 txt record format.
  // No features, no pk, no HAP pairing — just classic RAOP fields.
  mdns_txt_item_t raop_txt[] = {
      {"am", airplay_identity_get_model()},
      {"tp", "UDP"},                  // Transport protocol
      {"sm", "false"},                // Sharing mode
      {"sv", "false"},                // Server version (unused)
      {"ek", "1"},                    // Encryption key available
      {"et", "0,1"},                  // Encryption types: none, RSA
      {"md", AIRPLAY_METADATA_TYPES}, // Metadata types
      {"cn", "0,1"},                  // Audio codecs: PCM, ALAC
      {"ch", "2"},                    // Channels
      {"ss", "16"},                   // Sample size (bits)
      {"sr", "44100"},                // Sample rate
      {"vn", "3"},                    // Version number
      {"txtvers", "1"},               // TXT record version
  };
#else
  // Dual-mode: include et=1 (RSA) so RAOP-only clients (TuneBlade, AirMusic,
  // shairtunes2, etc.) accept the advertisement, while keeping et=3,5 for
  // AirPlay 2 FairPlay/MFi-SAP. ek=1 advertises that an RSA-encrypted key
  // can be supplied via SDP rsaaeskey: at ANNOUNCE time.
  mdns_txt_item_t raop_txt[] = {
      {"am", airplay_identity_get_model()},
      {"cn", "0,1,2,3"},              // Audio codecs: PCM, ALAC, AAC, AAC-ELD
      {"da", "true"},                 // Digest auth
      {"ek", "1"},                    // Encryption key available (RSA)
      {"et", "0,1,3,5"},              // Encryption types
      {"ft", features_str},           // Features (same as airplay)
      {"md", AIRPLAY_METADATA_TYPES}, // Metadata types
      {"pk", pk_str},                 // Public key
      {"sf", AIRPLAY_FLAGS},          // Status flags
      {"tp", "UDP"},                  // Transport protocol
      {"vn", "65537"},                // Version number
      {"vs", AIRPLAY_SOURCE_VERSION},
      {"vv", AIRPLAY_PROTOCOL_VERSION},
  };
#endif

  esp_err_t err_raop =
      mdns_service_add(service_name, "_raop", "_tcp", 7000, raop_txt,
                       sizeof(raop_txt) / sizeof(raop_txt[0]));
  if (err_raop != ESP_OK) {
    ESP_LOGE(TAG, "Failed to add _raop._tcp service: %s",
             esp_err_to_name(err_raop));
  } else {
    s_raop_service_ready = true;
  }
}

esp_err_t mdns_airplay_update_name(const char *device_name) {
  return mdns_airplay_update_identity(device_name, device_name,
                                      airplay_identity_get_model());
}

esp_err_t mdns_airplay_update_identity(const char *base_name,
                                       const char *airplay_name,
                                       const char *model) {
  if (!base_name || !base_name[0] || !airplay_name || !airplay_name[0] ||
      !model || !model[0])
    return ESP_ERR_INVALID_ARG;
  if (!s_network_mdns_ready || !s_raop_service_ready || !s_http_service_ready)
    return ESP_ERR_INVALID_STATE;
  /* A DNS-SD instance is one label. Reserve the RAOP MAC@ prefix and never
   * split a UTF-8 code point when the saved friendly name is longer. */
  char instance[64], raop[64], http_instance[64];
  instance_name_copy(instance, sizeof(instance), airplay_name);
  instance_name_copy(http_instance, sizeof(http_instance), base_name);
  uint8_t mac[6];
  esp_err_t err = esp_read_mac(mac, ESP_MAC_WIFI_STA);
  if (err != ESP_OK)
    return err;
  snprintf(raop, sizeof(raop), "%02X%02X%02X%02X%02X%02X@", mac[0], mac[1],
           mac[2], mac[3], mac[4], mac[5]);
  instance_name_copy(raop + 13, sizeof(raop) - 13, airplay_name);
  err = mdns_service_txt_item_set("_raop", "_tcp", "am", model);
  if (err == ESP_OK)
    err = mdns_service_instance_name_set("_raop", "_tcp", raop);
#ifndef CONFIG_AIRPLAY_FORCE_V1
  if (!s_airplay_service_ready)
    return ESP_ERR_INVALID_STATE;
  if (err == ESP_OK)
    err = mdns_service_txt_item_set("_airplay", "_tcp", "model", model);
  if (err == ESP_OK)
    err = mdns_service_instance_name_set("_airplay", "_tcp", instance);
#endif
  if (err == ESP_OK)
    err = mdns_service_instance_name_set("_http", "_tcp", http_instance);
  return err;
}
