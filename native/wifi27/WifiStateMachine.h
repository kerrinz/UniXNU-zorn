// SPDX-License-Identifier: BSD-2-Clause-Patent
// Unified Wi-Fi control-plane state machine for WifiNet.cpp (Round 1 standardization).
//
// Design:
// - Pure, lock-agnostic state transitions with zero OS dependencies (freestanding C/C++17,
//   host-tested under ASan/UBSan by package/tests/wifi_state_machine_host.cpp).
// - Orthogonal Radio / Scan / Link states plus monotonic generation tokens (power_gen,
//   scan_gen, assoc_gen) so late asynchronous completions (hardware scan-done, cached-scan
//   timer, join completion, link-lost) from an older generation are deterministically dropped.
// - Every transition produces a WifiActions descriptor so the caller (WifiNet.cpp) releases
//   its short state lock before invoking thread_call_*, kev_post_msg, ifnet_*, or nw_wifi_*.
#ifndef FUXI_WIFI_STATE_MACHINE_H
#define FUXI_WIFI_STATE_MACHINE_H

#include <stddef.h>
#include <stdint.h>
#include <string.h>
#ifndef __cplusplus
#include <stdbool.h>
#endif
#include "WifiScanPolicy.h"

#ifdef __cplusplus
extern "C" {
#endif

// Orthogonal radio, scan, and association/link states.
enum WifiRadioState {
  WIFI_RADIO_OFF = 0,
  WIFI_RADIO_POWERING_ON = 1,
  WIFI_RADIO_ON = 2,
  WIFI_RADIO_POWERING_OFF = 3,
};

enum WifiScanState {
  WIFI_SCAN_IDLE = 0,
  WIFI_SCAN_CACHED = 1,
  WIFI_SCAN_ON_AIR = 2,
};

enum WifiLinkState {
  WIFI_LINK_IDLE = 0,
  WIFI_LINK_JOINING = 1,
  WIFI_LINK_CONNECTED = 2,
  WIFI_LINK_DISCONNECTING = 3,
};

// Apple80211 association result values (kept in sync with WifiNet.cpp).
enum WifiAssocCode {
  WIFI_ASSOC_PENDING = 0,
  WIFI_ASSOC_OK = 1,
  WIFI_ASSOC_FAILED = 2,
  WIFI_ASSOC_TIMEOUT = 9,
  WIFI_ASSOC_BAD_KEY = 21,
};

// Side effects returned by pure state transitions (executed after releasing the state lock).
enum WifiActionBits {
  WIFI_ACT_NONE = 0u,
  WIFI_ACT_CANCEL_CACHED_TIMER = 1u << 0,
  WIFI_ACT_SCHED_CACHED_TIMER = 1u << 1,
  WIFI_ACT_POST_POWER = 1u << 2,
  WIFI_ACT_POST_SCAN_DONE = 1u << 3,
  WIFI_ACT_POST_LINK_UP = 1u << 4,       // BSD link ON + SSID/BSSID/link-metrics events
  WIFI_ACT_POST_LINK_DOWN = 1u << 5,     // BSD link OFF + kEvLinkChanged(down) + SSID/BSSID
  WIFI_ACT_POST_IF_LINK_DOWN = 1u << 6,  // BSD link OFF only (idle power-off or failed join)
  WIFI_ACT_POST_ASSOC_DONE = 1u << 7,
  WIFI_ACT_POST_LINK_METRICS = 1u << 8,
};

struct WifiActions {
  uint32_t bits;
  uint32_t cached_delay_ms;
  uint64_t cached_token;
  int32_t assoc_result;
  bool assoc_modern;
  bool link_down_involuntary;
  int32_t link_down_reason;
  int32_t link_down_rssi_dbm;
  int32_t link_rssi_dbm;
};

#define FUXI_WIFI_SCAN_COOLDOWN_MS 80u
#define FUXI_WIFI_SLEEP_IDLE_SCAN_MS 30000u
#define FUXI_WIFI_PASSIVE_BG_COOLDOWN_MS 8000u

struct WifiControlState {
  enum WifiRadioState radio;
  enum WifiScanState scan;
  enum WifiLinkState link;

  uint32_t power_gen;
  uint32_t scan_gen;
  uint32_t assoc_gen;
  uint32_t active_scan_power_gen;
  uint32_t active_assoc_power_gen;

  uint64_t cached_token;
  uint32_t scan_cursor;
  uint32_t results_shown;
  uint64_t cache_cleared_ms;
  uint64_t link_up_ms;
  uint64_t scan_started_ms;
  uint64_t join_started_ms;
  uint64_t last_hw_scan_done_ms;
  struct sheng_wifi_air air;

  int32_t assoc_result;
  int32_t last_rssi_dbm;
  uint32_t auth_lower;
  uint32_t auth_upper;
  uint32_t last_auth_lower;
  uint32_t last_auth_upper;
  bool assoc_modern;
  bool join_pending;
  bool keyed;
  bool allow_auto_reconnect;
  bool user_controlled;
  bool keep_join;
  bool display_asleep;

  // Diagnostics / telemetry counters.
  uint32_t transitions_power;
  uint32_t transitions_scan;
  uint32_t transitions_link;
  uint32_t stale_scan_dropped;
  uint32_t stale_assoc_dropped;
  uint32_t stale_link_dropped;
  uint32_t scan_timeouts;
  uint32_t join_timeouts;
  uint32_t scan_cooldown_waits;
  uint32_t sleep_scans_suppressed;
};

static inline void wifi_actions_clear(struct WifiActions *act) {
  memset(act, 0, sizeof(*act));
}

static inline uint64_t wifi_sm_make_token(uint32_t power_gen, uint32_t scan_gen) {
  return ((uint64_t)power_gen << 32) | (uint64_t)scan_gen;
}

static inline void wifi_sm_init(struct WifiControlState *s, bool keep_join) {
  memset(s, 0, sizeof(*s));
  s->radio = WIFI_RADIO_ON;
  s->scan = WIFI_SCAN_IDLE;
  s->link = WIFI_LINK_IDLE;
  s->power_gen = 1u;
  s->assoc_result = WIFI_ASSOC_PENDING;
  s->last_rssi_dbm = -95;
  s->keep_join = keep_join;
}

static inline bool wifi_sm_radio_reported_on(const struct WifiControlState *s, bool raw_sta_off) {
  return (s->radio == WIFI_RADIO_ON || s->radio == WIFI_RADIO_POWERING_ON) && !raw_sta_off;
}

static inline bool wifi_sm_link_visible(const struct WifiControlState *s) {
  if (s->radio != WIFI_RADIO_ON) return false;
  return s->link == WIFI_LINK_JOINING || s->link == WIFI_LINK_CONNECTED || s->keep_join;
}

static inline bool wifi_sm_power_is_noop(const struct WifiControlState *s, bool want_on, bool raw_sta_off) {
  return want_on ? (s->radio == WIFI_RADIO_ON && !raw_sta_off) : (s->radio == WIFI_RADIO_OFF && raw_sta_off);
}

// Effective Apple80211 kState value (0=INIT, 1=SCAN, 2=AUTH, 3=ASSOC, 4=RUN).
static inline uint32_t wifi_sm_effective_apple_state(const struct WifiControlState *s, uint32_t raw_apple_state) {
  if (s->radio != WIFI_RADIO_ON || s->link == WIFI_LINK_DISCONNECTING) return 0u;
  if (s->link == WIFI_LINK_CONNECTED) return 4u;
  if (s->link == WIFI_LINK_JOINING) {
    return (raw_apple_state >= 2u && raw_apple_state <= 4u) ? raw_apple_state : 2u;
  }
  if (s->scan == WIFI_SCAN_ON_AIR || s->scan == WIFI_SCAN_CACHED) return 1u;
  return raw_apple_state <= 4u ? raw_apple_state : 0u;
}

// Negotiated Apple80211 kAuthType (lower, upper); returns 0/0 when radio is off or disconnected.
static inline void wifi_sm_auth_type(const struct WifiControlState *s, uint32_t *lower, uint32_t *upper) {
  if (s->radio != WIFI_RADIO_ON || (s->link != WIFI_LINK_JOINING && s->link != WIFI_LINK_CONNECTED)) {
    if (lower) *lower = 0u;
    if (upper) *upper = 0u;
    return;
  }
  if (lower) *lower = s->auth_lower ? s->auth_lower : 1u;
  if (upper) *upper = s->auth_upper;
}

static inline void wifi_sm_set_display_power(struct WifiControlState *s, bool on) {
  s->display_asleep = !on;
}

// Minimum cooldown remaining (ms) before issuing another hardware on-air scan to WCN7850.
static inline uint32_t wifi_sm_scan_cooldown_ms(const struct WifiControlState *s, uint64_t now_ms, uint32_t min_gap_ms) {
  if (!s->last_hw_scan_done_ms || now_ms < s->last_hw_scan_done_ms) return 0u;
  const uint64_t elapsed = now_ms - s->last_hw_scan_done_ms;
  return elapsed >= min_gap_ms ? 0u : (uint32_t)(min_gap_ms - elapsed);
}

static inline bool wifi_sm_is_bss_stale(const struct WifiControlState *s, uint32_t age_ms, uint64_t now_ms) {
  if (sheng_wifi_held_stale(age_ms)) return true;
  if (s->cache_cleared_ms && now_ms >= s->cache_cleared_ms && age_ms > (now_ms - s->cache_cleared_ms) + 50u) {
    return true;
  }
  return false;
}

// Begin a serialized radio power transition (OFF or ON).
static inline void wifi_sm_power_begin(struct WifiControlState *s, bool want_on, bool raw_sta_active,
                                       uint64_t now_ms, struct WifiActions *act, bool *need_disconnect) {
  wifi_actions_clear(act);
  if (need_disconnect) *need_disconnect = false;

  s->user_controlled = true;
  s->power_gen++;
  s->transitions_power++;
  s->scan_cursor = 0;
  s->scan_started_ms = 0;
  s->join_started_ms = 0;
  s->last_hw_scan_done_ms = 0;
  s->auth_lower = 0;
  s->auth_upper = 0;
  s->last_auth_lower = 0;
  s->last_auth_upper = 0;
  s->allow_auto_reconnect = false;
  memset(&s->air, 0, sizeof(s->air));
  s->cache_cleared_ms = now_ms;

  const bool had_scan = (s->scan != WIFI_SCAN_IDLE);
  if (s->scan == WIFI_SCAN_CACHED) {
    act->bits |= WIFI_ACT_CANCEL_CACHED_TIMER;
  }
  if (had_scan) {
    s->scan = WIFI_SCAN_IDLE;
    s->scan_gen++;
    s->cached_token = 0;
    s->transitions_scan++;
  }

  if (!want_on) {
    s->radio = WIFI_RADIO_POWERING_OFF;
    if (had_scan) {
      act->bits |= WIFI_ACT_POST_SCAN_DONE;
    }
    const bool active_link = (s->link == WIFI_LINK_JOINING || s->link == WIFI_LINK_CONNECTED ||
                              s->link == WIFI_LINK_DISCONNECTING || raw_sta_active || s->join_pending);
    if (active_link && !s->keep_join) {
      const bool was_pending = s->join_pending;
      s->join_pending = false;
      s->link = WIFI_LINK_DISCONNECTING;
      s->link_up_ms = 0;
      s->assoc_gen++;
      s->assoc_result = WIFI_ASSOC_FAILED;
      s->transitions_link++;
      act->bits |= WIFI_ACT_POST_LINK_DOWN;
      act->link_down_involuntary = false;
      act->link_down_reason = 0;
      act->link_down_rssi_dbm = s->last_rssi_dbm < 0 ? s->last_rssi_dbm : -95;
      s->last_rssi_dbm = -95;
      if (was_pending) {
        act->bits |= WIFI_ACT_POST_ASSOC_DONE;
        act->assoc_result = WIFI_ASSOC_FAILED;
        act->assoc_modern = s->assoc_modern;
      }
      if (need_disconnect) *need_disconnect = true;
    } else {
      s->link = WIFI_LINK_IDLE;
      s->link_up_ms = 0;
      s->last_rssi_dbm = -95;
      act->bits |= WIFI_ACT_POST_IF_LINK_DOWN;
    }
  } else {
    s->radio = WIFI_RADIO_POWERING_ON;
    s->link = WIFI_LINK_IDLE;
    s->link_up_ms = 0;
    s->join_pending = false;
  }
}

// Complete a serialized radio power transition after firmware/vdev settle.
static inline void wifi_sm_power_finish(struct WifiControlState *s, bool want_on, struct WifiActions *act) {
  wifi_actions_clear(act);
  if (want_on) {
    s->radio = WIFI_RADIO_ON;
    s->link = WIFI_LINK_IDLE;
    s->link_up_ms = 0;
  } else {
    s->radio = WIFI_RADIO_OFF;
    s->link = WIFI_LINK_IDLE;
    s->link_up_ms = 0;
    s->join_pending = false;
  }
  act->bits |= WIFI_ACT_POST_POWER;
}

// Begin a serialized scan request. Returns 0 on success, -1 if radio is off (ENETDOWN),
// or -2 if a disconnect teardown is in progress (EBUSY).
static inline int wifi_sm_scan_begin_ex(struct WifiControlState *s, bool cached_only, bool directed_ssid,
                                        bool passive_background, bool raw_sta_joining, bool raw_sta_up,
                                        bool has_fresh_bss, const uint32_t *mhz, size_t mhz_count,
                                        uint64_t now_ms, struct WifiActions *act,
                                        bool *go_on_air, bool *merged_on_air) {
  wifi_actions_clear(act);
  if (go_on_air) *go_on_air = false;
  if (merged_on_air) *merged_on_air = false;

  if (s->radio != WIFI_RADIO_ON) return -1;
  if (s->link == WIFI_LINK_DISCONNECTING) return -2;

  if (cached_only) {
    if (s->scan == WIFI_SCAN_ON_AIR) {
      s->scan_cursor = 0;
      return 0;
    }
    s->scan = WIFI_SCAN_CACHED;
    s->scan_gen++;
    s->active_scan_power_gen = s->power_gen;
    s->cached_token = wifi_sm_make_token(s->power_gen, s->scan_gen);
    s->scan_cursor = 0;
    s->scan_started_ms = 0;
    s->results_shown = 24u;
    s->transitions_scan++;
    act->bits |= WIFI_ACT_CANCEL_CACHED_TIMER | WIFI_ACT_SCHED_CACHED_TIMER;
    act->cached_delay_ms = 20u;
    act->cached_token = s->cached_token;
    return 0;
  }

  if (!raw_sta_up) {
    s->link_up_ms = 0;
  } else if (!s->link_up_ms) {
    s->link_up_ms = now_ms;
  }

  enum sheng_wifi_link link_kind = ShengWifiLinkNone;
  if (s->link == WIFI_LINK_CONNECTED || raw_sta_up) link_kind = ShengWifiLinkUp;
  else if (s->link == WIFI_LINK_JOINING || raw_sta_joining) link_kind = ShengWifiLinkJoining;

  // Display sleep background scan suppression: while the screen is off and the caller is not
  // probing a specific SSID, serve from fresh cache when connected (or rate-limit idle scans).
  bool sleep_suppress = false;
  if (s->display_asleep && !directed_ssid && has_fresh_bss) {
    if (link_kind == ShengWifiLinkUp) {
      sleep_suppress = true;
    } else if (link_kind == ShengWifiLinkNone && s->last_hw_scan_done_ms && now_ms >= s->last_hw_scan_done_ms &&
               (now_ms - s->last_hw_scan_done_ms) < FUXI_WIFI_SLEEP_IDLE_SCAN_MS) {
      sleep_suppress = true;
    }
  }

  // Passive background scans (type 2, e.g. locationd/settlement observer) while disconnected
  // must not fire back-to-back 10 s on-air scans right behind an active scan and block UserJoin.
  const bool passive_recent =
      (passive_background && !directed_ssid && link_kind == ShengWifiLinkNone && has_fresh_bss &&
       s->last_hw_scan_done_ms && now_ms >= s->last_hw_scan_done_ms &&
       (now_ms - s->last_hw_scan_done_ms) < FUXI_WIFI_PASSIVE_BG_COOLDOWN_MS);

  const uint64_t link_age_ms = (link_kind == ShengWifiLinkUp && now_ms >= s->link_up_ms) ? (now_ms - s->link_up_ms) : 0u;
  if (sleep_suppress || passive_recent ||
      !sheng_wifi_scan_on_air(&s->air, link_kind, link_age_ms, has_fresh_bss, mhz, mhz_count, now_ms)) {
    if (sleep_suppress) s->sleep_scans_suppressed++;
    s->scan = WIFI_SCAN_CACHED;
    s->scan_gen++;
    s->active_scan_power_gen = s->power_gen;
    s->cached_token = wifi_sm_make_token(s->power_gen, s->scan_gen);
    s->scan_cursor = 0;
    s->scan_started_ms = 0;
    s->results_shown = 24u;
    s->transitions_scan++;
    act->bits |= WIFI_ACT_CANCEL_CACHED_TIMER | WIFI_ACT_SCHED_CACHED_TIMER;
    act->cached_delay_ms = 350u;
    act->cached_token = s->cached_token;
    return 0;
  }

  if (s->scan == WIFI_SCAN_CACHED) {
    act->bits |= WIFI_ACT_CANCEL_CACHED_TIMER;
    s->cached_token = 0;
  }
  const bool merged = (s->scan == WIFI_SCAN_ON_AIR);
  s->scan = WIFI_SCAN_ON_AIR;
  s->scan_gen++;
  s->active_scan_power_gen = s->power_gen;
  s->scan_cursor = 0;
  if (!merged || !s->scan_started_ms) s->scan_started_ms = now_ms;
  s->results_shown = (link_kind == ShengWifiLinkNone) ? 0u : 24u;
  s->transitions_scan++;
  if (go_on_air) *go_on_air = true;
  if (merged_on_air) *merged_on_air = merged;
  return 0;
}

static inline int wifi_sm_scan_begin(struct WifiControlState *s, bool cached_only, bool directed_ssid,
                                     bool raw_sta_joining, bool raw_sta_up, bool has_fresh_bss,
                                     const uint32_t *mhz, size_t mhz_count, uint64_t now_ms,
                                     struct WifiActions *act, bool *go_on_air, bool *merged_on_air) {
  return wifi_sm_scan_begin_ex(s, cached_only, directed_ssid, false, raw_sta_joining, raw_sta_up,
                               has_fresh_bss, mhz, mhz_count, now_ms, act, go_on_air, merged_on_air);
}

// Record the synchronous result of nw_wifi_scan_frequencies().
static inline void wifi_sm_scan_on_air_result_ex(struct WifiControlState *s, int module_err, bool merged,
                                                 const uint32_t *mhz, size_t mhz_count, uint64_t now_ms,
                                                 bool mark_air) {
  if (module_err) {
    if (!merged && s->scan == WIFI_SCAN_ON_AIR) {
      s->scan = WIFI_SCAN_IDLE;
      s->scan_gen++;
      s->scan_started_ms = 0;
    }
    return;
  }
  if (!merged && mark_air) {
    sheng_wifi_air_mark(&s->air, mhz, mhz_count, now_ms);
  }
}

static inline void wifi_sm_scan_on_air_result(struct WifiControlState *s, int module_err, bool merged,
                                              const uint32_t *mhz, size_t mhz_count, uint64_t now_ms) {
  wifi_sm_scan_on_air_result_ex(s, module_err, merged, mhz, mhz_count, now_ms, true);
}

// Asynchronous cached-scan timer fired with its scheduled token.
static inline void wifi_sm_on_cached_scan_timer(struct WifiControlState *s, uint64_t token, struct WifiActions *act) {
  wifi_actions_clear(act);
  if (s->radio != WIFI_RADIO_ON || s->scan != WIFI_SCAN_CACHED || s->cached_token != token || token == 0) {
    s->stale_scan_dropped++;
    return;
  }
  s->scan = WIFI_SCAN_IDLE;
  s->cached_token = 0;
  s->scan_cursor = 0;
  s->transitions_scan++;
  act->bits |= WIFI_ACT_POST_SCAN_DONE;
}

// Asynchronous hardware scan-done callback from Ath12kWifi / WifiProbe.
static inline void wifi_sm_on_hw_scan_done(struct WifiControlState *s, uint64_t now_ms, struct WifiActions *act) {
  wifi_actions_clear(act);
  if (s->radio != WIFI_RADIO_ON) {
    if (s->scan == WIFI_SCAN_ON_AIR) {
      s->scan = WIFI_SCAN_IDLE;
      s->scan_started_ms = 0;
    }
    s->stale_scan_dropped++;
    return;
  }
  if (s->scan != WIFI_SCAN_ON_AIR || s->active_scan_power_gen != s->power_gen) {
    s->stale_scan_dropped++;
    return;
  }
  s->scan = WIFI_SCAN_IDLE;
  s->scan_cursor = 0;
  s->scan_started_ms = 0;
  s->last_hw_scan_done_ms = now_ms;
  s->transitions_scan++;
  act->bits |= WIFI_ACT_POST_SCAN_DONE;
}

// Serialized kAbortScan request.
static inline void wifi_sm_abort_scan(struct WifiControlState *s, struct WifiActions *act) {
  wifi_actions_clear(act);
  if (s->scan == WIFI_SCAN_CACHED) {
    s->scan = WIFI_SCAN_IDLE;
    s->scan_gen++;
    s->cached_token = 0;
    s->scan_cursor = 0;
    s->transitions_scan++;
    act->bits |= WIFI_ACT_CANCEL_CACHED_TIMER | WIFI_ACT_POST_SCAN_DONE;
  } else if (s->scan == WIFI_SCAN_ON_AIR) {
    // Release wifid from waiting on an in-flight background scan immediately; any late hardware
    // scan-done is dropped by wifi_sm_on_hw_scan_done() because scan != WIFI_SCAN_ON_AIR.
    s->scan = WIFI_SCAN_IDLE;
    s->scan_gen++;
    s->scan_started_ms = 0;
    s->scan_cursor = 0;
    s->transitions_scan++;
    act->bits |= WIFI_ACT_POST_SCAN_DONE;
  }
}

// Serialized kScanCacheClear request.
static inline void wifi_sm_clear_cache(struct WifiControlState *s, uint64_t now_ms) {
  s->cache_cleared_ms = now_ms;
  s->scan_cursor = 0;
}

// Begin a serialized explicit disconnect (kDisassociate, kDeauth, or pre-join switch drain).
static inline uint32_t wifi_sm_disconnect_begin(struct WifiControlState *s, struct WifiActions *act, bool *proceed) {
  wifi_actions_clear(act);
  if (s->keep_join) {
    if (proceed) *proceed = false;
    return s->assoc_gen;
  }
  if (proceed) *proceed = true;
  const bool was_pending = s->join_pending;
  s->join_pending = false;
  s->user_controlled = true;
  s->link = WIFI_LINK_DISCONNECTING;
  s->link_up_ms = 0;
  s->join_started_ms = 0;
  s->auth_lower = 0;
  s->auth_upper = 0;
  s->last_auth_lower = 0;
  s->last_auth_upper = 0;
  s->allow_auto_reconnect = false;
  s->assoc_gen++;
  s->assoc_result = WIFI_ASSOC_FAILED;
  s->transitions_link++;
  act->bits |= WIFI_ACT_POST_LINK_DOWN;
  act->link_down_involuntary = false;
  act->link_down_reason = 0;
  act->link_down_rssi_dbm = s->last_rssi_dbm < 0 ? s->last_rssi_dbm : -95;
  s->last_rssi_dbm = -95;
  if (was_pending) {
    act->bits |= WIFI_ACT_POST_ASSOC_DONE;
    act->assoc_result = WIFI_ASSOC_FAILED;
    act->assoc_modern = s->assoc_modern;
  }
  return s->assoc_gen;
}

// Finish disconnect teardown once the lower station is below NW_STA_AUTH.
static inline void wifi_sm_disconnect_finish(struct WifiControlState *s, uint32_t expected_assoc_gen) {
  if (s->link == WIFI_LINK_DISCONNECTING && s->assoc_gen == expected_assoc_gen) {
    s->link = WIFI_LINK_IDLE;
  }
}

// Begin a serialized association request (after any active link has drained).
// Returns 0 on success, -1 if radio is not ON.
static inline int wifi_sm_join_begin(struct WifiControlState *s, bool modern, bool keyed,
                                     uint32_t auth_lower, uint32_t auth_upper,
                                     bool user_initiated, uint64_t now_ms,
                                     struct WifiActions *act, uint32_t *out_assoc_gen) {
  wifi_actions_clear(act);
  if (s->radio != WIFI_RADIO_ON) return -1;

  if (s->scan == WIFI_SCAN_CACHED) {
    s->scan = WIFI_SCAN_IDLE;
    s->scan_gen++;
    s->cached_token = 0;
    s->transitions_scan++;
    act->bits |= WIFI_ACT_CANCEL_CACHED_TIMER | WIFI_ACT_POST_SCAN_DONE;
  }

  s->link = WIFI_LINK_JOINING;
  s->assoc_gen++;
  s->active_assoc_power_gen = s->power_gen;
  s->assoc_result = WIFI_ASSOC_PENDING;
  s->last_rssi_dbm = -95;
  s->auth_lower = auth_lower ? auth_lower : 1u;
  s->auth_upper = auth_upper ? auth_upper : (keyed ? 0x10u : 0u);
  s->last_auth_lower = 0;
  s->last_auth_upper = 0;
  s->allow_auto_reconnect = false;
  s->assoc_modern = modern;
  s->join_pending = user_initiated;
  s->keyed = keyed;
  if (user_initiated) s->user_controlled = true;
  s->link_up_ms = 0;
  s->join_started_ms = now_ms;
  s->transitions_link++;
  if (out_assoc_gen) *out_assoc_gen = s->assoc_gen;
  return 0;
}

// Roll back if nw_wifi_connect() immediately refused the join.
static inline void wifi_sm_join_submit_failed(struct WifiControlState *s, uint32_t expected_assoc_gen) {
  if (s->link == WIFI_LINK_JOINING && s->assoc_gen == expected_assoc_gen) {
    s->link = WIFI_LINK_IDLE;
    s->assoc_result = WIFI_ASSOC_FAILED;
    s->join_pending = false;
    s->join_started_ms = 0;
    s->auth_lower = 0;
    s->auth_upper = 0;
  }
}

// Asynchronous join completion callback from Ath12kWifi / WifiProbe.
static inline void wifi_sm_on_connect_done(struct WifiControlState *s, enum WifiAssocCode code, bool raw_sta_up,
                                           int32_t rssi_dbm, uint64_t now_ms, struct WifiActions *act) {
  wifi_actions_clear(act);
  if (s->radio != WIFI_RADIO_ON || s->link == WIFI_LINK_DISCONNECTING ||
      s->active_assoc_power_gen != s->power_gen) {
    s->stale_assoc_dropped++;
    return;
  }
  const bool auto_reconnect =
      (s->link == WIFI_LINK_IDLE && s->allow_auto_reconnect && code == WIFI_ASSOC_OK && raw_sta_up);
  if (s->link != WIFI_LINK_JOINING && !s->keep_join && !auto_reconnect) {
    s->stale_assoc_dropped++;
    return;
  }
  if (code == WIFI_ASSOC_OK && !raw_sta_up) {
    s->stale_assoc_dropped++;
    return;
  }

  s->assoc_result = code;
  const bool was_pending = s->join_pending;
  s->join_pending = false;
  s->join_started_ms = 0;
  if (code == WIFI_ASSOC_OK) {
    if (auto_reconnect && !s->auth_lower) {
      s->auth_lower = s->last_auth_lower;
      s->auth_upper = s->last_auth_upper;
    }
    s->allow_auto_reconnect = false;
    s->link = WIFI_LINK_CONNECTED;
    s->link_up_ms = now_ms;
    s->transitions_link++;
    const int32_t valid_rssi = rssi_dbm < 0 ? rssi_dbm : (s->last_rssi_dbm < 0 ? s->last_rssi_dbm : -60);
    s->last_rssi_dbm = valid_rssi;
    act->bits |= WIFI_ACT_POST_LINK_UP | WIFI_ACT_POST_LINK_METRICS;
    act->link_rssi_dbm = valid_rssi;
  } else {
    s->allow_auto_reconnect = false;
    s->last_auth_lower = 0;
    s->last_auth_upper = 0;
    s->link = WIFI_LINK_IDLE;
    s->link_up_ms = 0;
    s->auth_lower = 0;
    s->auth_upper = 0;
    s->transitions_link++;
    act->bits |= WIFI_ACT_POST_IF_LINK_DOWN;
  }
  if (was_pending) {
    act->bits |= WIFI_ACT_POST_ASSOC_DONE;
    act->assoc_result = code;
    act->assoc_modern = s->assoc_modern;
  }
}

// Asynchronous involuntary link loss callback from Ath12kWifi / WifiProbe.
static inline void wifi_sm_on_link_lost(struct WifiControlState *s, int32_t reason, struct WifiActions *act) {
  wifi_actions_clear(act);
  if (s->radio != WIFI_RADIO_ON ||
      (s->link != WIFI_LINK_CONNECTED && s->link != WIFI_LINK_JOINING) ||
      s->active_assoc_power_gen != s->power_gen) {
    s->stale_link_dropped++;
    return;
  }
  const bool was_connected = (s->link == WIFI_LINK_CONNECTED);
  const bool was_pending = s->join_pending;
  s->join_pending = false;
  s->link = WIFI_LINK_IDLE;
  s->link_up_ms = 0;
  s->join_started_ms = 0;
  if (was_connected) {
    // Preserve last negotiated auth so wpa_supplicant's automatic reconnect after an
    // involuntary AP deauth (e.g. reason 8) can restore WIFI_LINK_CONNECTED cleanly.
    s->last_auth_lower = s->auth_lower;
    s->last_auth_upper = s->auth_upper;
    s->allow_auto_reconnect = true;
  } else {
    s->last_auth_lower = 0;
    s->last_auth_upper = 0;
    s->allow_auto_reconnect = false;
  }
  s->auth_lower = 0;
  s->auth_upper = 0;
  s->assoc_gen++;
  s->assoc_result = WIFI_ASSOC_FAILED;
  s->transitions_link++;
  act->bits |= WIFI_ACT_POST_LINK_DOWN;
  act->link_down_involuntary = true;
  act->link_down_reason = reason;
  act->link_down_rssi_dbm = s->last_rssi_dbm < 0 ? s->last_rssi_dbm : -95;
  s->last_rssi_dbm = -95;
  if (was_pending) {
    act->bits |= WIFI_ACT_POST_ASSOC_DONE;
    act->assoc_result = WIFI_ASSOC_FAILED;
    act->assoc_modern = s->assoc_modern;
  }
}

// Watchdog for a stuck on-air scan (firmware dropped scan-done).
static inline bool wifi_sm_on_scan_watchdog(struct WifiControlState *s, uint64_t now_ms, uint64_t timeout_ms,
                                            struct WifiActions *act) {
  wifi_actions_clear(act);
  if (s->radio != WIFI_RADIO_ON || s->scan != WIFI_SCAN_ON_AIR || !s->scan_started_ms ||
      now_ms < s->scan_started_ms || (now_ms - s->scan_started_ms) < timeout_ms) {
    return false;
  }
  s->scan = WIFI_SCAN_IDLE;
  s->scan_gen++;
  s->scan_cursor = 0;
  s->scan_started_ms = 0;
  s->last_hw_scan_done_ms = now_ms;
  s->scan_timeouts++;
  s->transitions_scan++;
  act->bits |= WIFI_ACT_POST_SCAN_DONE;
  return true;
}

// Watchdog for a stuck association (firmware dropped connect-done).
static inline bool wifi_sm_on_join_watchdog(struct WifiControlState *s, uint64_t now_ms, uint64_t timeout_ms,
                                            struct WifiActions *act) {
  wifi_actions_clear(act);
  if (s->radio != WIFI_RADIO_ON || s->link != WIFI_LINK_JOINING || !s->join_started_ms ||
      now_ms < s->join_started_ms || (now_ms - s->join_started_ms) < timeout_ms) {
    return false;
  }
  const bool was_pending = s->join_pending;
  s->join_pending = false;
  s->link = WIFI_LINK_IDLE;
  s->link_up_ms = 0;
  s->join_started_ms = 0;
  s->auth_lower = 0;
  s->auth_upper = 0;
  s->last_auth_lower = 0;
  s->last_auth_upper = 0;
  s->allow_auto_reconnect = false;
  s->assoc_gen++;
  s->assoc_result = WIFI_ASSOC_TIMEOUT;
  s->join_timeouts++;
  s->transitions_link++;
  act->bits |= WIFI_ACT_POST_IF_LINK_DOWN;
  if (was_pending) {
    act->bits |= WIFI_ACT_POST_ASSOC_DONE;
    act->assoc_result = WIFI_ASSOC_TIMEOUT;
    act->assoc_modern = s->assoc_modern;
  }
  return true;
}

// Asynchronous RSSI / link metric update callback.
static inline void wifi_sm_on_link_update(struct WifiControlState *s, bool raw_sta_up, int32_t rssi_dbm,
                                          struct WifiActions *act) {
  wifi_actions_clear(act);
  if (s->radio != WIFI_RADIO_ON || s->link != WIFI_LINK_CONNECTED || !raw_sta_up || rssi_dbm >= 0) {
    return;
  }
  s->last_rssi_dbm = rssi_dbm;
  act->bits |= WIFI_ACT_POST_LINK_METRICS;
  act->link_rssi_dbm = rssi_dbm;
}

#ifdef __cplusplus
}
#endif

#endif  // FUXI_WIFI_STATE_MACHINE_H
