#include "software_eq_api.h"
#include "software_eq.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

static const char *const types[] = {"peak", "low_shelf", "high_shelf",
                                    "high_pass", "low_pass"};
static const char *const presets[] = {"custom", "original", "bass",
                                      "treble", "vocal",    "soft"};

static const cJSON *field(const cJSON *json, const char *name) {
  return cJSON_GetObjectItemCaseSensitive(json, name);
}

static const char *text_field(const cJSON *json, const char *name) {
  const cJSON *value = field(json, name);
  return cJSON_IsString(value) ? value->valuestring : NULL;
}

static int choice(const char *text, const char *const *names, unsigned count) {
  for (unsigned i = 0; text && i < count; ++i)
    if (!strcmp(text, names[i]))
      return (int)i;
  return -1;
}

static bool integer(const cJSON *json, uint32_t *value) {
  if (!cJSON_IsNumber(json) || !isfinite(json->valuedouble) ||
      json->valuedouble < 0 || json->valuedouble > UINT32_MAX ||
      floor(json->valuedouble) != json->valuedouble)
    return false;
  *value = (uint32_t)json->valuedouble;
  return true;
}

static bool parse_config(const cJSON *json, software_eq_config_t *config) {
  if (!cJSON_IsObject(json) || cJSON_GetArraySize(json) != 3)
    return false;
  int preset = choice(text_field(json, "preset"), presets, SOFTWARE_EQ_PRESETS);
  const char *mode = text_field(json, "mode");
  const cJSON *bands = field(json, "bands");
  if (preset < 0 || !mode ||
      (strcmp(mode, "standard") && strcmp(mode, "advanced")) ||
      !cJSON_IsArray(bands) || cJSON_GetArraySize(bands) != SOFTWARE_EQ_BANDS)
    return false;
  memset(config, 0, sizeof(*config));
  config->preset = (uint8_t)preset;
  config->advanced = !strcmp(mode, "advanced");
  for (unsigned i = 0; i < SOFTWARE_EQ_BANDS; ++i) {
    const cJSON *band = cJSON_GetArrayItem(bands, (int)i);
    const cJSON *enabled = field(band, "enabled");
    const cJSON *frequency = field(band, "frequency_hz");
    const cJSON *q = field(band, "q"), *gain = field(band, "gain_db");
    int type = choice(text_field(band, "type"), types, 5);
    if (!cJSON_IsObject(band) || cJSON_GetArraySize(band) != 5 || type < 0 ||
        !cJSON_IsBool(enabled) || !cJSON_IsNumber(frequency) ||
        !cJSON_IsNumber(q) || !cJSON_IsNumber(gain))
      return false;
    /* Validate the JSON doubles before narrowing to float. Values just outside
     * a boundary or half-dB step must not become valid through rounding. */
    if (!isfinite(frequency->valuedouble) || frequency->valuedouble < 20 ||
        frequency->valuedouble > 20000 || !isfinite(q->valuedouble) ||
        q->valuedouble < .1 || q->valuedouble > 10 ||
        !isfinite(gain->valuedouble) || gain->valuedouble < -12 ||
        gain->valuedouble > 12 ||
        floor(gain->valuedouble * 2) != gain->valuedouble * 2)
      return false;
    config->bands[i] = (software_eq_band_t){
        cJSON_IsTrue(enabled), (uint8_t)type, (float)frequency->valuedouble,
        (float)q->valuedouble, (float)gain->valuedouble};
  }
  return software_eq_validate(config);
}

static cJSON *bands_json(const software_eq_band_t *bands) {
  cJSON *array = cJSON_CreateArray();
  if (!array)
    return NULL;
  for (unsigned i = 0; i < SOFTWARE_EQ_BANDS; ++i) {
    cJSON *band = cJSON_CreateObject();
    if (!band || !cJSON_AddBoolToObject(band, "enabled", bands[i].enabled) ||
        !cJSON_AddStringToObject(band, "type", types[bands[i].type]) ||
        !cJSON_AddNumberToObject(band, "frequency_hz", bands[i].frequency_hz) ||
        !cJSON_AddNumberToObject(band, "q", bands[i].q) ||
        !cJSON_AddNumberToObject(band, "gain_db", bands[i].gain_db) ||
        !cJSON_AddItemToArray(array, band)) {
      cJSON_Delete(band);
      cJSON_Delete(array);
      return NULL;
    }
  }
  return array;
}

static cJSON *config_json(const software_eq_config_t *config) {
  cJSON *json = cJSON_CreateObject(), *bands = bands_json(config->bands);
  if (!json || !bands ||
      !cJSON_AddStringToObject(json, "preset", presets[config->preset]) ||
      !cJSON_AddStringToObject(json, "mode",
                               config->advanced ? "advanced" : "standard") ||
      !cJSON_AddItemToObject(json, "bands", bands)) {
    cJSON_Delete(bands);
    cJSON_Delete(json);
    return NULL;
  }
  return json;
}

static cJSON *timing_json(const software_eq_timing_t *timing) {
  cJSON *json = cJSON_CreateObject();
  double values[SOFTWARE_EQ_TIMING_BINS];
  for (unsigned i = 0; i < SOFTWARE_EQ_TIMING_BINS; ++i)
    values[i] = timing->histogram[i];
  cJSON *histogram = cJSON_CreateDoubleArray(values, SOFTWARE_EQ_TIMING_BINS);
  if (!json || !histogram ||
      !cJSON_AddNumberToObject(json, "blocks", timing->blocks) ||
      !cJSON_AddNumberToObject(json, "max_us", timing->max_us) ||
      !cJSON_AddNumberToObject(json, "max_us_per_128_frames",
                               timing->max_us_per_128_frames) ||
      !cJSON_AddItemToObject(json, "histogram", histogram)) {
    cJSON_Delete(histogram);
    cJSON_Delete(json);
    return NULL;
  }
  return json;
}

cJSON *software_eq_api_status(void) {
  software_eq_status_t status;
  if (software_eq_get_status(&status) != ESP_OK)
    return NULL;
  cJSON *json = cJSON_CreateObject();
  if (!json)
    return NULL;
  cJSON_AddBoolToObject(json, "success", true);
  cJSON_AddNumberToObject(json, "schema", 1);
  cJSON_AddNumberToObject(json, "revision", status.revision);
  cJSON_AddItemToObject(json, "config", config_json(&status.config));
  cJSON_AddItemToObject(json, "saved", config_json(&status.saved));
  cJSON_AddItemToObject(json, "custom_bands", bands_json(status.custom));
  cJSON_AddNumberToObject(json, "sample_rate", status.design.sample_rate);
  cJSON_AddNumberToObject(json, "headroom_db", status.design.headroom_db);
  cJSON_AddNumberToObject(json, "generation", status.generation);
  cJSON_AddNumberToObject(json, "applied_generation",
                          status.applied_generation);
  cJSON_AddBoolToObject(json, "storage_error", status.storage_error);
  cJSON_AddNumberToObject(json, "limited_frames", status.limited_frames);
  cJSON_AddNumberToObject(json, "invalid_samples", status.invalid_samples);
  cJSON *timing = cJSON_AddObjectToObject(json, "timing");
  cJSON_AddStringToObject(timing, "unit", "us_per_128_stereo_frames");
  cJSON_AddItemToObject(timing, "steady", timing_json(&status.steady_timing));
  cJSON_AddItemToObject(timing, "crossfade",
                        timing_json(&status.crossfade_timing));
  cJSON *preview = cJSON_AddObjectToObject(json, "preview");
  cJSON_AddBoolToObject(preview, "active", status.preview);
  cJSON_AddNumberToObject(preview, "remaining_ms", status.remaining_ms);
  cJSON_AddNumberToObject(preview, "sequence", status.preview_sequence);
  cJSON_AddStringToObject(preview, "client_id", status.preview_client);
  cJSON *coefficients = cJSON_AddArrayToObject(json, "coefficients");
  for (unsigned i = 0; i < SOFTWARE_EQ_BANDS; ++i) {
    const software_eq_coeff_t *c = &status.design.coefficients[i];
    float values[] = {c->b0, c->b1, c->b2, c->a1, c->a2};
    cJSON_AddItemToArray(coefficients, cJSON_CreateFloatArray(values, 5));
  }
  if (!field(json, "config") || !field(json, "saved") ||
      !field(json, "custom_bands") || !preview || !coefficients ||
      cJSON_GetArraySize(coefficients) != SOFTWARE_EQ_BANDS || !timing ||
      !field(timing, "steady") || !field(timing, "crossfade")) {
    cJSON_Delete(json);
    return NULL;
  }
  return json;
}

static esp_err_t reply(httpd_req_t *req, const char *status, cJSON *json) {
  char *body = json ? cJSON_PrintUnformatted(json) : NULL;
  cJSON_Delete(json);
  if (!body) {
    httpd_resp_send_500(req);
    return ESP_ERR_NO_MEM;
  }
  httpd_resp_set_status(req, status);
  httpd_resp_set_type(req, "application/json");
  httpd_resp_set_hdr(req, "Cache-Control", "no-store");
  esp_err_t err = httpd_resp_send(req, body, HTTPD_RESP_USE_STRLEN);
  free(body);
  return err;
}

static esp_err_t error_reply(httpd_req_t *req, esp_err_t err) {
  cJSON *json = cJSON_CreateObject();
  cJSON_AddBoolToObject(json, "success", false);
  cJSON_AddStringToObject(json, "error",
                          err == SOFTWARE_EQ_CONFLICT  ? "conflict"
                          : err == ESP_ERR_INVALID_ARG ? "invalid_config"
                                                       : "storage_unavailable");
  return reply(req,
               err == SOFTWARE_EQ_CONFLICT  ? "409 Conflict"
               : err == ESP_ERR_INVALID_ARG ? "400 Bad Request"
                                            : "500 Internal Server Error",
               json);
}

esp_err_t software_eq_api_get_handler(httpd_req_t *req) {
  cJSON *json = software_eq_api_status();
  if (!json)
    return error_reply(req, ESP_ERR_INVALID_STATE);
  cJSON *array = cJSON_AddArrayToObject(json, "presets");
  for (unsigned i = 1; i < SOFTWARE_EQ_PRESETS; ++i) {
    software_eq_config_t config;
    software_eq_preset(i, &config);
    cJSON *item = config_json(&config);
    if (!item || !cJSON_AddItemToArray(array, item)) {
      cJSON_Delete(item);
      cJSON_Delete(json);
      return error_reply(req, ESP_ERR_NO_MEM);
    }
  }
  return reply(req, "200 OK", json);
}

esp_err_t software_eq_api_post_handler(httpd_req_t *req) {
  /* A full 15-band config fits well below 8 KiB. Never parse a partial body. */
  if (!req->content_len || req->content_len > 8192) {
    error_reply(req, ESP_ERR_INVALID_ARG);
    return ESP_FAIL;
  }
  char *body = malloc(req->content_len + 1);
  if (!body)
    return error_reply(req, ESP_ERR_NO_MEM);
  size_t received = 0;
  unsigned timeouts = 0;
  while (received < req->content_len) {
    int count =
        httpd_req_recv(req, body + received, req->content_len - received);
    if (count == HTTPD_SOCK_ERR_TIMEOUT && ++timeouts <= 2)
      continue;
    if (count <= 0) {
      free(body);
      error_reply(req, ESP_ERR_INVALID_ARG);
      return ESP_FAIL;
    }
    received += (size_t)count;
  }
  body[received] = 0;
  cJSON *json = memchr(body, 0, received) || strstr(body, "\\u0000")
                    ? NULL
                    : cJSON_ParseWithLengthOpts(body, received + 1, NULL, true);
  free(body);
  if (!cJSON_IsObject(json)) {
    cJSON_Delete(json);
    return error_reply(req, ESP_ERR_INVALID_ARG);
  }
  const char *action = text_field(json, "action"),
             *token = text_field(json, "token");
  esp_err_t err = ESP_ERR_INVALID_ARG;
  char acquired[17] = {0};
  uint32_t value;
  int count = cJSON_GetArraySize(json);
  if (action && !strcmp(action, "acquire") && count == 3 &&
      integer(field(json, "base_revision"), &value)) {
    err = software_eq_acquire(text_field(json, "client_id"), value, acquired);
  } else if (action && token && count == 2 && !strcmp(action, "heartbeat")) {
    err = software_eq_heartbeat(token);
  } else if (action && token && count == 2 && !strcmp(action, "cancel")) {
    err = software_eq_cancel(token);
  } else if (action && token && count == 4 &&
             (!strcmp(action, "preview") || !strcmp(action, "save")) &&
             integer(field(json, "sequence"), &value)) {
    software_eq_config_t config;
    if (parse_config(field(json, "config"), &config))
      err = !strcmp(action, "save")
                ? software_eq_save(token, value, &config)
                : software_eq_preview(token, value, &config);
  }
  cJSON_Delete(json);
  if (err != ESP_OK)
    return error_reply(req, err);
  cJSON *response = software_eq_api_status();
  if (response && acquired[0])
    cJSON_AddStringToObject(response, "token", acquired);
  return reply(req, "200 OK", response);
}
