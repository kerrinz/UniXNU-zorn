// SPDX-License-Identifier: BSD-2-Clause-Patent
// Standardized Apple80211 protocol helpers for WifiNet.cpp (Wi-Fi Round 2).
//
// Pure, freestanding C11/C++17 helpers (host-tested under ASan/UBSan by
// package/tests/wifi_protocol_host.cpp) covering:
// - Channel table & frequency <-> Apple80211 channel conversion (2.4 GHz ch 1-13 +
//   5 GHz UNII-1/2/3 = 26 channels, fitting within NW_WIFI_SCAN_FREQUENCIES_MAX = 32);
// - PHY mode, auth type, SNR clamping, and 802.11d country -> Apple80211 locale mapping;
// - BSSID deduplication set for consistent kScanResult drain passes.
#ifndef FUXI_WIFI_PROTOCOL_H
#define FUXI_WIFI_PROTOCOL_H

#include <stddef.h>
#include <stdint.h>
#include <string.h>
#ifndef __cplusplus
#include <stdbool.h>
#endif
#include "WifiScan.h"
#include "WifiScanResult.h"

#ifdef __cplusplus
extern "C" {
#endif

// Standard Apple80211 PHY mode bitmask values.
enum WifiApplePhyMode {
  WIFI_PHY_NONE = 0x0u,
  WIFI_PHY_11A  = 0x2u,
  WIFI_PHY_11B  = 0x4u,
  WIFI_PHY_11G  = 0x8u,
  WIFI_PHY_11N  = 0x10u,
  WIFI_PHY_11AC = 0x20u,
  WIFI_PHY_11AX = 0x40u,
  WIFI_PHY_SUPPORTED_MASK = 0x1u | 0x2u | 0x4u | 0x8u | 0x10u | 0x20u | 0x40u,
};

// Standard Apple80211 locale identifiers (APPLE80211_IOC_LOCALE = 28).
enum WifiAppleLocale {
  WIFI_LOCALE_UNKNOWN = 0u,
  WIFI_LOCALE_FCC     = 1u,
  WIFI_LOCALE_ETSI    = 2u,
  WIFI_LOCALE_JAPAN   = 3u,
  WIFI_LOCALE_KOREA   = 4u,
  WIFI_LOCALE_APAC    = 5u,
  WIFI_LOCALE_ROW     = 6u,
};

// 32 supported channels: 2.4 GHz ch 1-13 (13) + 5 GHz UNII-1 ch 36-48 (4) +
// UNII-2 ch 52-64 (4) + UNII-2e ch 100-116,140 (6) + UNII-3 ch 149-165 (5).
// Total 32 == SHENG_WIFI_SCAN_FREQUENCIES, so full-list scans cover all common
// 2.4/5 GHz routers while staying bounded and fast (~1.5-2 s on WCN7850).
#define FUXI_WIFI_SUPPORTED_CHANNEL_COUNT 32u

static inline const uint16_t *wifi_proto_supported_mhz(size_t *count) {
  static const uint16_t kChannels[FUXI_WIFI_SUPPORTED_CHANNEL_COUNT] = {
      // 2.4 GHz channels 1..13 (includes CN/EU channels 12 & 13)
      2412, 2417, 2422, 2427, 2432, 2437, 2442, 2447, 2452, 2457, 2462, 2467, 2472,
      // 5 GHz UNII-1 (36-48) + UNII-2 (52-64) + UNII-2e (100-116, 140) + UNII-3 (149-165)
      5180, 5200, 5220, 5240, 5260, 5280, 5300, 5320,
      5500, 5520, 5540, 5560, 5580, 5700,
      5745, 5765, 5785, 5805, 5825,
  };
  if (count) *count = FUXI_WIFI_SUPPORTED_CHANNEL_COUNT;
  return kChannels;
}

static inline void wifi_proto_fill_channel(struct sheng_wifi_channel *c, uint32_t mhz) {
  c->version = 1u;
  if (mhz >= 5005u && mhz <= 5980u) {
    c->channel = (mhz - 5000u) / 5u;
    c->flags = 0x2u | SHENG_WIFI_CHANNEL_5GHZ;
  } else if (mhz == 2484u) {
    c->channel = 14u;
    c->flags = 0x2u | SHENG_WIFI_CHANNEL_2GHZ;
  } else if (mhz >= 2412u && mhz <= 2472u) {
    c->channel = (mhz - 2407u) / 5u;
    c->flags = 0x2u | SHENG_WIFI_CHANNEL_2GHZ;
  } else {
    c->channel = 0u;
    c->flags = 0u;
  }
}

static inline uint16_t wifi_proto_snr_from_rssi(int32_t rssi_dbm, int32_t noise_dbm) {
  if (rssi_dbm >= 0 || rssi_dbm <= noise_dbm) return 0u;
  const int32_t diff = rssi_dbm - noise_dbm;
  return (uint16_t)(diff > 95 ? 95 : diff);
}

// Parse standard 802.11 HT (45), VHT (191), and HE (255/35) capability IEs from a beacon/probe-response.
static inline uint32_t wifi_proto_detect_ie_phy_caps(const uint8_t *ie, size_t ie_len) {
  if (!ie) return WIFI_PHY_NONE;
  uint32_t caps = WIFI_PHY_NONE;
  for (size_t o = 0; o + 2u <= ie_len; ) {
    const uint8_t id = ie[o];
    const uint8_t len = ie[o + 1u];
    if (o + 2u + len > ie_len) break;
    if (id == 45u && len >= 26u) {
      caps |= WIFI_PHY_11N;
    } else if (id == 191u && len >= 12u) {
      caps |= WIFI_PHY_11AC;
    } else if (id == 255u && len >= 2u && ie[o + 2u] == 35u) {
      caps |= WIFI_PHY_11AX;
    }
    o += 2u + len;
  }
  return caps;
}

static inline uint32_t wifi_proto_active_phy_mode(bool connected, uint32_t freq_mhz, uint32_t tx_rate_100kbps,
                                                  uint32_t ap_phy_caps) {
  if (!connected) return WIFI_PHY_NONE;
  // 802.11ax (Wi-Fi 6): HE capability advertised by AP, or live PHY rate above 2x2 80 MHz 11ac (866.7 Mbps).
  if ((ap_phy_caps & WIFI_PHY_11AX) || tx_rate_100kbps >= 8670u) return WIFI_PHY_11AX;
  if (freq_mhz >= 4900u) {
    if ((ap_phy_caps & WIFI_PHY_11AC) || tx_rate_100kbps >= 1500u) return WIFI_PHY_11AC;
    if ((ap_phy_caps & WIFI_PHY_11N) || tx_rate_100kbps > 540u || ap_phy_caps == WIFI_PHY_NONE) return WIFI_PHY_11N;
    return WIFI_PHY_11A;
  }
  if ((ap_phy_caps & WIFI_PHY_11N) || tx_rate_100kbps > 540u || ap_phy_caps == WIFI_PHY_NONE) return WIFI_PHY_11N;
  return WIFI_PHY_11G;
}

static inline uint64_t wifi_proto_link_baudrate_bps(bool connected, uint32_t tx_rate_100kbps, uint32_t active_phy_mode) {
  if (!connected) return 54000000ull;
  if (tx_rate_100kbps > 0u) return (uint64_t)tx_rate_100kbps * 100000ull;
  switch (active_phy_mode) {
    case WIFI_PHY_11AX: return 1200000000ull;
    case WIFI_PHY_11AC: return 866700000ull;
    case WIFI_PHY_11N:  return 150000000ull;
    default:            return 54000000ull;
  }
}

static inline const char *wifi_proto_phy_name(uint32_t active_phy_mode) {
  switch (active_phy_mode) {
    case WIFI_PHY_11AX: return "11ax";
    case WIFI_PHY_11AC: return "11ac";
    case WIFI_PHY_11N:  return "11n";
    case WIFI_PHY_11G:  return "11g";
    case WIFI_PHY_11A:  return "11a";
    default:            return "none";
  }
}

static inline uint32_t wifi_proto_locale_from_country(const char cc[2]) {
  if (!cc || cc[0] < 'A' || cc[0] > 'Z' || cc[1] < 'A' || cc[1] > 'Z') return WIFI_LOCALE_UNKNOWN;
  if ((cc[0] == 'U' && cc[1] == 'S') || (cc[0] == 'C' && cc[1] == 'A')) return WIFI_LOCALE_FCC;
  if (cc[0] == 'J' && cc[1] == 'P') return WIFI_LOCALE_JAPAN;
  if (cc[0] == 'K' && cc[1] == 'R') return WIFI_LOCALE_KOREA;
  if ((cc[0] == 'C' && cc[1] == 'N') || (cc[0] == 'H' && cc[1] == 'K') ||
      (cc[0] == 'T' && cc[1] == 'W') || (cc[0] == 'S' && cc[1] == 'G') ||
      (cc[0] == 'A' && cc[1] == 'U')) return WIFI_LOCALE_APAC;
  if ((cc[0] == 'G' && cc[1] == 'B') || (cc[0] == 'D' && cc[1] == 'E') ||
      (cc[0] == 'F' && cc[1] == 'R') || (cc[0] == 'E' && cc[1] == 'S') ||
      (cc[0] == 'I' && cc[1] == 'T') || (cc[0] == 'N' && cc[1] == 'L')) return WIFI_LOCALE_ETSI;
  if (cc[0] == 'X' && cc[1] == 'X') return WIFI_LOCALE_UNKNOWN;
  return WIFI_LOCALE_ROW;
}

// Parse an 802.11d Country IE (element id 7) from a beacon/probe-response IE buffer.
// Returns true and writes 2 ASCII uppercase letters + NUL into out_cc on match.
static inline bool wifi_proto_extract_country_ie(const uint8_t *ie, size_t ie_len, char out_cc[3]) {
  if (!ie || !out_cc) return false;
  for (size_t o = 0; o + 2u <= ie_len; ) {
    const uint8_t id = ie[o];
    const uint8_t len = ie[o + 1u];
    if (o + 2u + len > ie_len) break;
    if (id == 7u && len >= 2u &&
        ie[o + 2u] >= 'A' && ie[o + 2u] <= 'Z' &&
        ie[o + 3u] >= 'A' && ie[o + 3u] <= 'Z') {
      out_cc[0] = (char)ie[o + 2u];
      out_cc[1] = (char)ie[o + 3u];
      out_cc[2] = '\0';
      return true;
    }
    o += 2u + len;
  }
  return false;
}

// Synthesize a minimal valid Apple80211 scan_result from live station status when the
// connected AP is no longer in the live scan cache (e.g. after cache clear or eviction).
static inline void wifi_proto_synthesize_current_network(struct sheng_wifi_scan_result *r,
                                                         const uint8_t *ssid, uint8_t ssid_len,
                                                         const uint8_t bssid[6], uint32_t freq_mhz,
                                                         int32_t signal_dbm, bool keyed, uint64_t now_ns,
                                                         uint32_t request_bytes) {
  memset(r, 0, sizeof(*r));
  r->version = 1u;
  wifi_proto_fill_channel(&r->ch, freq_mhz);
  r->noise_known = 1u;
  r->noise = -95;
  r->rssi = (int16_t)(signal_dbm < 0 ? signal_dbm : -60);
  r->snr = (int16_t)wifi_proto_snr_from_rssi(r->rssi, -95);
  r->beacon_interval = 100u;
  r->capability = (uint16_t)(0x0001u | (keyed ? 0x0010u : 0x0000u));  // ESS [+ Privacy]
  if (bssid) memcpy(r->bssid, bssid, 6u);
  const uint8_t sl = ssid && ssid_len <= 32u ? ssid_len : 0u;
  r->ssid_length = sl;
  if (sl) memcpy(r->ssid, ssid, sl);
  static const uint8_t kEmptyIe[1] = {0};
  sheng_wifi_scan_result_stamp(r, kEmptyIe, 0u, 0u, now_ns, request_bytes);
}

// Standard Apple80211 RSSI bounds reply for APPLE80211_IOC_RSSI_BOUNDS (ioctl 106, 16 bytes).
// Verified against iOS 27.0.1 (24A446, V57AP) IO80211 (0x286cbbd88) and wifid (0x10007a724):
//   +0x00 version (1)
//   +0x04 rssi_min ("RSSI_MIN" -> WiFiDevice+0xf0)
//   +0x08 rssi_max ("RSSI_MAX" -> WiFiDevice+0xf4)
//   +0x0c rssi_threshold ("RSSI_THRESHOLD" -> WiFiDevice+0xf8 -> WiFiDeviceManager+0x80).
// Without ioctl 106, wifid leaves WiFiDeviceManager+0x80 at 0 dBm and rejects every Auto-Join
// candidate with reason=LowRSSI ("Below minimum RSSI threshold").
struct WifiAppleRssiBounds {
  uint32_t version;
  int32_t  rssi_min;
  int32_t  rssi_max;
  int32_t  rssi_threshold;
};

static inline void wifi_proto_fill_rssi_bounds(struct WifiAppleRssiBounds *out) {
  if (!out) return;
  out->version = 1u;
  out->rssi_min = -100;
  out->rssi_max = 0;
  out->rssi_threshold = -80;
}

// Standard Apple80211 event monitoring filter payload for ioctl 564 (SIOCSA80211, 33 bytes).
// Verified against iOS 27.0.1 (24A446, V57AP) IO80211 Apple80211FilterMonitoringEvent (0x286cdd854)
// and Apple80211Set case 564 (0x286cb2d3c):
//   +0x00 enable (1 byte, 0 or 1)
//   +0x01 mask[32] (256-bit event bitmask populated by Apple80211StartMonitoringEvent)
// Without ioctl 564, wifid's WiFiDeviceScheduleWithRunLoop (0x10007b648) aborts before
// SCDynamicStoreCreate (0x10007b6b8), so WiFiDevice never receives IPv4/primary notifications
// and routableTimer forces a disassociation every 60 seconds (reason=Not Primary Interface).
struct WifiAppleEventFilter {
  uint8_t enable;
  uint8_t mask[32];
};

static inline uint32_t wifi_proto_event_filter_popcount(const struct WifiAppleEventFilter *f) {
  if (!f) return 0u;
  uint32_t n = 0u;
  for (uint32_t i = 0; i < 32u; ++i) {
    uint8_t b = f->mask[i];
    while (b) {
      b &= (uint8_t)(b - 1u);
      ++n;
    }
  }
  return n;
}

// Lightweight BSSID deduplication set for a single kScanResult drain pass (388 bytes).
#define FUXI_WIFI_SCAN_DEDUP_MAX 64u
struct WifiScanDedup {
  uint32_t count;
  uint8_t bssid[FUXI_WIFI_SCAN_DEDUP_MAX][6];
};

static inline void wifi_scan_dedup_reset(struct WifiScanDedup *d) {
  d->count = 0u;
}

// Returns true if bssid was already emitted in this pass; otherwise inserts it and returns false.
static inline bool wifi_scan_dedup_seen_or_add(struct WifiScanDedup *d, const uint8_t bssid[6]) {
  for (uint32_t i = 0; i < d->count; ++i) {
    if (memcmp(d->bssid[i], bssid, 6u) == 0) return true;
  }
  if (d->count < FUXI_WIFI_SCAN_DEDUP_MAX) {
    memcpy(d->bssid[d->count++], bssid, 6u);
  }
  return false;
}

#ifdef __cplusplus
}
#endif

#endif  // FUXI_WIFI_PROTOCOL_H
