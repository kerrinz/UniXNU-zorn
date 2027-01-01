// SPDX-License-Identifier: BSD-2-Clause-Patent
// The WiFi module's network side: the Ethernet interface the system routes through, the registry entries by which the wireless daemon and
// the network configuration find a wireless interface, and the Apple80211 requests (ioctls on that interface) the daemon uses to scan,
// join and read state. Nothing here talks to the radio: it calls the module's station interface (nw_abi.h) and turns what it answers into
// the structures the system's wireless framework reads.
//
// Layouts below are those the framework reads and writes; where a field's meaning is not known it is left zero. Every request is written
// to the log (type, direction, length) and a request that is not handled is refused, so which ones the framework needs shows in the log.
#include <IOKit/IOLib.h>
#include <IOKit/IOBufferMemoryDescriptor.h>
#include <IOKit/IOPlatformExpert.h>
#include <IOKit/IOService.h>
#include <IOKit/IORegistryEntry.h>
#include <IOKit/IOUserClient.h>
#include <pexpert/pexpert.h>
#include <libkern/OSAtomic.h>
#include <libkern/c++/OSData.h>
#include <libkern/c++/OSNumber.h>
#include <libkern/c++/OSSerialize.h>
#include <sys/kern_event.h>
#include <sys/socket.h>
#include <sys/sockio.h>
#include <net/ethernet.h>
#include <net/if.h>
#include <net/if_media.h>
#include <net/if_ether.h>
#include <net/kpi_interface.h>
extern "C" {
#include <net/bpf.h>
}
#include <net/if_types.h>
#include <netinet/in.h>
#include <sys/kpi_mbuf.h>
#include <kern/clock.h>
#include <kern/locks.h>
#include <kern/thread.h>
#include <kern/thread_call.h>
#include <sys/systm.h>
#include <stdarg.h>
#include "nw_abi.h"
#include "nw_control_endpoint.h"
#include "WifiScan.h"
#include "WifiScanResult.h"
#include "WifiScanPolicy.h"
#include "WifiStateMachine.h"
#include "WifiProtocol.h"
#include "WifiAwdlIoucRing.h"
static_assert(SHENG_WIFI_SCAN_FREQUENCIES == NW_WIFI_SCAN_FREQUENCIES_MAX, "the frequencies a scan request carries");

#if defined(XNU_TARGET_OS_OSX) && XNU_TARGET_OS_OSX
// macOS: en0 is ShengEthernet (an IOEthernetController of the original IONetworkingFamily, ShengEthernet.cpp), which carries this
// module's frames; the family's IONetworkInterface, IONetworkStack and IO80211 classes exist there, so none is defined here, and no
// ifnet of its own is made. The interface's ifnet exists once the network configuration has named it.
#define SHENG_WIFI_ETHERNET 1
extern "C" bool sheng_ethernet_wifi_attach(int (*output)(mbuf_t), int (*request)(unsigned long, void *),
                                           int (*kernelRequest)(unsigned long, void *, void *, uint32_t));
extern "C" void sheng_ethernet_wifi_link(bool up);
extern "C" ifnet_t sheng_ethernet_ifnet(void);
extern "C" unsigned sheng_receive_ethernet_batch(mbuf_t packets);
extern "C" void sheng_wifi_resume_output(void);
#else
#define SHENG_WIFI_ETHERNET 0
#endif
extern "C" void sheng_wifi_awdl_radio_power(int on);
extern "C" void nw_wifi_country_get(char out[3]);
extern "C" int nw_wifi_teardown_pending(void);
extern "C" void native_wifi_logf(int level, const char *fmt, ...);
extern "C" int sheng_wifi_file(const char *name, const uint8_t **data, size_t *size);
extern "C" void sheng_wifi_wake(void);   // WifiProbe.cpp: the WiFi thread sends the queued frame now

#define SIOCSA80211 0x802869c8UL   // _IOW('i', 200, struct apple80211req)
#define SIOCGA80211 0xc02869c9UL   // _IOWR('i', 201, struct apple80211req)

// (the header declares it without C linkage; the symbol is the C one)
extern "C" int sheng_kev_post(struct kev_msg *) __asm__("_kev_post_msg");
extern "C" int boot_kthread_report(const char *name, char *out, unsigned size);   // BootUiTraceProbe.c
extern "C" unsigned boot_cpu_kick(char *out, unsigned size);                      // BootUiTraceProbe.c

namespace {

struct apple80211req {
  char req_if_name[16];
  int32_t req_type;
  int32_t req_val;
  uint32_t req_len;
  uint32_t req_kernel;   // the layout's padding: nonzero when req_data is a kernel buffer (a user client's request); an ioctl clears it
  user_addr_t req_data;
};
static_assert(sizeof(apple80211req) == 40 && __builtin_offsetof(apple80211req, req_data) == 32, "request layout");

// request types
enum {
  kSsid = 1, kAuthType = 2, kCipherKey = 3, kChannel = 4, kPowerSave = 5, kTxPower = 7, kRate = 8, kBssid = 9, kScanReq = 10, kScanResult = 11,
  kCardCaps = 12, kState = 13, kPhyMode = 14, kOpMode = 15, kRssi = 16, kNoise = 17, kPower = 19, kAssociate = 20, kAssociateResult = 21,
  kDisassociate = 22, kSupportedChannels = 27, kLocale = 28, kDeauth = 29, kDriverVersion = 43, kHardwareVersion = 44, kCountryCode = 51,
  kRadioInfo = 54, kScanReqMultiple = 86, kScanCacheClear = 90, kVirtualIfCreate = 94, kVirtualIfDelete = 95,
  kCurrentNetwork = 103, kRssiBounds = 106, kChannelsInfo = 207, kHwSupportedChannels = 254,
  kAbortScan = 382, kGatewayAddress = 450, kVirtualIfState = 503, kEventFilter = 564,
};
enum { kAwdlVirtRole = 6, kAwdlCapsExtBytes = 23 };
// The scan request's type field (offset 0x34): 3 asks for the results already held; the framework reads them at once, without waiting
// for the scan-done event.
enum { kScanTypeCached = 3 };
// events
enum { kEvPowerChanged = 1, kEvSsidChanged = 2, kEvBssidChanged = 3, kEvLinkChanged = 4, kEvAssocDone = 9, kEvScanDone = 10 };
// results of an association, as the framework numbers them
enum { kAssocPending = 0, kAssocOk = 1, kAssocFailed = 2, kAssocTimeout = 9, kAssocBadKey = 21 };
static_assert(kAssocPending == WIFI_ASSOC_PENDING && kAssocOk == WIFI_ASSOC_OK &&
              kAssocFailed == WIFI_ASSOC_FAILED && kAssocTimeout == WIFI_ASSOC_TIMEOUT &&
              kAssocBadKey == WIFI_ASSOC_BAD_KEY, "assoc code layout");

// 24A446 _dispatchAsyncAssocEvent reads ten 52-byte AP records followed by
// result at 0x214 and its validity flag at 0x218. An empty event is unsafe.
struct assoc_event27 {
  uint8_t attempts[10][52];
  uint32_t reserved[2], reason, result, has_result;
};
static_assert(sizeof(assoc_event27) == 540 && __builtin_offsetof(assoc_event27, result) == 0x214 &&
              __builtin_offsetof(assoc_event27, has_result) == 0x218, "24A446 association event");

using channel = sheng_wifi_channel;
struct channels_list { uint32_t version, count; channel list[401]; uint32_t unused; };           // 4824 bytes
using scan_result = sheng_wifi_scan_result;                                                       // 0x8e8 bytes (WifiScanResult.h)
struct assoc_parameters {
  uint32_t ssid_length; uint8_t ssid[32]; uint8_t bssid[6], unused[2];
  uint32_t key_version, key_length, key_cipher; uint16_t key_flags, key_index; uint8_t key[64];
};
struct assoc_request {                                                                            // legacy: 592 bytes
  uint32_t version; uint16_t mode, auth_lower, auth_upper, unused;
  assoc_parameters network; uint8_t rest[0x250 - 0x88];
};
// 24A446 IO80211 __performAssociation uses 32-bit authentication fields. The network
// prefix moves by four bytes; the trailing fields also grow. Both requests use version 1.
struct assoc_request27 {                                                                          // 656 bytes
  uint32_t version; uint16_t mode, unused; uint32_t auth_lower, auth_upper;
  assoc_parameters network; uint8_t rest[0x290 - 0x8c];
};
struct link_event { uint8_t down, unused0[3]; int32_t rssi; uint16_t snr, noise; uint8_t unused1[4]; uint8_t involuntary, unused2[3]; uint32_t reason, subreason; uint8_t unused3[4]; };
static_assert(sizeof(scan_result) == SHENG_WIFI_SCAN_RESULT_BYTES && __builtin_offsetof(scan_result, ssid_length) == 0x60 &&
              __builtin_offsetof(scan_result, age_ms) == 0x84 && __builtin_offsetof(scan_result, elements) == SHENG_WIFI_SCAN_ELEMENTS &&
              __builtin_offsetof(scan_result, timestamp) == SHENG_WIFI_SCAN_TIMESTAMP, "scan result layout");
static_assert(sizeof(assoc_parameters) == 0x7c && __builtin_offsetof(assoc_parameters, key) == 0x3c &&
              __builtin_offsetof(assoc_parameters, key_length) == 0x30 &&
              __builtin_offsetof(assoc_parameters, key_cipher) == 0x34, "association network prefix");
static_assert(sizeof(assoc_request) == 592 && __builtin_offsetof(assoc_request, network) == 0x0c, "legacy association layout");
static_assert(sizeof(assoc_request27) == 656 && __builtin_offsetof(assoc_request27, network) == 0x10, "24A446 association layout");
static_assert(sizeof(channels_list) == 4824, "channel list layout");
static_assert(sizeof(link_event) == 32, "link event layout");
static_assert(sizeof(WifiAppleRssiBounds) == 16 &&
              __builtin_offsetof(WifiAppleRssiBounds, rssi_min) == 4 &&
              __builtin_offsetof(WifiAppleRssiBounds, rssi_max) == 8 &&
              __builtin_offsetof(WifiAppleRssiBounds, rssi_threshold) == 12, "rssi bounds layout");
static_assert(sizeof(WifiAppleEventFilter) == 33 &&
              __builtin_offsetof(WifiAppleEventFilter, enable) == 0 &&
              __builtin_offsetof(WifiAppleEventFilter, mask) == 1, "event filter layout");

ifnet_t gIf;
uint8_t gMac[6];
lck_grp_t *gGrp;
IOLock *gStateLock;
IOLock *gCmdLock;
IOLock *gInlineCmdLock;
WifiControlState gSm;
WifiScanDedup gScanDedup;
uint32_t gScanDedupGen;
nw_bss_info gConnectedBss;
bool gConnectedBssValid;
uint32_t gConnectedApPhyCaps;
uint64_t gLastBaudrate;
volatile uint32_t gDisplayAsleep;
char gLastCountry[3] = { 'X', 'X', 0 };
WifiAppleEventFilter gEventFilter;
bool gAwdlEnabled;
uint32_t gVirtualIfState[5];
bool gCmdThreadReady;
uint32_t gCmdQueued, gCmdPeak, gCmdEnqueued, gCmdCompleted;
uint32_t gRxFrames, gRxErrors; int gRxLastError;
uint32_t gRxNoBuffer, gRxChains, gRxLongest;   // frames dropped for want of a buffer, frames that took a chain, the longest frame
mbuf_t gRxHead, gRxTail;
mbuf_t gRxSpare;         // spare packets of the batch being received (WiFi thread only)
mbuf_t gRxSpareParked;   // the same list between two batches: the next batch takes it back, the traffic thread frees it once receive is quiet
uint32_t gRxBulkAllocations, gRxAllocRetries;
uint32_t gRxPendingPackets, gRxPendingBytes, gRxBatches, gRxLargestBatch;
uint32_t gRxBatchSizes[7];   // batches of 1, 2-3, 4-7, 8-15, 16-31, 32-63 and 64 frames
uint32_t gTxRefused;         // frames the module's transmit queue did not take
// log-wifi=1: the time each stage of a received frame takes on the WiFi thread (mach time units) and the order of TCP segments.
bool gRxProfile;
struct { uint64_t alloc, copy, input; } gRxTime;
struct { unsigned count, kicks, cleared, longest; bool kicked; } gStall;   // input thread stalls (check_input)
uint64_t continuous_ms() { uint64_t ns = 0; absolutetime_to_nanoseconds(mach_continuous_time(), &ns); return ns / 1000000; }
uint32_t gLogged[256 / 32];

// A scan answered from the cache finishes after the time a short scan takes: answered at once, the daemon asks again straight away.
thread_call_t gCachedScan;
volatile uint64_t gPendingCachedToken;

void log(int level, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
void log(int level, const char *fmt, ...) {
  char line[160]; va_list ap; va_start(ap, fmt); vsnprintf(line, sizeof line, fmt, ap); va_end(ap);
  native_wifi_logf(level, "%s", line);
}

inline void state_lock() { if (gStateLock) IOLockLock(gStateLock); }
inline void state_unlock() { if (gStateLock) IOLockUnlock(gStateLock); }

// ---- events to the framework: class IEEE 802.11 (6), subclass 1, data starting with the interface name ----
void post_event(uint32_t code, const void *payload, size_t length) {
  char name[16] = "en0";
  struct kev_msg msg; memset(&msg, 0, sizeof msg);
  msg.vendor_code = KEV_VENDOR_APPLE; msg.kev_class = 6; msg.kev_subclass = 1; msg.event_code = code;
  msg.dv[0].data_length = sizeof name; msg.dv[0].data_ptr = name;
  msg.dv[1].data_length = static_cast<uint32_t>(length); msg.dv[1].data_ptr = const_cast<void *>(payload);
  const int error = sheng_kev_post(&msg);
  if (code != kEvScanDone || error) log(6, "wifi-net: event %u bytes %u -> %d", code, static_cast<unsigned>(length), error);
}
// link state for the network configuration: the interface's flags and the stack's own link events
void post_link(bool up) {
#if SHENG_WIFI_ETHERNET
  sheng_ethernet_wifi_link(up);   // the family posts the link events and sets the interface's flags
#else
  if (!gIf) return;
  ifnet_set_flags(gIf, up ? IFF_RUNNING : 0, IFF_RUNNING);
  struct { struct net_event_data data; } payload; memset(&payload, 0, sizeof payload);
  payload.data.if_family = IFNET_FAMILY_ETHERNET; payload.data.if_unit = 0; snprintf(payload.data.if_name, sizeof payload.data.if_name, "en");
  struct kev_msg msg; memset(&msg, 0, sizeof msg);
  msg.vendor_code = KEV_VENDOR_APPLE; msg.kev_class = KEV_NETWORK_CLASS; msg.kev_subclass = KEV_DL_SUBCLASS; msg.event_code = up ? KEV_DL_LINK_ON : KEV_DL_LINK_OFF;
  msg.dv[0].data_length = sizeof payload; msg.dv[0].data_ptr = &payload;
  sheng_kev_post(&msg);
#endif
}

void post_link_down(bool involuntary, int reason, int32_t rssi_dbm) {
  post_link(false);
  const int32_t rssi = rssi_dbm < 0 ? rssi_dbm : -95;
  link_event ev{}; ev.down = 1; ev.rssi = rssi; ev.noise = static_cast<uint16_t>(-95);
  ev.snr = wifi_proto_snr_from_rssi(rssi, -95);
  ev.involuntary = involuntary; ev.reason = static_cast<uint32_t>(reason);
  post_event(kEvLinkChanged, &ev, sizeof ev);
  post_event(kEvSsidChanged, nullptr, 0); post_event(kEvBssidChanged, nullptr, 0);
}
void post_association_result(bool modern, int32_t result) {
  if (modern) {
    assoc_event27 event{}; event.result = static_cast<uint32_t>(result); event.has_result = 1;
    nw_wifi_status current; nw_wifi_status_get(&current);
    memcpy(event.attempts[0], current.bssid, 6);
    post_event(kEvAssocDone, &event, sizeof event);
  } else post_event(kEvAssocDone, nullptr, 0);
}
void post_link_metrics(int32_t rssi_dbm) {
  const int32_t rssi = rssi_dbm < 0 ? rssi_dbm : -60;
  link_event ev{}; ev.rssi = rssi; ev.noise = static_cast<uint16_t>(-95);
  ev.snr = wifi_proto_snr_from_rssi(rssi, -95);
  post_event(kEvLinkChanged, &ev, sizeof ev);
}
void update_if_baudrate(bool connected, uint32_t txRate100kbps, uint32_t activePhy) {
#if !SHENG_WIFI_ETHERNET
  if (!gIf) return;
  const uint64_t bps = wifi_proto_link_baudrate_bps(connected, txRate100kbps, activePhy);
  if (__atomic_exchange_n(&gLastBaudrate, bps, __ATOMIC_ACQ_REL) != bps) {
    ifnet_set_baudrate(gIf, bps);
  }
#else
  (void)connected; (void)txRate100kbps; (void)activePhy;
#endif
}

void cached_scan_done(thread_call_param_t, thread_call_param_t);

// Execute side effects produced by WifiStateMachine transitions. ALWAYS called with NO locks held.
void execute_actions(const WifiActions &act) {
  if (act.bits & WIFI_ACT_CANCEL_CACHED_TIMER) {
    if (gCachedScan) thread_call_cancel_wait(gCachedScan);
  }
  if (act.bits & WIFI_ACT_SCHED_CACHED_TIMER) {
    if (!gCachedScan) gCachedScan = thread_call_allocate(cached_scan_done, nullptr);
    if (gCachedScan) {
      __atomic_store_n(&gPendingCachedToken, act.cached_token, __ATOMIC_RELEASE);
      uint64_t at; clock_interval_to_deadline(act.cached_delay_ms, kMillisecondScale, &at);
      thread_call_enter_delayed(gCachedScan, at);
    }
  }
  if (act.bits & WIFI_ACT_POST_IF_LINK_DOWN) post_link(false);
  if (act.bits & WIFI_ACT_POST_LINK_DOWN) post_link_down(act.link_down_involuntary, act.link_down_reason, act.link_down_rssi_dbm);
  if (act.bits & WIFI_ACT_POST_LINK_UP) {
    post_link(true);
    post_event(kEvSsidChanged, nullptr, 0);
    post_event(kEvBssidChanged, nullptr, 0);
  }
  if (act.bits & WIFI_ACT_POST_ASSOC_DONE) post_association_result(act.assoc_modern, act.assoc_result);
  if (act.bits & WIFI_ACT_POST_LINK_METRICS) post_link_metrics(act.link_rssi_dbm);
  if (act.bits & WIFI_ACT_POST_SCAN_DONE) post_event(kEvScanDone, nullptr, 0);
  if (act.bits & WIFI_ACT_POST_POWER) post_event(kEvPowerChanged, nullptr, 0);
}

void visible_status(nw_wifi_status &st) {
  nw_wifi_status_get(&st);
  state_lock();
  const bool visible = wifi_sm_link_visible(&gSm);
  state_unlock();
  if (!visible) {
    st.state = NW_STA_IDLE; st.ssid_len = 0; memset(st.ssid, 0, sizeof st.ssid);
    memset(st.bssid, 0, sizeof st.bssid); st.freq_mhz = 0; st.signal_dbm = 0;
  }
}

int fresh_bss_count_unlocked(uint64_t cache_cleared_ms, uint64_t now_ms) {
  WifiControlState tmp{}; tmp.cache_cleared_ms = cache_cleared_ms;
  int fresh = 0; nw_bss_info b;
  for (int i = 0, n = nw_wifi_bss_count(); i < n; ++i)
    if (!nw_wifi_bss_get(i, &b) && !wifi_sm_is_bss_stale(&tmp, b.age_ms, now_ms)) ++fresh;
  return fresh;
}
int fresh_bss_count() {
  state_lock();
  const uint64_t cleared = gSm.cache_cleared_ms;
  state_unlock();
  return fresh_bss_count_unlocked(cleared, continuous_ms());
}

// ---- what the module tells us ----
void cached_scan_done(thread_call_param_t, thread_call_param_t) {
  const uint64_t token = __atomic_load_n(&gPendingCachedToken, __ATOMIC_ACQUIRE);
  WifiActions act{};
  state_lock();
  wifi_sm_on_cached_scan_timer(&gSm, token, &act);
  const uint32_t dropped = gSm.stale_scan_dropped;
  state_unlock();
  if (act.bits) {
    execute_actions(act);
    static unsigned cachedDoneShown;
    if (cachedDoneShown++ < 200) log(6, "wifi-net: cached scan done posted (fresh=%d held=%d)", fresh_bss_count(), nw_wifi_bss_count());
  } else {
    static unsigned staleShown;
    if (staleShown++ < 32) log(6, "wifi-net: stale cached scan timer ignored (dropped=%u)", dropped);
  }
}
void on_scan_done() {
  const uint64_t now = continuous_ms();
  WifiActions act{};
  state_lock();
  const enum WifiRadioState radio = gSm.radio;
  const enum WifiScanState scan = gSm.scan;
  wifi_sm_on_hw_scan_done(&gSm, now, &act);
  const uint32_t dropped = gSm.stale_scan_dropped;
  state_unlock();
  if (!act.bits) {
    static unsigned ignoredShown;
    if (ignoredShown++ < 64) log(6, "wifi-net: hw scan done ignored (radio=%u scan=%u dropped=%u)", radio, scan, dropped);
    return;
  }
  execute_actions(act);
  static unsigned doneShown;
  if (doneShown++ < 200) log(6, "wifi-net: scan done posted (fresh=%d held=%d)", fresh_bss_count(), nw_wifi_bss_count());
}
void on_connect_done(int result) {
  // Query lower station snapshot BEFORE taking gStateLock (never wrap nw_wifi_* under gStateLock).
  nw_wifi_status snapshot; nw_wifi_status_get(&snapshot);
  const enum WifiAssocCode code =
      result == NW_RES_OK ? WIFI_ASSOC_OK :
      result == NW_RES_BAD_KEY ? WIFI_ASSOC_BAD_KEY :
      result == NW_RES_TIMEOUT ? WIFI_ASSOC_TIMEOUT : WIFI_ASSOC_FAILED;
  nw_bss_info *matchedBss = nullptr;
  bool foundBss = false;
  uint32_t apCaps = WIFI_PHY_NONE;
  if (code == WIFI_ASSOC_OK && snapshot.state == NW_STA_UP) {
    matchedBss = static_cast<nw_bss_info *>(IOMallocData(sizeof(nw_bss_info)));
    if (matchedBss) {
      for (int i = 0, n = nw_wifi_bss_count(); i < n; ++i) {
        if (!nw_wifi_bss_get(i, matchedBss) && !memcmp(matchedBss->bssid, snapshot.bssid, 6)) {
          foundBss = true;
          apCaps = wifi_proto_detect_ie_phy_caps(matchedBss->ie, matchedBss->ie_len);
          break;
        }
      }
    }
  }
  const uint64_t now = continuous_ms();
  WifiActions act{};
  state_lock();
  const enum WifiRadioState radio = gSm.radio;
  const enum WifiLinkState link = gSm.link;
  const int32_t effectiveRssi = snapshot.signal_dbm < 0 ? snapshot.signal_dbm : (foundBss && matchedBss && matchedBss->signal_dbm < 0 ? matchedBss->signal_dbm : -60);
  wifi_sm_on_connect_done(&gSm, code, snapshot.state == NW_STA_UP, effectiveRssi, now, &act);
  if (act.bits & WIFI_ACT_POST_LINK_UP) {
    if (foundBss && matchedBss) {
      gConnectedBss = *matchedBss;
      gConnectedBssValid = true;
      gConnectedApPhyCaps = apCaps;
    } else {
      gConnectedBssValid = false;
      gConnectedApPhyCaps = WIFI_PHY_NONE;
    }
  } else if (act.bits) {
    gConnectedBssValid = false;
    gConnectedApPhyCaps = WIFI_PHY_NONE;
  }
  const uint32_t dropped = gSm.stale_assoc_dropped;
  state_unlock();
  if (matchedBss) IOFreeData(matchedBss, sizeof(nw_bss_info));
  if (!act.bits) {
    log(6, "wifi-net: ignore join completion result=%d (radio=%u link=%u raw=%u dropped=%u)",
        result, radio, link, snapshot.state, dropped);
    return;
  }
  const uint32_t activePhy = wifi_proto_active_phy_mode(code == WIFI_ASSOC_OK, snapshot.freq_mhz,
                                                        snapshot.tx_rate_100kbps, apCaps);
  update_if_baudrate(code == WIFI_ASSOC_OK, snapshot.tx_rate_100kbps, activePhy);
  log(6, "wifi-net: join finished: module result %d (code=%d rssi=%d phy=%s rate=%u.%uMbps cached=%u)",
      result, code, snapshot.signal_dbm, wifi_proto_phy_name(activePhy),
      snapshot.tx_rate_100kbps / 10u, snapshot.tx_rate_100kbps % 10u, foundBss ? 1u : 0u);
  execute_actions(act);
}
void on_link_lost(int reason) {
  WifiActions act{};
  state_lock();
  const enum WifiRadioState radio = gSm.radio;
  const enum WifiLinkState link = gSm.link;
  wifi_sm_on_link_lost(&gSm, reason, &act);
  if (act.bits) { gConnectedBssValid = false; gConnectedApPhyCaps = WIFI_PHY_NONE; }
  const uint32_t dropped = gSm.stale_link_dropped;
  state_unlock();
  if (!act.bits) {
    log(6, "wifi-net: ignore link lost reason=%d (radio=%u link=%u dropped=%u)", reason, radio, link, dropped);
    return;
  }
  update_if_baudrate(false, 0u, WIFI_PHY_NONE);
  log(6, "wifi-net: link lost: reason %d", reason);
  execute_actions(act);
}
void on_link_update(const nw_wifi_status *status) {
  if (!status) return;
  WifiActions act{};
  uint32_t apCaps = WIFI_PHY_NONE;
  state_lock();
  wifi_sm_on_link_update(&gSm, status->state == NW_STA_UP, status->signal_dbm, &act);
  apCaps = gConnectedApPhyCaps;
  state_unlock();
  if (status->state == NW_STA_UP) {
    const uint32_t activePhy = wifi_proto_active_phy_mode(true, status->freq_mhz, status->tx_rate_100kbps, apCaps);
    update_if_baudrate(true, status->tx_rate_100kbps, activePhy);
  }
  if (act.bits) execute_actions(act);
}
// What the address configuration exchanges, as it crosses the interface: DHCP messages (type, transaction, offered address) and ARP, the first
// ones of each direction, and per-kind counts for the traffic line.
struct Kinds { uint32_t arp, ip4, dhcp, ip6, other; } gKindsIn, gKindsOut;
void note_frame(const uint8_t *e, size_t n, bool out) {
  Kinds &k = out ? gKindsOut : gKindsIn; const unsigned type = n >= 14 ? (e[12] << 8 | e[13]) : 0; const char *dir = out ? "out" : "in";
  if (type == 0x0806) {
    k.arp++; static unsigned shown[2];
    if (n >= 42 && shown[out]++ < 12) log(6, "wifi-net: arp %s op %u %u.%u.%u.%u asks %u.%u.%u.%u", dir, e[21], e[28], e[29], e[30], e[31], e[38], e[39], e[40], e[41]);
    return; }
  if (type == 0x86dd) { k.ip6++; return; }
  if (type != 0x0800 || n < 34) { k.other++; return; }
  k.ip4++; const uint8_t *ip = e + 14; const unsigned ihl = (ip[0] & 15) * 4;
  if (ip[9] != 17 || n < 14 + ihl + 8) return;
  const uint8_t *udp = ip + ihl; const unsigned sp = udp[0] << 8 | udp[1], dp = udp[2] << 8 | udp[3];
  if (!((sp == 67 || sp == 68) && (dp == 67 || dp == 68))) return;
  k.dhcp++; const uint8_t *b = udp + 8; const size_t bl = n - (b - e); unsigned msg = 0;
  for (size_t o = 240; bl >= 240 && o + 2 <= bl && b[o] != 255; o += b[o] ? 2 + b[o + 1] : 1) if (b[o] == 53 && o + 2 < bl) { msg = b[o + 2]; break; }
  static unsigned shown[2]; if (shown[out]++ < 24 && bl >= 240)
    log(6, "wifi-net: dhcp %s type %u xid %02x%02x%02x%02x flags %02x%02x to %02x:%02x:%02x:%02x:%02x:%02x yiaddr %u.%u.%u.%u", dir, msg, b[4], b[5], b[6], b[7], b[10], b[11],
        e[0], e[1], e[2], e[3], e[4], e[5], b[16], b[17], b[18], b[19]);
  // An offer or acknowledgement: the network settings the server hands out (mask, router, name servers, lease), to tell a server that
  // gives no IPv4 name server from a client that drops one.
  if (out || (msg != 2 && msg != 5)) return;
  char opts[124]; int at = 0;   // fits the 160-byte log line
  for (size_t o = 240; o + 2 <= bl && b[o] != 255 && at >= 0 && at < static_cast<int>(sizeof opts) - 24; o += b[o] ? 2 + b[o + 1] : 1) {
    if (!b[o]) continue;
    const unsigned code = b[o], len = b[o + 1]; const uint8_t *v = b + o + 2;
    if (o + 2 + len > bl) break;
    if ((code == 1 || code == 3 || code == 6 || code == 54) && len >= 4)
      for (unsigned i = 0; i + 4 <= len && at < static_cast<int>(sizeof opts) - 24; i += 4)
        at += snprintf(opts + at, sizeof opts - at, " %u=%u.%u.%u.%u", code, v[i], v[i + 1], v[i + 2], v[i + 3]);
    else if (code == 51 && len == 4) at += snprintf(opts + at, sizeof opts - at, " 51=%u", v[0] << 24 | v[1] << 16 | v[2] << 8 | v[3]);
    else at += snprintf(opts + at, sizeof opts - at, " %u", code);
  }
  log(6, "wifi-net: dhcp %s type %u options%s", dir, msg, opts);
}
// Receive measurements (log-wifi=1; nothing is read or counted without it).
inline uint64_t rx_now() { return gRxProfile ? mach_absolute_time() : 0; }
// Whether TCP segments reach the stack in sequence order, and how old a gap in the sequence is when its first byte arrives. A frame the
// radio delivered late (a retry inside the block acknowledgement window) follows within milliseconds; a segment lost before the radio,
// or dropped on this board, comes back with the sender's retransmission a round trip later. Flows are told apart by a hash of the
// source address and the ports; the eight most recent are followed, and of each only its oldest open gap.
struct TcpFlow { uint32_t key, next, gap, stamp; uint64_t opened; };
struct { uint32_t inOrder, ahead, late, clock, closed[5]; TcpFlow flow[8]; } gTcp;
void note_order(const uint8_t *e, size_t n) {
  if (n < 14 + 20 + 20) return;
  const unsigned type = e[12] << 8 | e[13]; const uint8_t *ip = e + 14, *tcp; uint32_t key; unsigned payload;
  if (type == 0x0800) {
    const unsigned ihl = (ip[0] & 15) * 4, total = ip[2] << 8 | ip[3];
    if (ip[0] >> 4 != 4 || ihl < 20 || ip[9] != 6 || (ip[6] & 0x3f) || ip[7] || n < 14 + ihl + 20) return;   // TCP, not a fragment
    tcp = ip + ihl; const unsigned header = ihl + (tcp[12] >> 4) * 4;
    if (total < header) return;
    payload = total - header; memcpy(&key, ip + 12, 4);
  } else if (type == 0x86dd) {
    const unsigned length = ip[4] << 8 | ip[5];
    if (ip[0] >> 4 != 6 || ip[6] != 6 || n < 14 + 40 + 20) return;   // TCP right after the fixed header
    tcp = ip + 40; const unsigned header = (tcp[12] >> 4) * 4;
    if (length < header) return;
    payload = length - header; memcpy(&key, ip + 20, 4);
  } else return;
  if (!payload) return;
  uint32_t ports; memcpy(&ports, tcp, 4); key = (key ^ ports) * 2654435761u; if (!key) key = 1;
  const uint32_t seq = static_cast<uint32_t>(tcp[4]) << 24 | tcp[5] << 16 | tcp[6] << 8 | tcp[7], end = seq + payload;
  TcpFlow *flow = nullptr, *oldest = &gTcp.flow[0];
  for (TcpFlow &f : gTcp.flow) {
    if (f.key == key) { flow = &f; break; }
    if (static_cast<int32_t>(f.stamp - oldest->stamp) < 0) oldest = &f;
  }
  const uint32_t stamp = ++gTcp.clock;
  if (!flow) { *oldest = TcpFlow{key, end, 0, stamp, 0}; return; }
  flow->stamp = stamp;
  const int32_t ahead = static_cast<int32_t>(seq - flow->next);
  if (ahead == 0) { gTcp.inOrder++; flow->next = end; return; }
  if (ahead > 0) {   // sequence space was skipped: a gap opens
    gTcp.ahead++;
    if (!flow->opened) { flow->opened = mach_absolute_time(); flow->gap = flow->next; }
    flow->next = end; return;
  }
  gTcp.late++;       // below the highest byte seen: a late or repeated segment
  if (flow->opened && static_cast<int32_t>(seq - flow->gap) <= 0 && static_cast<int32_t>(end - flow->gap) > 0) {
    uint64_t ns = 0; absolutetime_to_nanoseconds(mach_absolute_time() - flow->opened, &ns);
    gTcp.closed[ns < 2000000 ? 0 : ns < 10000000 ? 1 : ns < 50000000 ? 2 : ns < 150000000 ? 3 : 4]++;
    flow->opened = 0;
  }
  if (static_cast<int32_t>(end - flow->next) > 0) flow->next = end;
}
void free_rx_list(mbuf_t list) {
  while (list) {
    mbuf_t packet = list; list = mbuf_nextpkt(packet);
    mbuf_setnextpkt(packet, nullptr); mbuf_freem(packet);
  }
}
// The traffic thread, once a second: spare packets that no batch took back during that second go back to the system.
void age_rx_spares() {
  static uint32_t seen;
  const uint32_t batches = gRxBatches;
  if (batches == seen) free_rx_list(__atomic_exchange_n(&gRxSpareParked, static_cast<mbuf_t>(nullptr), __ATOMIC_ACQ_REL));
  seen = batches;
}
void flush_rx() {
  if (gRxHead) {
    mbuf_t packets = gRxHead; const uint32_t count = gRxPendingPackets;
    gRxHead = gRxTail = nullptr; gRxPendingPackets = 0;
#if SHENG_WIFI_ETHERNET
    gRxPendingBytes = 0;
    const uint64_t began = rx_now();
    const unsigned submitted = sheng_receive_ethernet_batch(packets);
    gRxTime.input += rx_now() - began;
    gRxBatches++; if (count > gRxLargestBatch) gRxLargestBatch = count;
    gRxBatchSizes[count >= 64 ? 6 : count >= 32 ? 5 : count >= 16 ? 4 : count >= 8 ? 3 : count >= 4 ? 2 : count >= 2 ? 1 : 0]++;
    gRxFrames += submitted;
    if (submitted < count) { gRxErrors += count - submitted; gRxLastError = ENXIO; }
#else
    const uint32_t bytes = gRxPendingBytes;
    gRxPendingBytes = 0;
    struct ifnet_stat_increment_param inc{}; inc.packets_in = count; inc.bytes_in = bytes;
    const uint64_t began = rx_now();
    const errno_t error = ifnet_input(gIf, packets, &inc);
    gRxTime.input += rx_now() - began;
    gRxBatches++; if (count > gRxLargestBatch) gRxLargestBatch = count;
    gRxBatchSizes[count >= 64 ? 6 : count >= 32 ? 5 : count >= 16 ? 4 : count >= 8 ? 3 : count >= 4 ? 2 : count >= 2 ? 1 : 0]++;
    if (error) { gRxErrors += count; gRxLastError = error; } else gRxFrames += count;
#endif
  }
  // The spare packets of a refill (at most 15) wait for the next batch instead of being freed and allocated again around every
  // batch of a few frames. They are parked where the traffic thread finds them: it frees them when a second passes without a batch.
  if (gRxSpare) {
    free_rx_list(__atomic_exchange_n(&gRxSpareParked, gRxSpare, __ATOMIC_ACQ_REL));
    gRxSpare = nullptr;
  }
}
mbuf_t allocate_rx(size_t length) {
  if (length <= 2048) {
    if (!gRxSpare) gRxSpare = __atomic_exchange_n(&gRxSpareParked, static_cast<mbuf_t>(nullptr), __ATOMIC_ACQ_REL);
    if (!gRxSpare) {
      unsigned chunks = 1;
      if (!mbuf_allocpacket_list(16, MBUF_DONTWAIT, 2048, &chunks, &gRxSpare)) gRxBulkAllocations++;
    }
    if (gRxSpare) {
      mbuf_t packet = gRxSpare; gRxSpare = mbuf_nextpkt(packet);
      mbuf_setnextpkt(packet, nullptr); return packet;
    }
  }
  mbuf_t packet = nullptr;
  if (mbuf_allocpacket(MBUF_DONTWAIT, length, nullptr, &packet)) return nullptr;
  return packet;
}
void note_packet(void *context, size_t length, nw_packet_reader reader, bool out) {
  uint8_t header[64]; const size_t peek = length < sizeof(header) ? length : sizeof(header);
  if (reader(context, 0, header, peek)) return;
  bool dhcp = false;
  if (peek >= 42 && header[12] == 8 && header[13] == 0 && header[23] == 17) {
    const unsigned offset = 14 + (header[14] & 15) * 4;
    if (offset + 4 <= peek) {
      const unsigned source = header[offset] << 8 | header[offset + 1], destination = header[offset + 2] << 8 | header[offset + 3];
      dhcp = (source == 67 || source == 68) && (destination == 67 || destination == 68);
    }
  }
  if (dhcp && length <= 2000) {
    uint8_t frame[2000]; if (!reader(context, 0, frame, length)) note_frame(frame, length, out);
  } else note_frame(header, peek, out);
}
void on_rx_packet(void *context, size_t length, nw_packet_reader reader) {
#if SHENG_WIFI_ETHERNET
  if (!gIf) gIf = sheng_ethernet_ifnet();
#endif
  if (!gIf || length < 14) return;
  // Two bytes ahead of the Ethernet header put the IP header on a 4-byte boundary. The packet may come back as a chain (a frame larger
  // than one cluster, or no large cluster free): each buffer gets only what fits in it. Setting the whole length on the first one (as
  // before) let the stack read past that buffer's end (i469: a data abort in m_copydata reading across a page).
  enum : size_t { Align = 2 };
  const uint64_t began = rx_now();
  mbuf_t m = allocate_rx(length + Align);
  if (!m && gRxHead) {
    // Hand already received packets to the input thread before retrying once.
    flush_rx(); gRxAllocRetries++; m = allocate_rx(length + Align);
  }
  if (!m) { gRxNoBuffer++; return; }
  const uint64_t allocated = rx_now();
  if (length > gRxLongest) gRxLongest = static_cast<uint32_t>(length);
  if (mbuf_next(m)) gRxChains++;
  size_t done = 0; bool first = true;
  for (mbuf_t n = m; n; n = mbuf_next(n)) {
    size_t room = mbuf_maxlen(n) - mbuf_leadingspace(n);
    if (first) { if (room < Align + 14) break; mbuf_setdata(n, static_cast<uint8_t *>(mbuf_datastart(n)) + mbuf_leadingspace(n) + Align, 0); room -= Align; }
    const size_t take = length - done < room ? length - done : room;
    if (reader(context, done, mbuf_data(n), take)) { done = 0; break; }
    mbuf_setlen(n, take); done += take; first = false;
  }
  if (done != length) { gRxNoBuffer++; mbuf_freem(m); return; }
  gRxTime.alloc += allocated - began; gRxTime.copy += rx_now() - allocated;
  // What the frame is, read from the copy and not a second time from the module's buffer: that one is device memory, which this
  // board maps uncached for the CPU. The first buffer holds the whole frame unless it took a chain.
  const uint8_t *frame = static_cast<const uint8_t *>(mbuf_data(m)); const size_t held = mbuf_len(m);
  note_frame(frame, held, false);
  if (gRxProfile) note_order(frame, held);
#if SHENG_WIFI_ETHERNET
  // IONetworkInterface removes the Ethernet header after servicing its input tap.
  mbuf_pkthdr_setlen(m, length);
#else
  mbuf_pkthdr_setlen(m, length); mbuf_pkthdr_setrcvif(m, gIf);
  // Tap inbound Ethernet frames to /dev/bpf BEFORE stripping the 14-byte header so IPConfiguration's
  // ARP monitor receives router ARP replies immediately instead of stalling 60 s waiting for timeout.
  bpf_tap_in(gIf, DLT_EN10MB, m, nullptr, 0);
  mbuf_pkthdr_setheader(m, mbuf_data(m)); mbuf_adj(m, 14);   // the stack wants the Ethernet header apart from the payload
#endif
  mbuf_setnextpkt(m, nullptr);
  if (gRxTail) mbuf_setnextpkt(gRxTail, m); else gRxHead = m;
  gRxTail = m; gRxPendingPackets++; gRxPendingBytes += static_cast<uint32_t>(length);
  if (gRxPendingPackets >= 64) flush_rx();
}
int flat_read(void *context, size_t offset, void *destination, size_t length) { memcpy(destination, static_cast<uint8_t *>(context) + offset, length); return 0; }
void on_rx(const uint8_t *eth, size_t length) { on_rx_packet(const_cast<uint8_t *>(eth), length, flat_read); }
const struct nw_wifi_events gEvents = { on_scan_done, on_connect_done, on_link_lost, on_rx, flush_rx, on_rx_packet, on_link_update };

// ---- the interface ----
int mbuf_read(void *context, size_t offset, void *destination, size_t length) { return mbuf_copydata(static_cast<mbuf_t>(context), offset, length, destination); }
#if SHENG_WIFI_ETHERNET
// nw_mainline accepts 256 packets or 512 KiB; 256 * 2000 B <= 512 KiB.
constexpr unsigned kTxLimit = 256, kTxBatch = 32;
static_assert(kTxLimit * 2000 <= 512 * 1024, "frame credits fit the byte limit");
unsigned txInFlight;
extern "C" unsigned sheng_wifi_tx_room(void) {
  const unsigned used = __atomic_load_n(&txInFlight, __ATOMIC_ACQUIRE);
  if (used >= kTxLimit) return 0;
  return kTxLimit - used < kTxBatch ? kTxLimit - used : kTxBatch;
}
void returnTxCredit() {
  const unsigned before = __atomic_fetch_sub(&txInFlight, 1u, __ATOMIC_ACQ_REL);
  if (before == kTxLimit || before == kTxLimit - kTxBatch + 1) sheng_wifi_resume_output();
}
void mbuf_release(void *context) {
  mbuf_freem(static_cast<mbuf_t>(context));
  returnTxCredit();
}
errno_t if_output(ifnet_t, mbuf_t m) {
  size_t length = mbuf_pkthdr_len(m);
  if (length >= 14 && length <= 2000) {
    if (mbuf_len(m) >= length) note_frame(static_cast<const uint8_t *>(mbuf_data(m)), length, true);
    else note_packet(m, length, mbuf_read, true);
    __atomic_fetch_add(&txInFlight, 1u, __ATOMIC_ACQ_REL);
    const int result = nw_wifi_tx_packet(m, length, mbuf_read, mbuf_release);
    if (!result) { sheng_wifi_wake(); return 0; }
    returnTxCredit();
    if (gTxRefused++ < 8) log(6, "wifi-net: transmit refused (%d)", result);
  }
  mbuf_freem(m);
  return length < 14 || length > 2000 ? EMSGSIZE : ENOBUFS;
}
#else
void mbuf_release(void *context) { mbuf_freem(static_cast<mbuf_t>(context)); }
errno_t if_output(ifnet_t, mbuf_t m) {
  size_t length = mbuf_pkthdr_len(m);
  if (length >= 14 && length <= 2000) {
    if (mbuf_len(m) >= length) note_frame(static_cast<const uint8_t *>(mbuf_data(m)), length, true);
    else note_packet(m, length, mbuf_read, true);
    bpf_tap_out(gIf, DLT_EN10MB, m, nullptr, 0);
    if (nw_wifi_tx_packet(m, length, mbuf_read, mbuf_release)) { if (gTxRefused++ < 8) log(6, "wifi-net: a frame was dropped (queue full)"); }
    else {ifnet_stat_increment_out(gIf, 1, static_cast<uint32_t>(length), 0); sheng_wifi_wake(); return 0;}
  }
  mbuf_freem(m);
  return 0;
}
#endif
void if_event_stub(ifnet_t, const struct kev_msg *) {}
#if SHENG_WIFI_ETHERNET
int ethernet_output(mbuf_t m) { return if_output(gIf, m); }
#endif

// ---- Apple80211 ----
void fill_channel(channel &c, uint32_t mhz) { wifi_proto_fill_channel(&c, mhz); }
// The time the network was heard goes out with the record: now on the clock that counts sleep, less the age (WifiScanResult.h).
void fill_result(scan_result &r, const nw_bss_info &b, uint32_t requestBytes) {
  memset(&r, 0, sizeof r); r.version = 1; wifi_proto_fill_channel(&r.ch, b.freq_mhz);
  r.noise_known = 1; r.noise = -95; r.rssi = b.signal_dbm;
  r.snr = static_cast<int16_t>(wifi_proto_snr_from_rssi(b.signal_dbm, -95));
  r.beacon_interval = b.beacon_int; r.capability = b.caps; memcpy(r.bssid, b.bssid, 6); r.ssid_length = b.ssid_len; memcpy(r.ssid, b.ssid, 32);
  uint64_t now = 0; absolutetime_to_nanoseconds(mach_continuous_time(), &now);
  sheng_wifi_scan_result_stamp(&r, b.ie, b.ie_len, b.age_ms, now, requestBytes);
  r.rate_count = 0;
}
int copy_out(const apple80211req &rq, const void *src, size_t size) {
  if (rq.req_len == 0 || !rq.req_data) return EINVAL;
  const size_t n = rq.req_len < size ? rq.req_len : size;
  if (rq.req_kernel) { memcpy(reinterpret_cast<void *>(rq.req_data), src, n); return 0; }
  return copyout(src, rq.req_data, n);
}
// A get that gives no buffer takes a single value in req_val; one with a buffer gets {version, value}.
int answer_value(apple80211req &rq, uint32_t value) {
  if (rq.req_len == 0 || !rq.req_data) { rq.req_val = static_cast<int32_t>(value); return 0; }
  const uint32_t w[2] = { 1, value }; return copy_out(rq, w, sizeof w);
}
// The raw bytes, their length in req_len.
int answer_bytes(apple80211req &rq, const void *src, uint32_t size) {
  if (!rq.req_data) return EINVAL;
  const uint32_t n = rq.req_len < size ? rq.req_len : size; rq.req_len = size;
  // A request the kernel made (the user client's) carries a kernel buffer: copyout refuses it with EFAULT.
  if (rq.req_kernel) { memcpy(reinterpret_cast<void *>(rq.req_data), src, n); return 0; }
  return copyout(src, rq.req_data, n);
}
int copy_in(const apple80211req &rq, void *dst, size_t size) {
  if (!rq.req_data) return EINVAL;
  memset(dst, 0, size);
  const size_t n = rq.req_len < size ? rq.req_len : size;
  if (rq.req_kernel) { memcpy(dst, reinterpret_cast<const void *>(rq.req_data), n); return 0; }
  return copyin(rq.req_data, dst, n);
}
int copy_association(const apple80211req &rq, assoc_parameters &out, uint32_t &authLower, uint32_t &authUpper) {
  // Select only an observed wire layout, never infer it from credential contents.
  if (rq.req_len != sizeof(assoc_request) && rq.req_len != sizeof(assoc_request27)) {
    log(4, "wifi-net: unsupported association layout: %u bytes", rq.req_len);
    return EINVAL;
  }
  union { assoc_request legacy; assoc_request27 current; } wire;
  int error = copy_in(rq, &wire, sizeof wire);
  if (!error) {
    if (rq.req_len == sizeof(assoc_request27)) {
      if (wire.current.version != 1) error = EINVAL;
      else {
        out = wire.current.network;
        authLower = wire.current.auth_lower;
        authUpper = wire.current.auth_upper;
        log(6, "wifi-net: join auth lower %x upper %x", authLower, authUpper);
      }
    } else {
      if (wire.legacy.version != 1) error = EINVAL;
      else {
        out = wire.legacy.network;
        authLower = wire.legacy.auth_lower;
        authUpper = wire.legacy.auth_upper;
        log(6, "wifi-net: join auth lower %x upper %x", authLower, authUpper);
      }
    }
  }
  memset(&wire, 0, sizeof wire);
  return error;
}
// The regulatory country as the access points announce it (802.11d: the Country element, id 7, of the strongest network that has one),
// falling back to the last valid country seen across cache clears, else "XX".
void country(char cc[3]) {
  char found[3] = { 0, 0, 0 };
  int best = -200;
  nw_bss_info b;
  for (int i = 0, n = nw_wifi_bss_count(); i < n; ++i) {
    if (nw_wifi_bss_get(i, &b) || b.signal_dbm <= best) continue;
    char cand[3];
    if (wifi_proto_extract_country_ie(b.ie, b.ie_len, cand) && !(cand[0] == 'X' && cand[1] == 'X')) {
      found[0] = cand[0]; found[1] = cand[1]; found[2] = 0;
      best = b.signal_dbm;
    }
  }
  if (found[0]) {
    state_lock();
    gLastCountry[0] = found[0]; gLastCountry[1] = found[1]; gLastCountry[2] = 0;
    state_unlock();
    cc[0] = found[0]; cc[1] = found[1]; cc[2] = 0;
    return;
  }
  state_lock();
  cc[0] = gLastCountry[0]; cc[1] = gLastCountry[1]; cc[2] = 0;
  state_unlock();
  if (cc[0] == 'X' && cc[1] == 'X') {
    char fw[3] = { 'X', 'X', 0 };
    nw_wifi_country_get(fw);
    if (fw[0] >= 'A' && fw[0] <= 'Z' && fw[1] >= 'A' && fw[1] <= 'Z') {
      cc[0] = fw[0]; cc[1] = fw[1]; cc[2] = 0;
    }
  }
}
int map_state(unsigned s) { switch (s) { case NW_STA_SCANNING: return 1; case NW_STA_AUTH: return 2; case NW_STA_ASSOC: case NW_STA_KEYS: return 3; case NW_STA_UP: return 4; default: return 0; } }

// ---- serialized control-plane command queue (Round 1 standardization) ----
// All mutating Apple80211 operations (power, scan, associate, disassociate, abort-scan,
// cache-clear) execute strictly FIFO on a single kernel worker thread ("wifi-cmd") so they
// never race each other or overwrite Ath12kWifi's one-slot station command box.
enum WifiCmdKind {
  kCmdPower = 1,
  kCmdScan = 2,
  kCmdConnect = 3,
  kCmdDisconnect = 4,
  kCmdAbortScan = 5,
  kCmdClearCache = 6,
};

struct WifiCmd {
  WifiCmd *next;
  WifiCmdKind kind;
  bool done;
  int rc;
  // Power
  bool want_power;
  // Scan
  int scan_op;
  uint32_t scan_type;
  uint32_t ssid_len;
  uint8_t ssid[32];
  uint32_t mhz_count;
  uint32_t mhz[SHENG_WIFI_SCAN_FREQUENCIES];
  // Connect
  bool has_bssid;
  uint8_t bssid[6];
  bool has_key;
  bool modern;
  bool user_initiated;
  uint32_t key_len;
  uint32_t key_cipher;
  uint32_t auth_lower;
  uint32_t auth_upper;
  char pass[65];
};

WifiCmd *gCmdHead, *gCmdTail;

// Disconnect and wait for lower station teardown (< NW_STA_AUTH) on the serialized command worker.
int drain_disconnect_worker(unsigned timeout_ms) {
  WifiActions act{};
  bool proceed = false;
  state_lock();
  const uint32_t gen = wifi_sm_disconnect_begin(&gSm, &act, &proceed);
  if (proceed) { gConnectedBssValid = false; gConnectedApPhyCaps = WIFI_PHY_NONE; }
  state_unlock();
  if (!proceed) {
    log(6, "wifi-net: a disconnect request is not carried out (wifi-aj=2)");
    return 0;
  }
  update_if_baudrate(false, 0u, WIFI_PHY_NONE);
  nw_wifi_disconnect();
  sheng_wifi_wake();
  log(6, "wifi-net: explicit link down");
  execute_actions(act);
  for (unsigned waited = 0; waited < timeout_ms; waited += 10) {
    nw_wifi_status current; nw_wifi_status_get(&current);
    if (current.state < NW_STA_AUTH && !nw_wifi_teardown_pending()) {
      state_lock();
      wifi_sm_disconnect_finish(&gSm, gen);
      state_unlock();
      return 0;
    }
    IOSleep(10);
  }
  log(4, "wifi-net: disconnect did not drain within %u ms", timeout_ms);
  return ETIMEDOUT;
}

int exec_cmd(WifiCmd &c) {
  switch (c.kind) {
  case kCmdPower: {
    nw_wifi_status rawNow; nw_wifi_status_get(&rawNow);
    const uint64_t now = continuous_ms();
    WifiActions act{};
    bool needDisconnect = false;
    bool powerNoop = false;
    state_lock();
    powerNoop = wifi_sm_power_is_noop(&gSm, c.want_power, rawNow.state == NW_STA_OFF);
    if (!powerNoop) {
      wifi_sm_power_begin(&gSm, c.want_power, rawNow.state >= NW_STA_AUTH, now, &act, &needDisconnect);
      gConnectedBssValid = false;
      gConnectedApPhyCaps = WIFI_PHY_NONE;
    }
    const uint32_t pgen = gSm.power_gen;
    state_unlock();
    if (powerNoop) {
      log(6, "wifi-net: power set %u noop (sta %u gen %u)", c.want_power ? 1u : 0u, rawNow.state, pgen);
      post_event(kEvPowerChanged, nullptr, 0);
      return 0;
    }
    if (!c.want_power) {
      update_if_baudrate(false, 0u, WIFI_PHY_NONE);
      if (needDisconnect) {
        nw_wifi_disconnect();
        sheng_wifi_wake();
        log(6, "wifi-net: explicit link down (power off)");
      }
      execute_actions(act);
      nw_wifi_power(false);
      if (sheng_wifi_awdl_radio_power) sheng_wifi_awdl_radio_power(0);
      sheng_wifi_wake();
      // Wait for firmware radio-off settle so a back-to-back OFF->ON toggle never races it.
      IOSleep(100);
      for (unsigned waited = 100; waited < 500; waited += 10) {
        nw_wifi_status cur; nw_wifi_status_get(&cur);
        if (cur.state == NW_STA_OFF) break;
        IOSleep(10);
      }
    } else {
      execute_actions(act);
      nw_wifi_power(true);
      if (sheng_wifi_awdl_radio_power) sheng_wifi_awdl_radio_power(1);
      sheng_wifi_wake();
      // Give WCN7850 vdev time to complete radio-on before wifid follows kEvPowerChanged with a scan.
      IOSleep(250);
      for (unsigned waited = 250; waited < 1500; waited += 20) {
        nw_wifi_status cur; nw_wifi_status_get(&cur);
        if (cur.state != NW_STA_OFF) break;
        IOSleep(20);
      }
    }
    WifiActions doneAct{};
    state_lock();
    wifi_sm_power_finish(&gSm, c.want_power, &doneAct);
    state_unlock();
    nw_wifi_status after; nw_wifi_status_get(&after);
    log(6, "wifi-net: power set %u done: sta %u gen %u", c.want_power ? 1u : 0u, after.state, pgen);
    execute_actions(doneAct);
    return 0;
  }
  case kCmdScan: {
    nw_wifi_status raw; nw_wifi_status_get(&raw);
    const uint64_t now = continuous_ms();
    const int totalHeld = nw_wifi_bss_count();
    const int freshHeld = fresh_bss_count();
    {
      static unsigned said;
      if (said++ < 200)
        log(6, "wifi-net: scan request: op %d type %u, ssid %u, ch %u (%u..%u), %d fresh/%d held",
            c.scan_op, c.scan_type, c.ssid_len, c.mhz_count,
            c.mhz_count ? c.mhz[0] : 0u, c.mhz_count ? c.mhz[c.mhz_count - 1] : 0u,
            freshHeld, totalHeld);
    }
    WifiActions act{};
    bool goOnAir = false, merged = false;
    state_lock();
    const int smRc = wifi_sm_scan_begin_ex(&gSm, c.scan_type == kScanTypeCached, c.ssid_len > 0,
                                           c.scan_type == 2u,
                                           raw.state >= NW_STA_AUTH && raw.state < NW_STA_UP,
                                           raw.state == NW_STA_UP, freshHeld > 0,
                                           c.mhz_count ? c.mhz : nullptr, c.mhz_count,
                                           now, &act, &goOnAir, &merged);
    const enum WifiRadioState radio = gSm.radio;
    uint32_t cooldownMs = 0;
    if (!smRc && goOnAir && !merged) {
      cooldownMs = wifi_sm_scan_cooldown_ms(&gSm, now, FUXI_WIFI_SCAN_COOLDOWN_MS);
      if (cooldownMs) gSm.scan_cooldown_waits++;
    }
    state_unlock();
    if (smRc == -1) return ENETDOWN;
    if (smRc == -2) return EBUSY;
    execute_actions(act);
    if (!goOnAir) {
      if (c.scan_type == kScanTypeCached) {
        log(6, "wifi-net: scan type 3 cached (%d fresh): %s", freshHeld,
            (act.bits & WIFI_ACT_SCHED_CACHED_TIMER) ? "scheduling scan-done" : "on-air scan already running");
      } else {
        static unsigned answered;
        if (++answered <= 8 || answered % 64 == 0)
          log(6, "wifi-net: scan %u while joined/asleep: answered from the cache", answered);
      }
      return 0;
    }
    if (cooldownMs) IOSleep(cooldownMs);
    const uint64_t airNow = cooldownMs ? continuous_ms() : now;
    // Never pass (nullptr, 0) to WCN7850: an unbounded every-band scan traverses all DFS + 6 GHz
    // regulatory channels and takes 8.7-15.8 s (exceeding Settings/CoreWiFi's 12 s scan timeout).
    // Fall back to our bounded 2.4 + 5 GHz channel table (<= 32 channels, ~1.5 s).
    uint32_t fallbackMhz[SHENG_WIFI_SCAN_FREQUENCIES];
    const uint32_t *scanMhz = c.mhz_count ? c.mhz : nullptr;
    uint32_t scanMhzCount = c.mhz_count;
    if (!scanMhzCount) {
      size_t supCount = 0;
      const uint16_t *sup = wifi_proto_supported_mhz(&supCount);
      if (sup && supCount) {
        if (supCount > SHENG_WIFI_SCAN_FREQUENCIES) supCount = SHENG_WIFI_SCAN_FREQUENCIES;
        for (size_t i = 0; i < supCount; ++i) fallbackMhz[i] = sup[i];
        scanMhz = fallbackMhz;
        scanMhzCount = static_cast<uint32_t>(supCount);
      }
    }
    const int result = nw_wifi_scan_frequencies(
        c.ssid_len && c.ssid_len <= 32 ? c.ssid : nullptr, c.ssid_len <= 32 ? c.ssid_len : 0,
        scanMhz, scanMhzCount);
    state_lock();
    const bool wasOnAir = gSm.scan == WIFI_SCAN_ON_AIR;
    // Do not let passive background scans (type 2, e.g. locationd) mark air->every_ms and suppress
    // subsequent active Settings Wi-Fi scans (type 1).
    wifi_sm_scan_on_air_result_ex(&gSm, result, merged, c.mhz_count ? c.mhz : nullptr, c.mhz_count,
                                  airNow, c.scan_type != 2u);
    state_unlock();
    if (result && !merged && wasOnAir) {
      // If the firmware refuses an on-air scan, release wifid from waiting on kEvScanDone
      // until the 22 s watchdog by answering from cache immediately.
      WifiActions failAct{}; failAct.bits |= WIFI_ACT_POST_SCAN_DONE;
      execute_actions(failAct);
      static unsigned failShown;
      if (failShown++ < 64) log(4, "wifi-net: on-air scan failed (%d): scan done posted from cache (fresh=%d)", result, fresh_bss_count());
    }
    if (result) {
      log(4, "wifi-net: scan rejected by module (%d, radio=%u sta=%u)", result, radio, raw.state);
      return ENETDOWN;
    }
    sheng_wifi_wake();
    return 0;
  }
  case kCmdConnect: {
    state_lock();
    const enum WifiRadioState radio0 = gSm.radio;
    const enum WifiLinkState link0 = gSm.link;
    state_unlock();
    if (radio0 != WIFI_RADIO_ON) return ENETDOWN;
    // Consult both state machine and lower snapshot: any active link or pending teardown drains first.
    nw_wifi_status current; nw_wifi_status_get(&current);
    if (current.state >= NW_STA_AUTH || link0 != WIFI_LINK_IDLE) {
      log(6, "wifi-net: switching network: draining sta %u link %u", current.state, link0);
      const int drainErr = drain_disconnect_worker(2000);
      if (drainErr) return drainErr;
    }
    WifiActions act{};
    uint32_t assocGen = 0;
    const uint64_t now = continuous_ms();
    state_lock();
    const int smRc = wifi_sm_join_begin(&gSm, c.modern, c.has_key, c.auth_lower, c.auth_upper,
                                        c.user_initiated, now, &act, &assocGen);
    if (!smRc) { gConnectedBssValid = false; gConnectedApPhyCaps = WIFI_PHY_NONE; }
    state_unlock();
    if (smRc) return ENETDOWN;
    execute_actions(act);
    log(6, "wifi-net: join: modern %u, ssid length %u, bssid given %d, key length %u cipher %u gen %u",
        c.modern ? 1u : 0u, c.ssid_len, c.has_bssid ? 1 : 0, c.key_len, c.key_cipher, assocGen);
    const int r = nw_wifi_connect(c.ssid, c.ssid_len, c.has_bssid ? c.bssid : nullptr,
                                  c.has_key ? c.pass : nullptr, c.has_key ? c.key_len : 0);
    if (!r) {
      sheng_wifi_wake();
      return 0;
    }
    state_lock();
    wifi_sm_join_submit_failed(&gSm, assocGen);
    state_unlock();
    return EINVAL;
  }
  case kCmdDisconnect: {
    log(6, "wifi-net: leave");
    (void)drain_disconnect_worker(1500);
    return 0;
  }
  case kCmdAbortScan: {
    WifiActions act{};
    state_lock();
    const enum WifiScanState before = gSm.scan;
    wifi_sm_abort_scan(&gSm, &act);
    const enum WifiScanState after = gSm.scan;
    state_unlock();
    execute_actions(act);
    log(6, "wifi-net: abort scan (scan %u -> %u)", before, after);
    return 0;
  }
  case kCmdClearCache: {
    const uint64_t now = continuous_ms();
    state_lock();
    wifi_sm_clear_cache(&gSm, now);
    state_unlock();
    log(6, "wifi-net: scan cache cleared");
    return 0;
  }
  }
  return EOPNOTSUPP;
}

void wifiCmdThread(void *, wait_result_t) {
  thread_set_thread_name(current_thread(), "wifi-cmd");
  for (;;) {
    IOLockLock(gCmdLock);
    while (!gCmdHead) IOLockSleep(gCmdLock, &gCmdHead, THREAD_UNINT);
    WifiCmd *cmd = gCmdHead;
    gCmdHead = cmd->next;
    if (!gCmdHead) gCmdTail = nullptr;
    cmd->next = nullptr;
    if (gCmdQueued) --gCmdQueued;
    IOLockUnlock(gCmdLock);

    const int rc = exec_cmd(*cmd);

    IOLockLock(gCmdLock);
    cmd->rc = rc;
    cmd->done = true;
    ++gCmdCompleted;
    IOLockWakeup(gCmdLock, cmd, true);
    IOLockUnlock(gCmdLock);
  }
}

int submit_cmd(WifiCmd &cmd) {
  cmd.next = nullptr;
  cmd.done = false;
  cmd.rc = 0;
  if (!gCmdLock || !__atomic_load_n(&gCmdThreadReady, __ATOMIC_ACQUIRE)) {
    if (gInlineCmdLock) IOLockLock(gInlineCmdLock);
    const int rc = exec_cmd(cmd);
    if (gInlineCmdLock) IOLockUnlock(gInlineCmdLock);
    return rc;
  }
  IOLockLock(gCmdLock);
  if (gCmdTail) gCmdTail->next = &cmd; else gCmdHead = &cmd;
  gCmdTail = &cmd;
  ++gCmdEnqueued;
  if (++gCmdQueued > gCmdPeak) gCmdPeak = gCmdQueued;
  IOLockWakeup(gCmdLock, &gCmdHead, true);
  while (!cmd.done) IOLockSleep(gCmdLock, &cmd, THREAD_UNINT);
  const int rc = cmd.rc;
  IOLockUnlock(gCmdLock);
  return rc;
}

int apple80211(bool set, apple80211req &rq) {
  const int type = rq.req_type;
  // (not on the stack: the largest answer is 4824 bytes)
  union Out { uint8_t raw[5120]; channels_list chans; scan_result res; };
  Out *outp = static_cast<Out *>(IOMallocData(sizeof(Out)));
  if (!outp) return ENOMEM;
  memset(outp, 0, sizeof(Out));
  struct Free { Out *p; ~Free() { IOFreeData(p, sizeof(Out)); } } freeOut{outp};
  Out &out = *outp;
  uint32_t *w = reinterpret_cast<uint32_t *>(out.raw);
  if (set) {
    switch (type) {
    case kPower: {
      uint32_t in[6] = {};
      bool wantPower = false;
      if (rq.req_len > 0 && rq.req_data) {
        if (copy_in(rq, in, sizeof in)) return EFAULT;
        wantPower = in[2] != 0;
      } else {
        wantPower = rq.req_val != 0;
      }
      log(6, "wifi-net: power set %u (len=%u val=%d in=%u/%u/%u)", wantPower ? 1u : 0u, rq.req_len, rq.req_val, in[0], in[1], in[2]);
      WifiCmd cmd{};
      cmd.kind = kCmdPower;
      cmd.want_power = wantPower;
      return submit_cmd(cmd);
    }
    case kScanReq: case kScanReqMultiple: {
      // Copy & validate scan parameters on the caller thread before entering the serialized command queue.
      uint32_t ssidLength = 0, scanType = 0, frequencies = 0, mhz[SHENG_WIFI_SCAN_FREQUENCIES]; const uint8_t *ssid = nullptr;
      if (type == kScanReq) {
        const uint32_t copied = SHENG_WIFI_SCAN_ONE_CHANNELS + SHENG_WIFI_SCAN_CHANNELS_READ * SHENG_WIFI_SCAN_CHANNEL_ENTRY;
        if (copy_in(rq, out.raw, copied)) return EFAULT;
        memcpy(&ssidLength, out.raw + 16, 4); ssid = out.raw + 20; memcpy(&scanType, out.raw + 0x34, 4);
        frequencies = sheng_wifi_scan_frequencies(out.raw, rq.req_len < copied ? rq.req_len : copied, SHENG_WIFI_SCAN_ONE_CHANNEL_COUNT,
                                                  SHENG_WIFI_SCAN_ONE_CHANNELS, mhz);
      } else {
        const uint32_t copied = SHENG_WIFI_SCAN_MULTIPLE_CHANNELS + SHENG_WIFI_SCAN_CHANNELS_READ * SHENG_WIFI_SCAN_CHANNEL_ENTRY;
        static_assert(0x900 >= SHENG_WIFI_SCAN_MULTIPLE_CHANNELS + SHENG_WIFI_SCAN_CHANNELS_READ * SHENG_WIFI_SCAN_CHANNEL_ENTRY &&
                      0x900 + sizeof(sheng_wifi_scan_multiple) <= sizeof(Out), "parsed names fit behind the request");
        if (copy_in(rq, out.raw, copied)) return EFAULT;
        sheng_wifi_scan_multiple *names = reinterpret_cast<sheng_wifi_scan_multiple *>(out.raw + 0x900);
        const uint32_t held = rq.req_len < copied ? rq.req_len : copied;
        const int bad = sheng_wifi_scan_multiple_parse(out.raw, held, names);
        if (!bad) frequencies = sheng_wifi_scan_frequencies(out.raw, held, SHENG_WIFI_SCAN_MULTIPLE_CHANNEL_COUNT, SHENG_WIFI_SCAN_MULTIPLE_CHANNELS, mhz);
        if (bad) return EINVAL;
        scanType = names->scan_type; sheng_wifi_scan_multiple_target(names, &ssid, &ssidLength);
      }
      WifiCmd cmd{};
      cmd.kind = kCmdScan;
      cmd.scan_op = type;
      cmd.scan_type = scanType;
      if (ssid && ssidLength && ssidLength <= 32) {
        cmd.ssid_len = ssidLength;
        memcpy(cmd.ssid, ssid, ssidLength);
      }
      cmd.mhz_count = frequencies <= SHENG_WIFI_SCAN_FREQUENCIES ? frequencies : SHENG_WIFI_SCAN_FREQUENCIES;
      if (cmd.mhz_count) memcpy(cmd.mhz, mhz, cmd.mhz_count * sizeof(uint32_t));
      return submit_cmd(cmd);
    }
    case kAssociate: {
      assoc_parameters a{};
      uint32_t authLower = 0, authUpper = 0;
      struct Clear { assoc_parameters &p; ~Clear() { memset(&p, 0, sizeof p); } } clear{a};
      int error = copy_association(rq, a, authLower, authUpper); if (error) return error;
      if (!a.ssid_length || a.ssid_length > 32 || a.key_length > 64) return EINVAL;
      // The station accepts open networks, WPA passphrases and a 32-byte PMK.
      // Do not silently interpret an unknown cipher as a password or an open network.
      if (a.key_length && !((a.key_cipher == 6 && a.key_length == 32) ||
                            (a.key_cipher == 10 && a.key_length >= 8 && a.key_length <= 63))) {
        log(4, "wifi-net: join unsupported cipher=%u key_len=%u auth=%x/%x",
            a.key_cipher, a.key_length, authLower, authUpper);
        return EINVAL;
      }
      WifiCmd cmd{};
      struct ClearCmd { WifiCmd &c; ~ClearCmd() { memset(c.pass, 0, sizeof c.pass); } } clearCmd{cmd};
      cmd.kind = kCmdConnect;
      cmd.ssid_len = a.ssid_length;
      memcpy(cmd.ssid, a.ssid, a.ssid_length);
      cmd.has_bssid = (a.bssid[0] | a.bssid[1] | a.bssid[2] | a.bssid[3] | a.bssid[4] | a.bssid[5]) != 0;
      if (cmd.has_bssid) memcpy(cmd.bssid, a.bssid, 6);
      cmd.has_key = a.key_length != 0 && a.key_length <= 64;
      cmd.modern = (rq.req_len == sizeof(assoc_request27));
      cmd.user_initiated = true;
      cmd.key_cipher = a.key_cipher;
      cmd.key_len = a.key_length;
      cmd.auth_lower = authLower;
      cmd.auth_upper = authUpper;
      if (cmd.has_key) {
        if (a.key_cipher == 6 && a.key_length == 32) {
          static const char hex[] = "0123456789abcdef";
          for (int i = 0; i < 32; i++) {
            cmd.pass[2 * i] = hex[a.key[i] >> 4];
            cmd.pass[2 * i + 1] = hex[a.key[i] & 15];
          }
          cmd.key_len = 64;
        } else {
          memcpy(cmd.pass, a.key, a.key_length);
        }
      }
      return submit_cmd(cmd);
    }
    case kDisassociate: case kDeauth: {
      WifiCmd cmd{};
      cmd.kind = kCmdDisconnect;
      return submit_cmd(cmd);
    }
    case kScanCacheClear: {
      WifiCmd cmd{};
      cmd.kind = kCmdClearCache;
      return submit_cmd(cmd);
    }
    case kCountryCode: {
      char cc[4] = {};
      if (rq.req_len >= 2 && rq.req_data && !copy_in(rq, cc, sizeof cc)) {
        if (cc[0] >= 'A' && cc[0] <= 'Z' && cc[1] >= 'A' && cc[1] <= 'Z' && !(cc[0] == 'X' && cc[1] == 'X')) {
          state_lock();
          gLastCountry[0] = cc[0]; gLastCountry[1] = cc[1]; gLastCountry[2] = 0;
          state_unlock();
        }
      }
      return 0;
    }
    case kLocale: case kPowerSave: case kAuthType: case kCipherKey: return 0;
    case kVirtualIfCreate: {
      if (!gAwdlEnabled) return EOPNOTSUPP;
      uint32_t role = static_cast<uint32_t>(rq.req_val);
      if (rq.req_data && rq.req_len >= 16u) {
        uint32_t hdr[4] = {};
        if (copy_in(rq, hdr, sizeof hdr)) return EFAULT;
        role = hdr[3];
      }
      return (role == kAwdlVirtRole) ? 0 : EOPNOTSUPP;
    }
    case kVirtualIfDelete:
    case kGatewayAddress:
      return gAwdlEnabled ? 0 : EOPNOTSUPP;
    case kVirtualIfState: {
      if (rq.req_len != sizeof gVirtualIfState || !rq.req_data) return EINVAL;
      uint32_t vif[5] = {};
      if (copy_in(rq, vif, sizeof vif)) return EFAULT;
      memcpy(gVirtualIfState, vif, sizeof gVirtualIfState);
      return 0;
    }
    case kAbortScan: {
      WifiCmd cmd{};
      cmd.kind = kCmdAbortScan;
      return submit_cmd(cmd);
    }
    case kEventFilter: {
      if (rq.req_len != sizeof(WifiAppleEventFilter) || !rq.req_data) return EINVAL;
      WifiAppleEventFilter f{};
      if (copy_in(rq, &f, sizeof f)) return EFAULT;
      state_lock();
      gEventFilter = f;
      state_unlock();
      static unsigned filterLogged;
      if (filterLogged++ < 8) {
        log(6, "wifi-net: event filter set (enable=%u bits=%u)",
            static_cast<unsigned>(f.enable), wifi_proto_event_filter_popcount(&f));
      }
      return 0;
    }
    default: return EOPNOTSUPP;
    }
  }
  // Read-only GET requests never wait on the serialized command queue; they read a microsecond
  // snapshot of WifiControlState + nw_wifi_status.
  nw_wifi_status st; visible_status(st);
  state_lock();
  const bool keyed = gSm.keyed;
  const int32_t assocResult = gSm.assoc_result;
  const uint32_t apPhyCaps = gConnectedApPhyCaps;
  const uint32_t effectiveState = wifi_sm_effective_apple_state(&gSm, static_cast<uint32_t>(map_state(st.state)));
  uint32_t authLower = 0, authUpper = 0;
  wifi_sm_auth_type(&gSm, &authLower, &authUpper);
  state_unlock();
  switch (type) {
  case kPower: {
    nw_wifi_status raw; nw_wifi_status_get(&raw);
    state_lock();
    const bool on = wifi_sm_radio_reported_on(&gSm, raw.state == NW_STA_OFF);
    state_unlock();
    w[0] = 1; w[1] = 1; w[2] = on ? 1 : 0;
    return copy_out(rq, w, 24);
  }
  case kState: return answer_value(rq, effectiveState);
  case kOpMode: return answer_value(rq, 1);   // station
  case kAuthType: w[0] = 1; w[1] = authLower; w[2] = authUpper; w[3] = 0; return copy_out(rq, w, 16);
  case kPowerSave: return answer_value(rq, 0);
  case kCardCaps: {
    sheng_wifi_caps_fill(out.raw);
    uint32_t capsLen = SHENG_WIFI_CAPS_BYTES;
    if (gAwdlEnabled) {
      if (rq.req_len >= kAwdlCapsExtBytes) capsLen = kAwdlCapsExtBytes;
      out.raw[4] |= 0x01u;                         // bit 32: APPLE80211_CAP_AWDL
      out.raw[9] &= static_cast<uint8_t>(~0x01u);  // bit 72: APPLE80211_CAP_NAN stays off
    }
    return answer_bytes(rq, out.raw, capsLen);   // WifiScan.h
  }
  case kPhyMode:
    w[0] = 1;
    w[1] = WIFI_PHY_SUPPORTED_MASK;
    w[2] = wifi_proto_active_phy_mode(st.state == NW_STA_UP, st.freq_mhz, st.tx_rate_100kbps, apPhyCaps);
    return copy_out(rq, w, 12);
  case kSsid: if (st.state < NW_STA_ASSOC) return ENOENT; return answer_bytes(rq, st.ssid, st.ssid_len);
  case kBssid: if (st.state < NW_STA_ASSOC) return ENOENT; return answer_bytes(rq, st.bssid, 6);
  case kChannel: if (st.state < NW_STA_AUTH) return ENOENT; w[0] = 1; fill_channel(*reinterpret_cast<channel *>(out.raw + 4), st.freq_mhz); return copy_out(rq, w, 16);
  case kRssiBounds: {
    WifiAppleRssiBounds bounds{};
    wifi_proto_fill_rssi_bounds(&bounds);
    return copy_out(rq, &bounds, sizeof bounds);
  }
  case kRssi: case kNoise: {   // {version, radios, unit (0: dBm), per chain[4], aggregate, extension per chain[4], its aggregate}
    if (type == kRssi && st.state != NW_STA_UP) return ENOENT;
    int32_t rssi = static_cast<int32_t>(st.signal_dbm);
    if (type == kRssi && rssi >= 0) {
      state_lock();
      rssi = gSm.last_rssi_dbm < 0 ? gSm.last_rssi_dbm : -60;
      state_unlock();
    }
    const uint32_t v = static_cast<uint32_t>(type == kRssi ? rssi : -95);
    w[0] = 1; w[1] = 1; w[2] = 0; for (int i = 3; i < 13; i++) w[i] = v; return copy_out(rq, w, 13 * 4); }
  case kRate: return answer_value(rq, st.state == NW_STA_UP ? st.tx_rate_100kbps / 10 : 0);
  case kTxPower: return answer_value(rq, 15);
  case kLocale: { char cc[3]; country(cc); return answer_value(rq, wifi_proto_locale_from_country(cc)); }
  case kDriverVersion: case kHardwareVersion: { const char *v = type == kDriverVersion ? "nativewifi 1" : "WCN7850"; strlcpy(reinterpret_cast<char *>(out.raw), v, 256); return copy_out(rq, out.raw, 256); }
  case kCountryCode: { char cc[3]; country(cc); return answer_bytes(rq, cc, 3); }   // the two letters and a NUL (the daemon asks with a 3-byte buffer)
  case kAssociateResult: return answer_value(rq, static_cast<uint32_t>(assocResult));
  case kSupportedChannels: case kHwSupportedChannels: {
    out.chans.version = 1;
    size_t chCount = 0;
    const uint16_t *known = wifi_proto_supported_mhz(&chCount);
    unsigned n = 0;
    for (size_t i = 0; i < chCount && n < 401; ++i) {
      wifi_proto_fill_channel(&out.chans.list[n], known[i]);
      out.chans.list[n].flags |= 0x80;
      n++;
    }
    out.chans.count = n;
    return copy_out(rq, &out.chans, sizeof out.chans); }
  case kScanResult: {
    // Snapshot cursor and cache epoch under gStateLock; scan BSS table unlocked to avoid lock nesting with Ath12kWifi.
    state_lock();
    uint32_t cursor = gSm.scan_cursor;
    const uint32_t scanGen = gSm.scan_gen;
    const uint64_t cleared = gSm.cache_cleared_ms;
    uint32_t shown = gSm.results_shown;
    if (cursor == 0 || gScanDedupGen != scanGen) {
      wifi_scan_dedup_reset(&gScanDedup);
      gScanDedupGen = scanGen;
    }
    state_unlock();
    WifiControlState staleCheck{}; staleCheck.cache_cleared_ms = cleared;
    nw_bss_info b; const int count = nw_wifi_bss_count(); const uint64_t now = continuous_ms();
    bool shouldLog = false;
    for (;;) {
      if (cursor >= static_cast<unsigned>(count) || nw_wifi_bss_get(static_cast<int>(cursor), &b)) {
        static unsigned drained;
        if (cursor > 0 && drained++ < 200) log(6, "wifi-net: scan results drained (%u cursor/%d held)", cursor, count);
        state_lock();
        if (gSm.scan_gen == scanGen) {
          gSm.scan_cursor = 0;
          wifi_scan_dedup_reset(&gScanDedup);
        }
        state_unlock();
        return EIO;
      }   // after the last record
      cursor++;
      if (wifi_sm_is_bss_stale(&staleCheck, b.age_ms, now)) continue;
      bool duplicate = false;
      state_lock();
      if (gSm.scan_gen == scanGen) {
        if (gScanDedupGen != scanGen) {
          wifi_scan_dedup_reset(&gScanDedup);
          gScanDedupGen = scanGen;
        }
        duplicate = wifi_scan_dedup_seen_or_add(&gScanDedup, b.bssid);
        if (!duplicate) {
          gSm.scan_cursor = cursor;
          if (gSm.results_shown < 24) { ++gSm.results_shown; shouldLog = true; }
        }
      } else if (shown < 24) {
        shouldLog = true;
      }
      state_unlock();
      if (!duplicate) break;
    }
    fill_result(out.res, b, rq.req_len);
    if (shouldLog) log(6, "wifi-net: scan result %u: %u MHz, %d dBm, %.*s", cursor, b.freq_mhz, b.signal_dbm, b.ssid_len, reinterpret_cast<const char *>(b.ssid));
    return copy_out(rq, &out.res, sizeof out.res); }
  case kCurrentNetwork: {
    if (st.state < NW_STA_ASSOC) return ENOENT;
    state_lock();
    const int32_t savedRssi = gSm.last_rssi_dbm;
    state_unlock();
    auto resolveRssi = [&](int32_t bssRssi) -> int16_t {
      if (st.signal_dbm < 0) return static_cast<int16_t>(st.signal_dbm);
      if (bssRssi < 0) return static_cast<int16_t>(bssRssi);
      return static_cast<int16_t>(savedRssi < 0 ? savedRssi : -60);
    };
    nw_bss_info b; const int count = nw_wifi_bss_count();
    for (int i = 0; i < count; i++) if (!nw_wifi_bss_get(i, &b) && !memcmp(b.bssid, st.bssid, 6)) {
      const uint32_t detectedCaps = wifi_proto_detect_ie_phy_caps(b.ie, b.ie_len);
      state_lock();
      gConnectedBss = b;
      gConnectedBssValid = true;
      gConnectedApPhyCaps = detectedCaps;
      state_unlock();
      fill_result(out.res, b, rq.req_len);
      const int16_t curRssi = resolveRssi(b.signal_dbm);
      out.res.rssi = curRssi;
      out.res.snr = static_cast<int16_t>(wifi_proto_snr_from_rssi(curRssi, -95));
      return copy_out(rq, &out.res, sizeof out.res);
    }
    bool haveCached = false;
    state_lock();
    if (gConnectedBssValid && !memcmp(gConnectedBss.bssid, st.bssid, 6)) {
      b = gConnectedBss;
      haveCached = true;
    }
    state_unlock();
    if (haveCached) {
      b.age_ms = 0;
      fill_result(out.res, b, rq.req_len);
      const int16_t curRssi = resolveRssi(b.signal_dbm);
      out.res.rssi = curRssi;
      out.res.snr = static_cast<int16_t>(wifi_proto_snr_from_rssi(curRssi, -95));
      return copy_out(rq, &out.res, sizeof out.res);
    }
    uint64_t nowNs = 0; absolutetime_to_nanoseconds(mach_continuous_time(), &nowNs);
    const int16_t curRssi = resolveRssi(0);
    wifi_proto_synthesize_current_network(&out.res, reinterpret_cast<const uint8_t *>(st.ssid),
                                          static_cast<uint8_t>(st.ssid_len <= 32 ? st.ssid_len : 32),
                                          reinterpret_cast<const uint8_t *>(st.bssid), st.freq_mhz,
                                          curRssi, keyed, nowNs, rq.req_len);
    return copy_out(rq, &out.res, sizeof out.res); }
  default: return EOPNOTSUPP;
  }
}

// if_ioctl's interface argument for a request whose data is a kernel buffer (wifi_kernel_request).
static const ifnet_t kKernelRequest = reinterpret_cast<ifnet_t>(static_cast<uintptr_t>(1));
errno_t if_ioctl(ifnet_t ifp, unsigned long cmd, void *data) {
  switch (cmd) {
  case SIOCGA80211: case SIOCSA80211: {
    apple80211req *rq = static_cast<apple80211req *>(data);
    if (ifp != kKernelRequest) rq->req_kernel = 0;   // the caller of an ioctl owns those bytes
    const uint32_t len = rq->req_len; const int32_t val = rq->req_val;
    int e = apple80211(cmd == SIOCSA80211, *rq);
    // every request with its answer, for the first few hundred; then a type's first one only
    static unsigned shown; const int type = rq->req_type; const bool first = type >= 0 && type < 256 && !(gLogged[type / 32] & (1u << (type % 32)));
    if (type >= 0 && type < 256) gLogged[type / 32] |= 1u << (type % 32);
    const bool joinState = type == kAssociate || type == kAssociateResult || type == kAuthType || type == kState || type == kDisassociate || type == kPower;
    if (joinState) {
      nw_wifi_status current; visible_status(current);
      state_lock();
      const WifiControlState snap = gSm;
      state_unlock();
      log(6, "wifi-net: state op %d %c ret %d sta %u r%u/s%u/l%u pending %u res %d rssi %d", type,
          cmd == SIOCSA80211 ? 'S' : 'G', e, current.state, snap.radio, snap.scan, snap.link,
          snap.join_pending ? 1u : 0u, snap.assoc_result, current.signal_dbm);
    }
    // (uc: through the interface's user client, which hands the caller this result; ioctl: the caller sees -1 and errno)
    if (shown < 300 || first || joinState) { ++shown; log(6, "wifi-net: request %u: %s type %d %s len %u val %d -> %d (len %u val %d)", shown, ifp == kKernelRequest ? "uc" : "ioctl", type, cmd == SIOCSA80211 ? "set" : "get", len, val, e, rq->req_len, rq->req_val); }
    return e;
  }
  case SIOCGIFMEDIA: {
    struct ifmediareq *m = static_cast<struct ifmediareq *>(data);
    nw_wifi_status st; visible_status(st);
    // the framework lists wireless interfaces by this media type
    m->ifm_current = IFM_IEEE80211 | IFM_AUTO; m->ifm_mask = 0; m->ifm_status = IFM_AVALID | (st.state == NW_STA_UP ? IFM_ACTIVE : 0);
    m->ifm_active = IFM_IEEE80211 | IFM_AUTO; m->ifm_count = 1;
    return 0;
  }
  case SIOCSIFFLAGS: case SIOCSIFMTU: case SIOCADDMULTI: case SIOCDELMULTI: case SIOCSIFADDR: case SIOCDIFADDR: case SIOCSIFMEDIA: return 0;
  default: { static unsigned said; if (said++ < 16) log(6, "wifi-net: interface request %lx not handled", cmd); return EOPNOTSUPP; }
  }
}

// ---- registry entries (see the top of the file in the build: the classes are registered late) ----
}  // namespace
#if !SHENG_WIFI_ETHERNET

namespace {
ifnet_t gAwdlIf;
uint8_t gAwdlMac[6];
bool gAwdlLink;
bool gAwdlIfUp;
int (*gAwdlOutput)(mbuf_t);
int (*gAwdlRequest)(unsigned long, void *);
int (*gAwdlKernelRequest)(unsigned long, void *, void *, uint32_t);
IOLock *gAwdlEventPipeLock;

IOLock *awdlEventPipeLock() {
  IOLock *lock = __atomic_load_n(&gAwdlEventPipeLock, __ATOMIC_ACQUIRE);
  if (lock) return lock;
  IOLock *candidate = IOLockAlloc();
  if (!candidate) return nullptr;
  if (!__atomic_compare_exchange_n(&gAwdlEventPipeLock, &lock, candidate, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
    IOLockFree(candidate);
    return lock;
  }
  return candidate;
}

bool fuxiAwdlBootEnabled() {
  unsigned enabled = 1;
  PE_parse_boot_argn("awdl", &enabled, sizeof enabled);
  return enabled != 0;
}
}  // namespace

class IO80211APIUserClient;
namespace {
IO80211APIUserClient *gAwdlEventPipeClients;
}  // namespace

// Native Apple80211 IOUserClient for awdl0 (IOServiceOpen type 0): delivers
// IOConnectCallStructMethod requests (selector 0), shared-memory event pipe
// ring setup/teardown (selectors 2, 3, 4 + clientMemoryForType 1 & 2), and
// capability probes (selectors 1, 5, 7) to wifip2pd / sharingd / wifid.
class IO80211APIUserClient : public IOUserClient {
  OSDeclareDefaultStructors(IO80211APIUserClient);
  enum { kInputSize = 0x3c30, kRequestAt = 0x3c08, kDataAt = 8, kDataMax = 0x3c00 };
  bool administrator = false;
  IOBufferMemoryDescriptor *eventRingBuffer = nullptr;
  IOBufferMemoryDescriptor *eventRingState = nullptr;
  OSAsyncReference64 eventAsyncRef = {};
  bool eventHaveAsyncRef = false;
  bool eventPipeRegistered = false;
  uint16_t eventSeq = 0;
  IO80211APIUserClient *eventPipeNext = nullptr;

 public:
  bool initWithTask(task_t owningTask, void *securityID, UInt32 type) APPLE_KEXT_OVERRIDE {
    if (!IOUserClient::initWithTask(owningTask, securityID, type)) return false;
    administrator = clientHasPrivilege(securityID, kIOClientPrivilegeAdministrator) == kIOReturnSuccess;
    return true;
  }
  void haltEventPipe() {
    OSAsyncReference64 oldRef = {};
    bool releaseOld = false;
    IOLock *lock = __atomic_load_n(&gAwdlEventPipeLock, __ATOMIC_ACQUIRE);
    if (lock) {
      IOLockLock(lock);
      if (eventPipeRegistered) {
        for (IO80211APIUserClient **cur = &gAwdlEventPipeClients; *cur; cur = &(*cur)->eventPipeNext) {
          if (*cur == this) {
            *cur = eventPipeNext;
            break;
          }
        }
        eventPipeNext = nullptr;
        eventPipeRegistered = false;
      }
      if (eventHaveAsyncRef) {
        memcpy(oldRef, eventAsyncRef, sizeof(oldRef));
        memset(eventAsyncRef, 0, sizeof(eventAsyncRef));
        eventHaveAsyncRef = false;
        releaseOld = true;
      }
      IOLockUnlock(lock);
    }
    if (releaseOld) releaseAsyncReference64(oldRef);
  }
  IOReturn initEventPipe() {
    IOLock *lock = awdlEventPipeLock();
    if (!lock) return kIOReturnNoMemory;
    IOBufferMemoryDescriptor *ring = nullptr;
    IOBufferMemoryDescriptor *state = nullptr;
    IOLockLock(lock);
    const bool needAlloc = !eventRingBuffer || !eventRingState;
    IOLockUnlock(lock);
    if (needAlloc) {
      const IOOptionBits memOpts = static_cast<IOOptionBits>(kIODirectionInOut) |
                                   static_cast<IOOptionBits>(kIOMemoryKernelUserShared);
      ring = IOBufferMemoryDescriptor::inTaskWithOptions(
          kernel_task, memOpts, SHENG_AWDL_IOUC_RING_BYTES, page_size);
      state = IOBufferMemoryDescriptor::inTaskWithOptions(
          kernel_task, memOpts, SHENG_AWDL_IOUC_STATE_BYTES, page_size);
      if (!ring || !state) {
        OSSafeReleaseNULL(ring);
        OSSafeReleaseNULL(state);
        return kIOReturnNoMemory;
      }
    }
    IOLockLock(lock);
    if (!eventRingBuffer && ring) {
      eventRingBuffer = ring;
      ring = nullptr;
    }
    if (!eventRingState && state) {
      eventRingState = state;
      state = nullptr;
    }
    if (eventRingBuffer) memset(eventRingBuffer->getBytesNoCopy(), 0, eventRingBuffer->getLength());
    if (eventRingState) memset(eventRingState->getBytesNoCopy(), 0, eventRingState->getLength());
    eventSeq = 0;
    if (!eventPipeRegistered) {
      eventPipeNext = gAwdlEventPipeClients;
      gAwdlEventPipeClients = this;
      eventPipeRegistered = true;
    }
    IOLockUnlock(lock);
    OSSafeReleaseNULL(ring);
    OSSafeReleaseNULL(state);
    return kIOReturnSuccess;
  }
  IOReturn registerEventAsync(IOExternalMethodArguments *args) {
    if (!args || !args->asyncReference || args->asyncWakePort == MACH_PORT_NULL) return kIOReturnBadArgument;
    IOLock *lock = awdlEventPipeLock();
    if (!lock) return kIOReturnNoMemory;
    OSAsyncReference64 nextRef = {};
    const uint32_t count = args->asyncReferenceCount < kOSAsyncRef64Count ? args->asyncReferenceCount : kOSAsyncRef64Count;
    memcpy(nextRef, args->asyncReference, count * sizeof(io_user_reference_t));
    OSAsyncReference64 oldRef = {};
    bool releaseOld = false;
    IOLockLock(lock);
    if (eventHaveAsyncRef) {
      memcpy(oldRef, eventAsyncRef, sizeof(oldRef));
      releaseOld = true;
    }
    memcpy(eventAsyncRef, nextRef, sizeof(eventAsyncRef));
    eventHaveAsyncRef = true;
    if (!eventPipeRegistered && eventRingBuffer && eventRingState) {
      eventPipeNext = gAwdlEventPipeClients;
      gAwdlEventPipeClients = this;
      eventPipeRegistered = true;
    }
    IOLockUnlock(lock);
    if (releaseOld) releaseAsyncReference64(oldRef);
    return kIOReturnSuccess;
  }
  void pushAwdlEventLocked(uint32_t code, const void *payload, size_t length, uint64_t sec, uint64_t usec) {
    if (!eventRingBuffer || !eventRingState) return;
    uint8_t *ring = static_cast<uint8_t *>(eventRingBuffer->getBytesNoCopy());
    auto *state = static_cast<volatile sheng_awdl_iouc_ring_state *>(eventRingState->getBytesNoCopy());
    if (!ring || !state) return;
    if (sheng_awdl_iouc_ring_write(ring, static_cast<uint32_t>(eventRingBuffer->getLength()),
                                   state, &eventSeq, code, "awdl0", payload, length, sec, usec) &&
        eventHaveAsyncRef) {
      sendAsyncResult64WithOptions(eventAsyncRef, kIOReturnSuccess, nullptr, 0, kIOUserNotifyOptionCanDrop);
    }
  }
  IO80211APIUserClient *nextEventPipeClient() const { return eventPipeNext; }
  IOReturn clientMemoryForType(UInt32 type, IOOptionBits *options, IOMemoryDescriptor **memory) APPLE_KEXT_OVERRIDE {
    if (!options || !memory) return kIOReturnUnsupported;
    IOLock *lock = __atomic_load_n(&gAwdlEventPipeLock, __ATOMIC_ACQUIRE);
    if (!lock) return kIOReturnNotReady;
    IOReturn rc = kIOReturnBadArgument;
    IOLockLock(lock);
    if (type == 1 && eventRingBuffer) {
      *options = kIOMapReadOnly;
      eventRingBuffer->retain();
      *memory = eventRingBuffer;
      rc = kIOReturnSuccess;
    } else if (type == 2 && eventRingState) {
      *options = 0;
      eventRingState->retain();
      *memory = eventRingState;
      rc = kIOReturnSuccess;
    }
    IOLockUnlock(lock);
    return rc;
  }
  IOReturn clientClose() APPLE_KEXT_OVERRIDE {
    haltEventPipe();
    terminate();
    return kIOReturnSuccess;
  }
  void free() APPLE_KEXT_OVERRIDE {
    haltEventPipe();
    OSSafeReleaseNULL(eventRingBuffer);
    OSSafeReleaseNULL(eventRingState);
    IOUserClient::free();
  }
  static IOReturn answerByte(IOExternalMethodArguments *args, uint8_t value) {
    if (!args->structureOutput || args->structureOutputSize < 1) return kIOReturnBadArgument;
    *static_cast<uint8_t *>(args->structureOutput) = value;
    args->structureOutputSize = 1;
    return kIOReturnSuccess;
  }
  IOReturn request(IOExternalMethodArguments *args) {
    int (*handler)(unsigned long, void *, void *, uint32_t) = gAwdlKernelRequest;
    if (!handler) return ENXIO;
    uint8_t *input = static_cast<uint8_t *>(IOMallocData(kInputSize));
    if (!input) return kIOReturnNoMemory;
    IOReturn result = kIOReturnBadArgument;
    bool have = false;
    if (IOMemoryDescriptor *in = args->structureInputDescriptor) {
      if (in->getLength() == kInputSize && in->prepare() == kIOReturnSuccess) {
        have = in->readBytes(0, input, kInputSize) == kInputSize;
        in->complete();
      }
    } else if (args->structureInput && args->structureInputSize == kInputSize) {
      memcpy(input, args->structureInput, kInputSize);
      have = true;
    }
    if (have) {
      uint32_t code = 0, sent = 0, length = 0;
      memcpy(&code, input, 4);
      memcpy(&sent, input + 4, 4);
      memcpy(&length, input + kRequestAt + 24, 4);
      const bool set = code == SIOCSA80211;
      const uint32_t room = args->structureOutputDescriptor ? args->structureOutputDescriptorSize : args->structureOutputSize;
      if (!length) {
        if (set) length = sent;
        else if (sent) length = sent < room ? sent : room;
        else if (room > 4) length = room < kDataMax ? room : static_cast<uint32_t>(kDataMax);
        memcpy(input + kRequestAt + 24, &length, 4);
      }
      if ((set || code == SIOCGA80211) && length <= kDataMax && sent <= kDataMax) {
        if (set && !administrator) {
          static unsigned privLog;
          if (privLog++ < 8) log(4, "wifi-awdl: uc set rejected (not admin)");
          result = kIOReturnNotPrivileged;
        } else {
          if (sent < length) memset(input + kDataAt + sent, 0, length - sent);
          result = static_cast<IOReturn>(handler(code, input + kRequestAt, input + kDataAt, length));
          if (!result && !set) {
            uint32_t value = 0;
            memcpy(&value, input + kRequestAt + 20, 4);
            memcpy(&length, input + kRequestAt + 24, 4);
            if (length > kDataMax) length = kDataMax;
            const void *from = length ? static_cast<const void *>(input + kDataAt) : &value;
            const uint32_t bytes = length ? length : 4;
            if (IOMemoryDescriptor *out = args->structureOutputDescriptor) {
              const uint32_t n = bytes < args->structureOutputDescriptorSize ? bytes : args->structureOutputDescriptorSize;
              if (out->prepare() != kIOReturnSuccess) result = kIOReturnVMError;
              else {
                if (out->writeBytes(0, from, n) != n) result = kIOReturnVMError;
                else args->structureOutputDescriptorSize = n;
                out->complete();
              }
            } else if (args->structureOutput) {
              const uint32_t n = bytes < args->structureOutputSize ? bytes : args->structureOutputSize;
              memcpy(args->structureOutput, from, n);
              args->structureOutputSize = n;
            }
          }
        }
      }
    }
    IOFreeData(input, kInputSize);
    return result;
  }
  IOReturn externalMethod(uint32_t selector, IOExternalMethodArguments *args,
                          IOExternalMethodDispatch *, OSObject *, void *) APPLE_KEXT_OVERRIDE {
    switch (selector) {
    case 0: return request(args);
    case 1: return answerByte(args, 1);
    case 2: return registerEventAsync(args);
    case 3: return initEventPipe();
    case 4:
      haltEventPipe();
      return kIOReturnSuccess;
    case 5: return answerByte(args, 1);
    case 7: return answerByte(args, 0);
    default: return kIOReturnUnsupported;
    }
  }
};
OSDefineMetaClassAndStructors(IO80211APIUserClient, IOUserClient);

class IO80211Controller : public IOService { OSDeclareDefaultStructors(IO80211Controller); };
OSDefineMetaClassAndStructors(IO80211Controller, IOService);
class IONetworkInterface : public IOService { OSDeclareDefaultStructors(IONetworkInterface); };
OSDefineMetaClassAndStructors(IONetworkInterface, IOService);
// The system's network configuration and wireless daemon tell a wireless interface by its class name.
class IO80211Interface : public IONetworkInterface {
  OSDeclareDefaultStructors(IO80211Interface);
 public:
  IOReturn newUserClient(task_t, void *, UInt32 type, OSDictionary *, IOUserClient **) APPLE_KEXT_OVERRIDE {
    static unsigned said; if (said++ < 4) log(6, "wifi-net: a user client of type %u was asked for: none offered (ioctl path)", static_cast<unsigned>(type));
    return kIOReturnUnsupported;
  }
};
OSDefineMetaClassAndStructors(IO80211Interface, IONetworkInterface);

class IO80211P2PInterface : public IO80211Interface {
  OSDeclareDefaultStructors(IO80211P2PInterface);
 public:
  IOReturn newUserClient(task_t owningTask, void *securityID, UInt32 type, OSDictionary *, IOUserClient **handler) APPLE_KEXT_OVERRIDE {
    if (type != 0 || !handler) return kIOReturnUnsupported;
    if (!gAwdlKernelRequest) return kIOReturnNotReady;
    IO80211APIUserClient *client = OSTypeAlloc(IO80211APIUserClient);
    if (!client || !client->initWithTask(owningTask, securityID, type)) {
      OSSafeReleaseNULL(client);
      return kIOReturnNoMemory;
    }
    if (!client->attach(this)) { client->release(); return kIOReturnError; }
    if (!client->start(this)) { client->detach(this); client->release(); return kIOReturnError; }
    *handler = client;
    return kIOReturnSuccess;
  }
};
OSDefineMetaClassAndStructors(IO80211P2PInterface, IO80211Interface);

// IONetworkStack + IONetworkStackUserClient are defined and registered early by NetworkStackProbe.cpp
// (so configd's InterfaceNamer always sees IONetworkStack even when Wi-Fi is disabled or firmware is absent).
extern "C" void fuxi_network_stack_probe(void);

namespace {

IO80211Controller *gWlanController;

IOService *publish(IOService *service, IOService *provider, const char *name) {
  if (!service || !service->attach(provider)) { OSSafeReleaseNULL(service); return nullptr; }
  service->setName(name);
  if (!service->start(provider)) { service->detach(provider); service->release(); return nullptr; }
  service->registerService();
  return service;
}
void publish_registry(const char *ifname) {
  IOService *platform = IOService::getPlatform();
  fuxi_network_stack_probe();
  IO80211Controller *controller = OSTypeAlloc(IO80211Controller);
  IO80211Interface *wlan = OSTypeAlloc(IO80211Interface);
  if (!platform || !controller || !wlan || !controller->init() || !wlan->init()) { OSSafeReleaseNULL(controller); OSSafeReleaseNULL(wlan); log(3, "wifi-net: registry objects not made"); return; }
  if (OSData *mac = OSData::withBytes(gMac, 6)) { controller->setProperty("IOMACAddress", mac); mac->release(); }
  controller->setProperty("IOBuiltin", true);
  controller = static_cast<IO80211Controller *>(publish(controller, platform, "ShengWLANController"));
  if (!controller) { wlan->release(); log(3, "wifi-net: the controller did not start"); return; }
  gWlanController = controller;  // retain held for lifetime of controller
  wlan->setProperty("IOInterfaceName", ifname); wlan->setProperty("BSD Name", ifname); wlan->setProperty("IOInterfaceNamePrefix", "en");
  if (OSNumber *n = OSNumber::withNumber(static_cast<unsigned long long>(IFT_ETHER), 32)) { wlan->setProperty("IOInterfaceType", n); n->release(); }
  if (OSNumber *n = OSNumber::withNumber(0ULL, 32)) { wlan->setProperty("IOInterfaceUnit", n); n->release(); }
  wlan->setProperty("IOBuiltin", true); wlan->setProperty("IOPrimaryInterface", true); wlan->setProperty("IO80211InterfaceRole", "Infrastructure");
  if (!publish(wlan, controller, "ShengWLAN")) log(3, "wifi-net: the interface service did not start"); else wlan->release();
}

errno_t awdl_if_output(ifnet_t, mbuf_t m) {
  int (*output)(mbuf_t) = gAwdlOutput;
  if (output) return static_cast<errno_t>(output(m));
  if (m) mbuf_freem(m);
  return ENOBUFS;
}

errno_t awdl_if_ioctl(ifnet_t ifp, unsigned long cmd, void *data) {
  switch (cmd) {
  case SIOCGA80211: case SIOCSA80211: {
    int (*request)(unsigned long, void *) = gAwdlRequest;
    if (!request || !data) return ENXIO;
    return static_cast<errno_t>(request(cmd, data));
  }
  case SIOCGIFMEDIA: {
    struct ifmediareq *m = static_cast<struct ifmediareq *>(data);
    m->ifm_current = IFM_IEEE80211 | IFM_AUTO;
    m->ifm_mask = 0;
    m->ifm_status = IFM_AVALID | (gAwdlLink ? IFM_ACTIVE : 0);
    m->ifm_active = IFM_IEEE80211 | IFM_AUTO;
    m->ifm_count = 1;
    return 0;
  }
  case SIOCSIFFLAGS: {
    const bool up = ifp && ((ifnet_flags(ifp) & IFF_UP) != 0);
    if (up != gAwdlIfUp) {
      gAwdlIfUp = up;
      if (sheng_wifi_awdl_radio_power) sheng_wifi_awdl_radio_power(up ? 1 : 0);
    }
    return 0;
  }
  case SIOCSIFMTU: case SIOCADDMULTI: case SIOCDELMULTI: case SIOCSIFADDR: case SIOCDIFADDR: case SIOCSIFMEDIA: return 0;
  default: return EOPNOTSUPP;
  }
}

void post_awdl_link(bool up) {
  gAwdlLink = up;
  if (!gAwdlIf) return;
  ifnet_set_flags(gAwdlIf, up ? IFF_RUNNING : 0, IFF_RUNNING);
  struct { struct net_event_data data; } payload; memset(&payload, 0, sizeof payload);
  payload.data.if_family = IFNET_FAMILY_ETHERNET; payload.data.if_unit = 0;
  snprintf(payload.data.if_name, sizeof payload.data.if_name, "awdl");
  struct kev_msg msg; memset(&msg, 0, sizeof msg);
  msg.vendor_code = KEV_VENDOR_APPLE; msg.kev_class = KEV_NETWORK_CLASS;
  msg.kev_subclass = KEV_DL_SUBCLASS; msg.event_code = up ? KEV_DL_LINK_ON : KEV_DL_LINK_OFF;
  msg.dv[0].data_length = sizeof payload; msg.dv[0].data_ptr = &payload;
  sheng_kev_post(&msg);
}

void publish_awdl0(const uint8_t primary_mac[6]) {
  if (gAwdlIf || !gWlanController || !primary_mac) return;
  memcpy(gAwdlMac, primary_mac, 6);
  // Matches Ath12kWifi nw_p2p_derive_mac(primary, 1) and WifiAwdlCore.h sheng_awdl_derive_mac().
  gAwdlMac[0] = static_cast<uint8_t>(((gAwdlMac[0] ^ 0x04u) & 0xfcu) | 0x02u);

  struct ifnet_init_eparams p; memset(&p, 0, sizeof p);
  p.ver = IFNET_INIT_CURRENT_VERSION; p.len = sizeof p;
  p.flags = IFNET_INIT_LEGACY | IFNET_INIT_NX_NOAUTO;
  p.name = "awdl"; p.unit = 0;
  p.family = IFNET_FAMILY_ETHERNET; p.subfamily = IFNET_SUBFAMILY_WIFI; p.type = IFT_ETHER;
  p.output = awdl_if_output; p.demux = ether_demux; p.add_proto = ether_add_proto;
  p.del_proto = ether_del_proto; p.check_multi = ether_check_multi; p.framer = ether_frameout;
  p.ioctl = awdl_if_ioctl; p.event = if_event_stub;
  static const uint8_t bcast[6] = { 0xff, 0xff, 0xff, 0xff, 0xff, 0xff };
  p.broadcast_addr = bcast; p.broadcast_len = 6;
  ifnet_t ifp = nullptr;
  errno_t e = ifnet_allocate_extended(&p, &ifp);
  if (e || !ifp) { log(3, "wifi-awdl: ifnet allocation failed: %d", e); return; }
  ifnet_set_mtu(ifp, 1500);
  ifnet_set_flags(ifp, IFF_BROADCAST | IFF_SIMPLEX | IFF_MULTICAST, 0xffff);
  ifnet_set_baudrate(ifp, 1000000000ULL);
  ifnet_set_hdrlen(ifp, 14);
  ifnet_set_addrlen(ifp, 6);
  // IFEF_LOCALNET_PRIVATE | IFEF_IPV6_ND6ALT | IFEF_RESTRICTED_RECV | IFEF_AWDL | IFEF_NOACKPRI
  constexpr uint32_t kAwdlEflags = 0x003e0000u;
  ifnet_set_eflags(ifp, kAwdlEflags, kAwdlEflags);
  e = ifnet_attach(ifp, nullptr);
  if (e) { log(3, "wifi-awdl: ifnet attach failed: %d", e); ifnet_release(ifp); return; }
  ifnet_set_lladdr(ifp, gAwdlMac, 6);
  e = bpf_attach(ifp, DLT_EN10MB, 14, nullptr, nullptr);
  if (e) log(4, "wifi-awdl: bpf attach failed: %d", e);
  gAwdlIf = ifp;
  gAwdlIfUp = true;
  ifnet_set_flags(ifp, IFF_UP, IFF_UP);

  IO80211P2PInterface *p2p = OSTypeAlloc(IO80211P2PInterface);
  if (!p2p || !p2p->init()) {
    OSSafeReleaseNULL(p2p);
    log(3, "wifi-awdl: IO80211P2PInterface alloc failed");
    return;
  }
  p2p->setProperty("IOInterfaceName", "awdl0");
  p2p->setProperty("BSD Name", "awdl0");
  p2p->setProperty("IOInterfaceNamePrefix", "awdl");
  if (OSNumber *n = OSNumber::withNumber(static_cast<unsigned long long>(IFT_ETHER), 32)) { p2p->setProperty("IOInterfaceType", n); n->release(); }
  if (OSNumber *n = OSNumber::withNumber(0ULL, 32)) { p2p->setProperty("IOInterfaceUnit", n); n->release(); }
  if (OSData *mac = OSData::withBytes(gAwdlMac, 6)) { p2p->setProperty("IOMACAddress", mac); mac->release(); }
  p2p->setProperty("IOBuiltin", true);
  p2p->setProperty("IO80211VirtualInterfaceRole", "AirLink");
  p2p->setProperty("NativeSandboxGrantProcess", "wifid,airportd,sharingd,wifivelocityd,wifip2pd,rapportd");
  if (!publish(p2p, gWlanController, "ShengAWDL")) {
    log(3, "wifi-awdl: IO80211P2PInterface did not start");
    return;
  }
  p2p->release();
  gAwdlEnabled = true;
  log(6, "wifi-awdl: awdl0 is up, mac %02x:%02x:%02x:%02x:%02x:%02x, eflags 0x%x",
      gAwdlMac[0], gAwdlMac[1], gAwdlMac[2], gAwdlMac[3], gAwdlMac[4], gAwdlMac[5],
      static_cast<unsigned>(ifnet_eflags(ifp)));
}

}  // namespace

extern "C" bool sheng_ethernet_awdl_attach(int (*output)(mbuf_t), int (*request)(unsigned long, void *),
                                           int (*kernelRequest)(unsigned long, void *, void *, uint32_t)) {
  if (!gAwdlIf || !output) return false;
  gAwdlLink = false;
  gAwdlRequest = request;
  gAwdlKernelRequest = kernelRequest;
  gAwdlOutput = output;
  post_awdl_link(false);
  return true;
}
extern "C" void sheng_ethernet_awdl_link(bool up) { post_awdl_link(up); }
extern "C" ifnet_t sheng_ethernet_awdl_ifnet(void) { return gAwdlIf; }
extern "C" bool sheng_ethernet_awdl_mac(uint8_t out[6]) {
  if (!gAwdlIf || !out) return false;
  memcpy(out, gAwdlMac, 6);
  return true;
}
extern "C" void sheng_ethernet_awdl_post_event(uint32_t code, const void *payload, size_t length) {
  IOLock *lock = __atomic_load_n(&gAwdlEventPipeLock, __ATOMIC_ACQUIRE);
  if (!lock) return;
  clock_sec_t sec = 0;
  clock_usec_t usec = 0;
  clock_get_calendar_microtime(&sec, &usec);
  IOLockLock(lock);
  for (IO80211APIUserClient *c = gAwdlEventPipeClients; c; c = c->nextEventPipeClient()) {
    c->pushAwdlEventLocked(code, payload, length, static_cast<uint64_t>(sec), static_cast<uint64_t>(usec));
  }
  IOLockUnlock(lock);
}
#endif  // !SHENG_WIFI_ETHERNET
namespace {

// en0's IPv4 addresses and packet counts, for the log.
void log_traffic() {
  if (!gIf) return;
  char text[64] = "none"; ifaddr_t *list = nullptr;
  if (!ifnet_get_address_list_family(gIf, &list, AF_INET) && list) {
    if (list[0]) { struct sockaddr_in a; memset(&a, 0, sizeof a);
      if (!ifaddr_address(list[0], reinterpret_cast<struct sockaddr *>(&a), sizeof a)) { const uint8_t *b = reinterpret_cast<const uint8_t *>(&a.sin_addr); snprintf(text, sizeof text, "%u.%u.%u.%u", b[0], b[1], b[2], b[3]); } }
    ifnet_free_address_list(list); }
  struct ifnet_stats_param stats; memset(&stats, 0, sizeof stats); ifnet_stat(gIf, &stats);
  char tx[160]; nw_wifi_tx_reasons(tx, sizeof tx);
  log(6, "wifi-net: en0 address %s, packets in %llu out %llu; frames to the stack %u, refused %u (last %d)", text, static_cast<unsigned long long>(stats.packets_in),
      static_cast<unsigned long long>(stats.packets_out), gRxFrames, gRxErrors, gRxLastError);
  log(6, "wifi-net: tx %s", tx);
  log(6, "wifi-net: in arp %u ip4 %u dhcp %u ip6 %u other %u", gKindsIn.arp, gKindsIn.ip4, gKindsIn.dhcp, gKindsIn.ip6, gKindsIn.other);
  log(6, "wifi-net: out arp %u ip4 %u dhcp %u ip6 %u other %u", gKindsOut.arp, gKindsOut.ip4, gKindsOut.dhcp, gKindsOut.ip6, gKindsOut.other);
  log(6, "wifi-net: input stalls %u, kicks %u, cleared after a kick %u, longest %u s", gStall.count, gStall.kicks, gStall.cleared, gStall.longest);
  log(6, "wifi-net: rx no buffer %u, chained %u, longest frame %u; tx refused %u", gRxNoBuffer, gRxChains, gRxLongest, gTxRefused);
  log(6, "wifi-net: rx batches %u largest %u", gRxBatches, gRxLargestBatch);
  log(6, "wifi-net: batch 1:%u 2:%u 4:%u 8:%u 16:%u 32:%u 64:%u", gRxBatchSizes[0], gRxBatchSizes[1], gRxBatchSizes[2], gRxBatchSizes[3],
      gRxBatchSizes[4], gRxBatchSizes[5], gRxBatchSizes[6]);
  if (gRxProfile) {
    // Of the WiFi thread's time (WifiProbe's "worker ... active-permille"): what this side of a received frame takes.
    uint64_t alloc = 0, copy = 0, input = 0;
    absolutetime_to_nanoseconds(gRxTime.alloc, &alloc); absolutetime_to_nanoseconds(gRxTime.copy, &copy); absolutetime_to_nanoseconds(gRxTime.input, &input);
    log(6, "wifi-net: rx time ms: buffers %llu copy %llu input %llu", static_cast<unsigned long long>(alloc / 1000000),
        static_cast<unsigned long long>(copy / 1000000), static_cast<unsigned long long>(input / 1000000));
    log(6, "wifi-net: tcp segments in order %u, ahead of a gap %u, late %u", gTcp.inOrder, gTcp.ahead, gTcp.late);
    log(6, "wifi-net: tcp gaps closed after <2ms %u <10ms %u <50ms %u <150ms %u more %u", gTcp.closed[0], gTcp.closed[1], gTcp.closed[2],
        gTcp.closed[3], gTcp.closed[4]);
    // Where the interface's input thread stands at this moment (its frames are those of its last switch away from a processor).
    char where[240];
    if (!boot_kthread_report("dlil_input_en0", where, sizeof where))
      for (size_t at = 0, n = strlen(where); at < n; at += 80) log(6, "wifi-net: input at %u: %.80s", static_cast<unsigned>(at / 80), where + at);
  }
  nw_buffer_stats buffers{}; nw_wifi_buffer_stats_get(&buffers);
  log(6, "wifi-net: buffers live %llu peak %llu dma-alloc %llu failed %llu",
      static_cast<unsigned long long>(buffers.live_dma), static_cast<unsigned long long>(buffers.peak_dma),
      static_cast<unsigned long long>(buffers.dma_allocations), static_cast<unsigned long long>(buffers.allocation_failures));
  log(6, "wifi-net: buffers clones %llu cow %llu expand %llu copied-bytes %llu",
      static_cast<unsigned long long>(buffers.clones), static_cast<unsigned long long>(buffers.cow),
      static_cast<unsigned long long>(buffers.expansions), static_cast<unsigned long long>(buffers.copied_bytes));
  log(6, "wifi-net: dma pool hits %llu misses %llu cached %llu bytes in %llu blocks",
      static_cast<unsigned long long>(buffers.pool_hits), static_cast<unsigned long long>(buffers.pool_misses),
      static_cast<unsigned long long>(buffers.pool_cached_bytes), static_cast<unsigned long long>(buffers.pool_cached_blocks));
  log(6, "wifi-net: rx bulk allocations %u pressure retries %u", gRxBulkAllocations, gRxAllocRetries);
  nw_wifi_status curSt{}; visible_status(curSt);
  state_lock();
  const WifiControlState sm = gSm;
  const uint32_t apCaps = gConnectedApPhyCaps;
  state_unlock();
  const uint32_t activePhy = wifi_proto_active_phy_mode(curSt.state == NW_STA_UP, curSt.freq_mhz,
                                                        curSt.tx_rate_100kbps, apCaps);
  uint32_t enq = 0, done = 0, peak = 0;
  if (gCmdLock) { IOLockLock(gCmdLock); enq = gCmdEnqueued; done = gCmdCompleted; peak = gCmdPeak; IOLockUnlock(gCmdLock); }
  log(6, "wifi-net: sm r%u/s%u/l%u %s %u.%uM g=%u/%u/%u tr=%u/%u/%u st=%u/%u/%u to=%u/%u c=%u/%u cmd=%u/%u(%u)",
      sm.radio, sm.scan, sm.link, wifi_proto_phy_name(activePhy), curSt.tx_rate_100kbps / 10u, curSt.tx_rate_100kbps % 10u,
      sm.power_gen, sm.scan_gen, sm.assoc_gen,
      sm.transitions_power, sm.transitions_scan, sm.transitions_link,
      sm.stale_scan_dropped, sm.stale_assoc_dropped, sm.stale_link_dropped,
      sm.scan_timeouts, sm.join_timeouts, sm.scan_cooldown_waits, sm.sleep_scans_suppressed, enq, done, peak);
}

// The interface's input thread made runnable and then never run while frames kept coming (i468: from 231 s on, a priority 81 thread with no
// stack, so the DHCP answers never reached the client and the lease was lost). Checked every second: on a stall where that thread is, and
// every processor asked to check its ASTs again, which is what a preemption signal that never arrived would have done.
void check_input() {
  static uint64_t lastIn; static uint32_t lastFrames; static unsigned stalled;
  struct ifnet_stats_param stats; memset(&stats, 0, sizeof stats); ifnet_stat(gIf, &stats);
  const bool moving = stats.packets_in != lastIn, offered = gRxFrames != lastFrames;
  lastIn = stats.packets_in; lastFrames = gRxFrames;
  if (moving) {
    if (stalled) { if (gStall.kicked) gStall.cleared++; log(6, "wifi-net: input moves again after %u s%s", stalled, gStall.kicked ? " and a kick" : ""); }
    stalled = 0; gStall.kicked = false; return;
  }
  if (!offered) return;   // nothing new handed over: an idle link, not a stall
  if (++stalled > gStall.longest) gStall.longest = stalled;
  if (stalled == 1) gStall.count++;
  if (stalled > 3) return;   // reported and kicked twice; the per-ten-seconds line keeps the counts
  char where[240];
  if (boot_kthread_report("dlil_input_en0", where, sizeof where)) log(6, "wifi-net: input thread not found");
  else for (size_t at = 0, n = strlen(where); at < n; at += 90) log(6, "wifi-net: input thread %u: %.90s", static_cast<unsigned>(at / 90), where + at);
  if (stalled < 2) return;   // one quiet second can be a slow thread
  char cpus[240]; const unsigned sent = boot_cpu_kick(cpus, sizeof cpus); gStall.kicks++; gStall.kicked = true;
  for (size_t at = 0, n = strlen(cpus); at < n; at += 90) log(6, "wifi-net: kick %u (%u sent) %u: %.90s", gStall.kicks, sent, static_cast<unsigned>(at / 90), cpus + at);
}

// IOKit's busy services: the network configuration waits for IOKit to be quiet before it names interfaces, and the wireless daemon waits
// for that. Logged each round until the registry is quiet once; leaves first (a busy service whose children are all quiet).
void log_busy() {
  static bool quietSeen; if (quietSeen) return;
  IOService *root = IOService::getServiceRoot(); if (!root) return;
  const UInt32 busy = root->getBusyState();
  if (!busy) { quietSeen = true; log(6, "wifi-net: IOKit is quiet"); return; }
  char line[110]; int at = snprintf(line, sizeof line, "wifi-net: IOKit busy %u:", static_cast<unsigned>(busy)); unsigned shown = 0;
  if (IORegistryIterator *it = IORegistryIterator::iterateOver(gIOServicePlane, kIORegistryIterateRecursively)) {
    while (OSObject *o = it->getNextObject()) {
      IOService *svc = OSDynamicCast(IOService, o); if (!svc || !svc->getBusyState()) continue;
      bool busyChild = false;
      if (OSIterator *ch = svc->getChildIterator(gIOServicePlane)) { while (OSObject *c = ch->getNextObject()) { IOService *cs = OSDynamicCast(IOService, c); if (cs && cs->getBusyState()) { busyChild = true; break; } } ch->release(); }
      if (busyChild) continue;
      if (at < static_cast<int>(sizeof line) - 2) at += snprintf(line + at, sizeof line - at, " %s(%s)", svc->getName(), svc->getMetaClass()->getClassName());
      if (++shown >= 6) break;
    }
    it->release();
  }
  log(6, "%s", line);
}

// While joined, every 10 s: the address, the packet counts and the kinds of traffic (whoever made the join).
void trafficLog(void *, wait_result_t) {
  uint32_t diagnostics = 0; PE_parse_boot_argn("log-wifi", &diagnostics, sizeof diagnostics);
  for (unsigned second = 1;; ++second) {
    IOSleep(1000); nw_wifi_status st; nw_wifi_status_get(&st);
    age_rx_spares();
    {
      const uint64_t now = continuous_ms();
      WifiActions scanToAct{}, joinToAct{};
      state_lock();
      const bool scanTimedOut = wifi_sm_on_scan_watchdog(&gSm, now, 22000u, &scanToAct);
      const bool joinTimedOut = wifi_sm_on_join_watchdog(&gSm, now, 35000u, &joinToAct);
      if (joinTimedOut) { gConnectedBssValid = false; gConnectedApPhyCaps = WIFI_PHY_NONE; }
      const uint32_t sTo = gSm.scan_timeouts, jTo = gSm.join_timeouts;
      state_unlock();
      if (scanTimedOut) {
        log(4, "wifi-net: on-air scan watchdog fired (timeouts=%u)", sTo);
        execute_actions(scanToAct);
      }
      if (joinTimedOut) {
        log(4, "wifi-net: join watchdog fired (timeouts=%u)", jTo);
        update_if_baudrate(false, 0u, WIFI_PHY_NONE);
        nw_wifi_disconnect();
        sheng_wifi_wake();
        execute_actions(joinToAct);
      }
    }
#if SHENG_WIFI_ETHERNET
    if (!gIf) { gIf = sheng_ethernet_ifnet(); if (!gIf) continue; }
#endif
    if (diagnostics && second % 10 == 0) {
      nw_control_stats control{}; nw_wifi_control_stats_get(&control);
      log(6, "wifi-net: control session %llu opened %llu closed %llu", static_cast<unsigned long long>(control.active_session),
          static_cast<unsigned long long>(control.connections), static_cast<unsigned long long>(control.disconnections));
      log(6, "wifi-net: control rx %u tx %u accepted %llu dispatched %llu last %u status %u", control.rx_items, control.tx_items,
          static_cast<unsigned long long>(control.accepted), static_cast<unsigned long long>(control.dispatched), control.last_operation, control.last_status);
    }
    if (st.state != NW_STA_UP) continue;
    check_input(); if (second % 10 == 0) log_traffic();
  }
}

// Unattended testing: when the firmware container holds a file named join.txt (the network name on the first line, the key on the second) the
// board joins that network by itself once a scan has found it, with the call the wireless daemon's join makes. Without the file nothing happens.
void autoJoin(void *, wait_result_t) {
  char ssid[33] = {}, psk[65] = {};
  const uint8_t *file = nullptr; size_t length = 0;
  if (sheng_wifi_file("join.txt", &file, &length) || !file || !length) { thread_terminate(current_thread()); return; }
  { size_t i = 0, o = 0; while (i < length && file[i] != '\n' && o < 32) ssid[o++] = static_cast<char>(file[i++]);
    while (i < length && file[i] != '\n') ++i; ++i; o = 0;
    while (i < length && file[i] != '\n' && o < 64) psk[o++] = static_cast<char>(file[i++]); }
  const bool hasPsk = psk[0] != 0; const size_t sl = strlen(ssid), pl = strlen(psk);
  uint32_t mode = 0; PE_parse_boot_argn("wifi-aj", &mode, sizeof mode);
  const bool keep = mode == 2;
  state_lock();
  gSm.keep_join = keep;
  state_unlock();
  log(6, "wifi-net: auto join of a network with a %zu byte name and a %zu byte key", sl, pl);
  for (unsigned round = 0; round < 40; ++round) {
    IOSleep(3000);
    log_busy();
    // wifi-aj=2 keeps joining beside the wireless daemon: an unattended run needs the network before that daemon can join one.
    state_lock();
    const bool userControlled = gSm.user_controlled;
    state_unlock();
    if (userControlled && !keep) { log(6, "wifi-net: auto join stops: the wireless daemon took over"); break; }
    nw_wifi_status st; nw_wifi_status_get(&st);
    if (st.state == NW_STA_UP) continue;   // the traffic thread logs the address and the packets
    if (st.state >= NW_STA_AUTH) continue;
    bool found = false; nw_bss_info b;
    for (int i = 0, n = nw_wifi_bss_count(); i < n; ++i)
      if (!nw_wifi_bss_get(i, &b) && b.ssid_len == sl && !memcmp(b.ssid, ssid, sl)) { found = true; break; }
    log(6, "wifi-net: auto join round %u: %d networks seen, wanted one %s", round, nw_wifi_bss_count(), found ? "found" : "not found");
    if (found) {
      WifiCmd cmd{};
      cmd.kind = kCmdConnect;
      cmd.ssid_len = static_cast<uint32_t>(sl);
      memcpy(cmd.ssid, ssid, sl);
      cmd.has_key = hasPsk;
      cmd.user_initiated = false;
      if (hasPsk) { cmd.key_len = static_cast<uint32_t>(pl); memcpy(cmd.pass, psk, pl); }
      const int r = submit_cmd(cmd);
      memset(cmd.pass, 0, sizeof cmd.pass);
      log(6, "wifi-net: auto join requested: %d", r);
    } else {
      WifiCmd cmd{};
      cmd.kind = kCmdScan;
      cmd.scan_op = kScanReq;
      (void)submit_cmd(cmd);
    }
  }
  memset(psk, 0, sizeof psk);
  thread_terminate(current_thread());
}

}  // namespace

// Rows for the board log (none before the network side started): what the receive path handed to the stack, the sizes of its
// batches and, with log-wifi=1, where its time on the WiFi thread went and in which order TCP segments arrived (note_order).
extern "C" unsigned sheng_wifi_rx_rows(char rows[][120], unsigned max) {
  unsigned n = 0;
  if (!gGrp) return 0;
  if (n < max) snprintf(rows[n++], 120, "frames %u refused %u/%d nobuf %u batches %u refills %u retries %u chained %u tx-refused %u", gRxFrames, gRxErrors,
                        gRxLastError, gRxNoBuffer, gRxBatches, gRxBulkAllocations, gRxAllocRetries, gRxChains, gTxRefused);
  if (n < max) snprintf(rows[n++], 120, "batch 1:%u 2:%u 4:%u 8:%u 16:%u 32:%u 64:%u", gRxBatchSizes[0], gRxBatchSizes[1], gRxBatchSizes[2],
                        gRxBatchSizes[3], gRxBatchSizes[4], gRxBatchSizes[5], gRxBatchSizes[6]);
  if (!gRxProfile) return n;
  uint64_t alloc = 0, copy = 0, input = 0;
  absolutetime_to_nanoseconds(gRxTime.alloc, &alloc); absolutetime_to_nanoseconds(gRxTime.copy, &copy); absolutetime_to_nanoseconds(gRxTime.input, &input);
  if (n < max) snprintf(rows[n++], 120, "time ms buffers %llu copy %llu input %llu | tcp in-order %u ahead %u late %u", static_cast<unsigned long long>(alloc / 1000000),
                        static_cast<unsigned long long>(copy / 1000000), static_cast<unsigned long long>(input / 1000000), gTcp.inOrder, gTcp.ahead, gTcp.late);
  if (n < max) snprintf(rows[n++], 120, "tcp gaps closed after <2ms %u <10ms %u <50ms %u <150ms %u more %u", gTcp.closed[0], gTcp.closed[1], gTcp.closed[2],
                        gTcp.closed[3], gTcp.closed[4]);
  return n;
}

static thread_call_t gDisplayPowerCall;
static volatile uint32_t gDisplayPowerWant = 1u;
static void wifiDisplayPowerApply(bool on) {
  if (gStateLock) {
    state_lock();
    wifi_sm_set_display_power(&gSm, on);
    state_unlock();
  }
  if (sheng_wifi_awdl_radio_power) sheng_wifi_awdl_radio_power(on ? 1 : 0);
}
static void wifiDisplayPowerAsync(thread_call_param_t, thread_call_param_t) {
  wifiDisplayPowerApply(__atomic_load_n(&gDisplayPowerWant, __ATOMIC_ACQUIRE) != 0u);
}

// Called once the module has a station interface and a hardware address.
extern "C" void sheng_wifi_net_start(const uint8_t mac[6]) {
  if (gIf) return;
#if SHENG_WIFI_ETHERNET
  if (gGrp) return;   // the ifnet comes later there
#endif
  memcpy(gMac, mac, 6);
  gGrp = lck_grp_alloc_init("wifi-net", LCK_GRP_ATTR_NULL);
  gStateLock = IOLockAlloc();
  gCmdLock = IOLockAlloc();
  gInlineCmdLock = IOLockAlloc();
  wifi_sm_init(&gSm, false);
  wifi_sm_set_display_power(&gSm, __atomic_load_n(&gDisplayAsleep, __ATOMIC_ACQUIRE) == 0u);
  wifi_scan_dedup_reset(&gScanDedup);
  gScanDedupGen = 0;
  gConnectedBssValid = false;
  gConnectedApPhyCaps = WIFI_PHY_NONE;
  gLastBaudrate = 54000000ull;
  gCachedScan = thread_call_allocate(cached_scan_done, nullptr);
  if (!__atomic_load_n(&gDisplayPowerCall, __ATOMIC_ACQUIRE)) {
    thread_call_t call = thread_call_allocate_with_options(
        wifiDisplayPowerAsync, nullptr, THREAD_CALL_PRIORITY_HIGH, THREAD_CALL_OPTIONS_ONCE);
    __atomic_store_n(&gDisplayPowerCall, call, __ATOMIC_RELEASE);
  }
  if (gCmdLock) {
    thread_t cmdThread = nullptr;
    if (kernel_thread_start(wifiCmdThread, nullptr, &cmdThread) == KERN_SUCCESS) {
      __atomic_store_n(&gCmdThreadReady, true, __ATOMIC_RELEASE);
      thread_deallocate(cmdThread);
    }
  }
  { uint32_t diagnostics = 0; PE_parse_boot_argn("log-wifi", &diagnostics, sizeof diagnostics); gRxProfile = diagnostics != 0; }
#if SHENG_WIFI_ETHERNET
  (void)if_event_stub;
  // ShengEthernet starts with the late probes, long before the module's firmware is up; it is waited for a little all the same.
  // Its interface hands the wireless framework's Apple80211 requests to the same handler as the module's own interface elsewhere.
  int (*const request)(unsigned long, void *) = [](unsigned long cmd, void *data) -> int { return if_ioctl(nullptr, cmd, data); };
  // The same request from the interface's user client: the 40-byte request and its data in a kernel buffer of `capacity` bytes.
  int (*const kernelRequest)(unsigned long, void *, void *, uint32_t) = [](unsigned long cmd, void *req, void *buffer, uint32_t capacity) -> int {
    if (cmd != SIOCGA80211 && cmd != SIOCSA80211) return EOPNOTSUPP;
    apple80211req rq; memcpy(&rq, req, sizeof rq);
    rq.req_kernel = 1; rq.req_data = reinterpret_cast<user_addr_t>(buffer);
    if (rq.req_len > capacity) rq.req_len = capacity;
    if (!rq.req_len) rq.req_data = 0;
    const int e = if_ioctl(kKernelRequest, cmd, &rq);
    static_cast<apple80211req *>(req)->req_val = rq.req_val; static_cast<apple80211req *>(req)->req_len = rq.req_len;
    return e;
  };
  bool attached = false;
  for (unsigned waited = 0; !(attached = sheng_ethernet_wifi_attach(ethernet_output, request, kernelRequest)) && waited < 30000; waited += 100) IOSleep(100);
  if (!attached) { log(3, "wifi-net: no Ethernet controller (ethernet=1) to carry the module's frames"); return; }
  gIf = sheng_ethernet_ifnet();
  nw_wifi_set_events(&gEvents);
  { uint32_t aj = 0; PE_parse_boot_argn("wifi-aj", &aj, sizeof aj);
    thread_t t = nullptr; if (aj && kernel_thread_start(autoJoin, nullptr, &t) == KERN_SUCCESS) thread_deallocate(t);
    t = nullptr; if (kernel_thread_start(trafficLog, nullptr, &t) == KERN_SUCCESS) thread_deallocate(t); }
  log(6, "wifi-net: carried by en0 (ShengEthernet), hardware address %02x:%02x:%02x:%02x:%02x:%02x, ifnet %s", mac[0], mac[1], mac[2], mac[3],
      mac[4], mac[5], gIf ? "attached" : "not yet named");
#else
  struct ifnet_init_eparams p; memset(&p, 0, sizeof p);
  p.ver = IFNET_INIT_CURRENT_VERSION; p.len = sizeof p; p.flags = IFNET_INIT_LEGACY | IFNET_INIT_NX_NOAUTO; p.name = "en"; p.unit = 0; p.family = IFNET_FAMILY_ETHERNET; p.subfamily = IFNET_SUBFAMILY_WIFI; p.type = IFT_ETHER;
  p.output = if_output; p.demux = ether_demux; p.add_proto = ether_add_proto; p.del_proto = ether_del_proto; p.check_multi = ether_check_multi; p.framer = ether_frameout;
  p.ioctl = if_ioctl; p.event = if_event_stub; static const uint8_t bcast[6] = { 0xff, 0xff, 0xff, 0xff, 0xff, 0xff }; p.broadcast_addr = bcast; p.broadcast_len = 6;
  // Without NX_NOAUTO the stack puts a compatibility nexus in front of a Wi-Fi "en" interface, and its input no longer goes through the
  // interface's own input thread.
  ifnet_t ifp = nullptr; errno_t e = ifnet_allocate_extended(&p, &ifp);
  if (e || !ifp) { log(3, "wifi-net: ifnet allocation failed: %d", e); return; }
  ifnet_set_mtu(ifp, 1500); ifnet_set_flags(ifp, IFF_BROADCAST | IFF_SIMPLEX | IFF_MULTICAST, 0xffff); ifnet_set_baudrate(ifp, 54000000ULL);
  ifnet_set_hdrlen(ifp, 14); ifnet_set_addrlen(ifp, 6); ifnet_set_eflags(ifp, IFEF_ENQUEUE_MULTI, IFEF_ENQUEUE_MULTI);
  e = ifnet_attach(ifp, nullptr);
  if (e) { log(3, "wifi-net: ifnet attach failed: %d", e); ifnet_release(ifp); return; }
  ifnet_set_lladdr(ifp, mac, 6);
  // A driver of its own interface attaches the packet filter itself: the DHCP client sends through it while the interface has no address.
  e = bpf_attach(ifp, DLT_EN10MB, 14, nullptr, nullptr); if (e) log(3, "wifi-net: packet filter attach failed: %d", e);
  gIf = ifp; ifnet_set_flags(ifp, IFF_UP, IFF_UP);
  nw_wifi_set_events(&gEvents);
  publish_registry("en0");
  if (fuxiAwdlBootEnabled()) publish_awdl0(mac);
  // Unattended test credentials are used only with an explicit opt-in.
  { uint32_t aj = 0; PE_parse_boot_argn("wifi-aj", &aj, sizeof aj);
    thread_t t = nullptr; if (aj && kernel_thread_start(autoJoin, nullptr, &t) == KERN_SUCCESS) thread_deallocate(t);
    t = nullptr; if (kernel_thread_start(trafficLog, nullptr, &t) == KERN_SUCCESS) thread_deallocate(t); }
  log(6, "wifi-net: en0 is up, hardware address %02x:%02x:%02x:%02x:%02x:%02x, capabilities 0x%x", mac[0], mac[1], mac[2], mac[3], mac[4], mac[5],
      ifnet_capabilities_enabled(ifp));
#endif
}

// Display sleep/wake coordination from LegacyDisplayProbe / FuxiBacklight / FuxiButtonProbe.
extern "C" void fuxi_wifi_display_power(bool on) {
  __atomic_store_n(&gDisplayAsleep, on ? 0u : 1u, __ATOMIC_RELEASE);
  __atomic_store_n(&gDisplayPowerWant, on ? 1u : 0u, __ATOMIC_RELEASE);
  if (thread_call_t call = __atomic_load_n(&gDisplayPowerCall, __ATOMIC_ACQUIRE)) {
    thread_call_enter(call);
  } else {
    wifiDisplayPowerApply(on);
  }
}
extern "C" void sheng_wifi_sleep_radio(int sleeping) {
  const bool on = !sleeping;
  __atomic_store_n(&gDisplayAsleep, on ? 0u : 1u, __ATOMIC_RELEASE);
  __atomic_store_n(&gDisplayPowerWant, on ? 1u : 0u, __ATOMIC_RELEASE);
  wifiDisplayPowerApply(on);
}
