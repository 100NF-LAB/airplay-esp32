#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct {
  uint8_t interface_number;
  uint8_t alternate;
  uint32_t sample_rate;
} usb_pcm_format_t;

/* Parse untrusted descriptors before opening a stream. The supported subset
 * deliberately excludes async/feedback endpoints, hubs and UAC2. */
static inline bool usb_pcm_select_rate(const uint8_t *bytes, size_t length,
                                       uint8_t wanted, uint32_t requested_rate,
                                       usb_pcm_format_t *out) {
  if (!bytes || !out || length < 9 || bytes[1] != 2 || bytes[0] < 9)
    return false;
  size_t total = bytes[2] | ((size_t)bytes[3] << 8);
  if (total > length || total < 9)
    return false;
  bool uac1 = false, target = false, format = false, endpoint = false,
       general = false;
  bool blocked = false, first_match = false;
  uint8_t subclass = 0, alternate = 0;
  uint32_t rate = 0, best = 0;
  for (size_t pos = 0; pos <= total;) {
    bool end = pos == total;
    uint8_t size = end ? 0 : bytes[pos];
    if (!end && (size < 2 || size > total - pos))
      return false;
    const uint8_t *d = bytes + pos;
    if (end || d[1] == 4) {
      /* The UAC driver's start API chooses the FIRST matching format/rate.
       * It cannot select a later safe alternate over an earlier async one. */
      if (target && format && rate && !first_match) {
        first_match = true;
        if (general && endpoint && !blocked) {
          best = rate;
          *out = (usb_pcm_format_t){wanted, alternate, rate};
        }
      }
      if (end)
        break;
      if (size < 9 || d[5] == 9)
        return false;
      subclass = d[5] == 1 ? d[6] : 0;
      target = d[2] == wanted && subclass == 2 && d[3] != 0;
      alternate = d[3];
      format = endpoint = blocked = general = false;
      rate = 0;
    } else if (d[1] == 0x24 && size >= 3) {
      if (subclass == 1 && d[2] == 1) {
        if (size < 8 || d[3] != 0 || d[4] != 1)
          return false;
        uac1 = true;
      } else if (target && d[2] == 1) {
        /* AS_GENERAL wFormatTag must be PCM. */
        if (size < 7 || d[5] != 1 || d[6] != 0)
          blocked = true;
        else
          general = true;
      } else if (target && d[2] == 2) {
        if (size < 8 || d[3] != 1 || d[4] != 2 || d[5] != 2 || d[6] != 16) {
          blocked = true;
        } else {
          unsigned count = d[7];
          if ((!count && size < 14) || (count && size < 8U + count * 3U))
            return false;
          if (!count) {
            uint32_t low =
                d[8] | ((uint32_t)d[9] << 8) | ((uint32_t)d[10] << 16);
            uint32_t high =
                d[11] | ((uint32_t)d[12] << 8) | ((uint32_t)d[13] << 16);
            rate = low <= requested_rate && high >= requested_rate
                       ? requested_rate
                       : 0;
          } else {
            for (unsigned i = 0; i < count; ++i) {
              const uint8_t *f = d + 8 + 3 * i;
              uint32_t hz =
                  f[0] | ((uint32_t)f[1] << 8) | ((uint32_t)f[2] << 16);
              if (hz == requested_rate)
                rate = hz;
            }
          }
          format = true;
        }
      }
    } else if (target && d[1] == 5) {
      if (size < 7)
        return false;
      unsigned sync = (d[3] >> 2) & 3U;
      unsigned usage = (d[3] >> 4) & 3U;
      unsigned packet = d[4] | ((unsigned)d[5] << 8);
      if ((d[2] & 0x80) || (d[3] & 3U) != 1 || usage ||
          (sync != 2 && sync != 3) || d[6] != 1 || (size >= 9 && d[8]) ||
          packet < ((rate + 999) / 1000) * 4)
        blocked = true;
      else
        endpoint = true;
    }
    pos += size;
  }
  return uac1 && best != 0;
}

static inline bool usb_pcm_select(const uint8_t *bytes, size_t length,
                                  uint8_t wanted, usb_pcm_format_t *out) {
  return usb_pcm_select_rate(bytes, length, wanted, 44100, out) ||
         usb_pcm_select_rate(bytes, length, wanted, 48000, out);
}

typedef enum {
  ROUTE_IDLE,
  ROUTE_FADE_OUT,
  ROUTE_STOP_OLD
} output_route_phase_t;
typedef struct {
  bool usb;
  bool transitioning;
  bool target_usb;
  output_route_phase_t phase;
  bool quiet_observed;
  uint64_t quiet_ms;
  uint64_t started_ms;
  uint64_t retry_ms;
} output_route_policy_t;

/* The old route remains selected through the fade and the confirmed-stop
 * drain guard. Neither USB low-water callbacks nor a stop request proves that
 * queued samples have stopped; the owner supplies the completed stop state. */
static inline bool output_route_policy_step(output_route_policy_t *p,
                                            bool want_usb, bool gain_zero,
                                            bool old_stopped, uint64_t now) {
  bool before = p->usb;
  want_usb = want_usb && now >= p->retry_ms;
  if (p->phase == ROUTE_IDLE && want_usb != p->usb) {
    p->target_usb = want_usb;
    p->started_ms = now;
    p->phase = ROUTE_FADE_OUT;
    p->transitioning = true;
  }
  if (p->phase == ROUTE_FADE_OUT) {
    if (want_usb == p->usb) {
      p->phase = ROUTE_IDLE;
      p->transitioning = false;
    } else if (gain_zero || now - p->started_ms >= 500) {
      if (!gain_zero) {
        /* A broken audio owner cannot hold a handover forever. Stop the old
         * endpoint and fall back only after its confirmed-stop/drain barrier.
         */
        p->target_usb = false;
        p->retry_ms = now + 30000;
      }
      p->phase = ROUTE_STOP_OLD;
      p->quiet_observed = false;
    }
  }
  if (p->phase == ROUTE_STOP_OLD) {
    /* USB becoming unavailable is expected while stopping old USB. */
    if (!p->usb && !want_usb)
      p->target_usb = false;
    if (old_stopped) {
      if (!p->quiet_observed) {
        p->quiet_ms = now;
        p->quiet_observed = true;
      }
      if (now - p->quiet_ms >= 120) {
        p->usb = p->target_usb;
        p->phase = ROUTE_IDLE;
        p->transitioning = false;
      }
    } else {
      p->quiet_observed = false;
    }
    /* A failed BT stop can cancel safely: no USB PCM has been submitted.
     * A failed USB stop MUST remain muted until the host confirms quiescence.
     */
    if (p->phase != ROUTE_IDLE && now - p->started_ms >= 3000 && !p->usb) {
      p->phase = ROUTE_IDLE;
      p->transitioning = false;
      p->retry_ms = now + 30000;
    }
  }
  return before != p->usb;
}
