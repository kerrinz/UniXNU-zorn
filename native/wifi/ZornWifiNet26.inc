// SPDX-License-Identifier: BSD-2-Clause-Patent
// Redmi K80 (zorn) iOS 26.6.2 Wi-Fi network interface (en0), IO80211Interface
// registry publication, Apple80211 ioctl bridge, and Ethernet TX/RX path.
// Adapted from UniXNU-sheng/package/WifiNet.cpp for Ath12kWifi mainline ABI.
#pragma once
#include <IOKit/IOLib.h>
#include <IOKit/IODeviceTreeSupport.h>
#include <IOKit/IOPlatformExpert.h>
#include <IOKit/IOService.h>
#include <IOKit/IORegistryEntry.h>
#include <IOKit/IOUserClient.h>
#include <libkern/c++/OSData.h>
#include <libkern/c++/OSNumber.h>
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
#include <kern/locks.h>
#include <kern/thread.h>
#include <kern/thread_call.h>
#include <sys/systm.h>
#include <stdarg.h>
#include "nw_abi.h"

#ifndef SIOCSA80211
#define SIOCSA80211 0x802869c8UL
#endif
#ifndef SIOCGA80211
#define SIOCGA80211 0xc02869c9UL
#endif

extern "C" int zorn_wifi_kev_post(struct kev_msg *) __asm__("_kev_post_msg");
extern void MiniIONetworkStackStart();

// IONetworkInterface, IO80211Controller, and IONetworkStack are already defined
// by MiniIONetworkStack.cpo in the kernel. Match their inheritance hierarchy so
// configd and wifid discover en0 via both IONetworkInterface and IO80211Interface.
class IONetworkInterface : public IOService {
    OSDeclareDefaultStructors(IONetworkInterface);
};

namespace zorn_wifi_net {
static int kernelRequest(unsigned long cmd, void *reqBuf, void *dataBuf, uint32_t dataLen);
}

class IO80211APIUserClient : public IOUserClient {
    OSDeclareDefaultStructors(IO80211APIUserClient);
    enum { kInputSize = 0x3c30, kRequestAt = 0x3c08, kDataAt = 8, kDataMax = 0x3c00 };
    bool administrator = false;
public:
    bool initWithTask(task_t owningTask, void *securityID, UInt32 type) APPLE_KEXT_OVERRIDE {
        if (!IOUserClient::initWithTask(owningTask, securityID, type)) return false;
        administrator = clientHasPrivilege(securityID, kIOClientPrivilegeAdministrator) == kIOReturnSuccess;
        return true;
    }
    IOReturn clientClose() APPLE_KEXT_OVERRIDE {
        if (!isInactive()) terminate();
        return kIOReturnSuccess;
    }
    static IOReturn answerByte(IOExternalMethodArguments *args, uint8_t value) {
        if (!args->structureOutput || args->structureOutputSize < 1) return kIOReturnBadArgument;
        *static_cast<uint8_t *>(args->structureOutput) = value;
        args->structureOutputSize = 1;
        return kIOReturnSuccess;
    }
    IOReturn request(IOExternalMethodArguments *args) {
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
            const bool isSet = (code == static_cast<uint32_t>(SIOCSA80211));
            const uint32_t room = args->structureOutputDescriptor ? args->structureOutputDescriptorSize : args->structureOutputSize;
            if (!length) {
                if (isSet) length = sent;
                else if (room > 0 && room != 4) length = room < kDataMax ? room : static_cast<uint32_t>(kDataMax);
                memcpy(input + kRequestAt + 24, &length, 4);
            }
            if ((isSet || code == static_cast<uint32_t>(SIOCGA80211)) && length <= kDataMax && sent <= kDataMax) {
                if (isSet && !administrator) {
                    result = kIOReturnNotPrivileged;
                } else {
                    if (sent < length) memset(input + kDataAt + sent, 0, length - sent);
                    result = static_cast<IOReturn>(zorn_wifi_net::kernelRequest(code, input + kRequestAt, input + kDataAt, length));
                    if (!result && !isSet) {
                        uint32_t value = 0;
                        memcpy(&value, input + kRequestAt + 20, 4);
                        memcpy(&length, input + kRequestAt + 24, 4);
                        if (length > kDataMax) length = kDataMax;
                        const void *from = length ? static_cast<const void *>(input + kDataAt) : &value;
                        const uint32_t bytes = length ? length : 4;
                        static unsigned pwrDbg = 0;
                        uint32_t reqType = 0;
                        memcpy(&reqType, input + kRequestAt + 16, 4);
                        if (reqType == 19 && pwrDbg++ < 2) {
                            uint32_t d0 = 0, d1 = 0, d2 = 0;
                            memcpy(&d0, input + kDataAt, 4);
                            memcpy(&d1, input + kDataAt + 4, 4);
                            memcpy(&d2, input + kDataAt + 8, 4);
                            char dbg[128];
                            snprintf(dbg, sizeof dbg, "wifi-net: kPower uc out=%p/%u desc=%p/%u bytes=%u d=%u,%u,%u",
                                args->structureOutput, args->structureOutputSize,
                                args->structureOutputDescriptor, args->structureOutputDescriptorSize,
                                bytes, d0, d1, d2);
                            zorn_wifi_log_push(dbg);
                        }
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
    IOReturn externalMethod(uint32_t selector, IOExternalMethodArguments *args, IOExternalMethodDispatch *, OSObject *, void *) APPLE_KEXT_OVERRIDE {
        static unsigned selLogged;
        if (selector != 0 && selector != 99 && selLogged++ < 16) {
            char pname[32] = {};
            proc_selfname(pname, sizeof pname);
            char msg[128];
            snprintf(msg, sizeof msg, "wifi-net: uc externalMethod sel=%u (%s)", selector, pname);
            zorn_wifi_log_push(msg);
        }
        switch (selector) {
        case 0: return request(args);
        case 1: return answerByte(args, 1);
        case 5: case 7: return answerByte(args, 0);
        case 99: {
            if (args->structureInput && args->structureInputSize > 0) {
                char msg[144] = {};
                const size_t n = args->structureInputSize < sizeof(msg) - 1 ? args->structureInputSize : sizeof(msg) - 1;
                memcpy(msg, args->structureInput, n);
                msg[n] = '\0';
                zorn_wifi_log_push(msg);
            }
            return kIOReturnSuccess;
        }
        default: return kIOReturnUnsupported;
        }
    }
};
OSDefineMetaClassAndStructors(IO80211APIUserClient, IOUserClient);

class IO80211Interface : public IONetworkInterface {
    OSDeclareDefaultStructors(IO80211Interface);
public:
    IOReturn newUserClient(task_t owningTask, void *securityID, UInt32 type, OSDictionary *, IOUserClient **handler) APPLE_KEXT_OVERRIDE {
        char pname[32] = {};
        proc_selfname(pname, sizeof pname);
        if (type == 0 && !strcmp(pname, "zorn-wifi-diag")) {
            IO80211APIUserClient *uc = OSTypeAlloc(IO80211APIUserClient);
            if (!uc || !uc->initWithTask(owningTask, securityID, type)) { OSSafeReleaseNULL(uc); return kIOReturnNoMemory; }
            if (!uc->attach(this)) { uc->release(); return kIOReturnError; }
            if (!uc->start(this)) { uc->detach(this); uc->release(); return kIOReturnError; }
            *handler = uc;
            static unsigned opened;
            if (opened++ < 8) {
                char msg[128];
                snprintf(msg, sizeof msg, "wifi-net: user client type 0 opened (%s)", pname);
                zorn_wifi_log_push(msg);
            }
            return kIOReturnSuccess;
        }
        static unsigned said;
        if (said++ < 8) {
            char msg[128];
            snprintf(msg, sizeof msg, "wifi-net: user client type %u refused (%s)", static_cast<unsigned>(type), pname);
            zorn_wifi_log_push(msg);
        }
        return kIOReturnUnsupported;
    }
};
OSDefineMetaClassAndStructors(IO80211Interface, IONetworkInterface);

class ZornNetworkStackUserClient : public IOUserClient {
    OSDeclareDefaultStructors(ZornNetworkStackUserClient);
public:
    bool start(IOService *provider) APPLE_KEXT_OVERRIDE {
        if (!IOUserClient::start(provider)) return false;
        char who[32] = "?";
        proc_selfname(who, sizeof who);
        char msg[128];
        snprintf(msg, sizeof msg, "wifi-net: IONetworkStack opened by %s busy=%u",
            who, (unsigned)(IOService::getServiceRoot() ? IOService::getServiceRoot()->getBusyState() : 0u));
        zorn_wifi_log_push(msg);
        return true;
    }
    IOReturn setProperties(OSObject *) APPLE_KEXT_OVERRIDE {
        static unsigned said;
        if (said++ < 8) {
            char who[32] = "?";
            proc_selfname(who, sizeof who);
            char msg[128];
            snprintf(msg, sizeof msg, "wifi-net: IONetworkStack setProperties #%u (%s) -> OK", said, who);
            zorn_wifi_log_push(msg);
        }
        return kIOReturnSuccess;
    }
    IOReturn clientClose() APPLE_KEXT_OVERRIDE {
        if (!isInactive()) terminate();
        return kIOReturnSuccess;
    }
};
OSDefineMetaClassAndStructors(ZornNetworkStackUserClient, IOUserClient);

namespace zorn_wifi_net {

struct apple80211req {
    char req_if_name[16];
    int32_t req_type;
    int32_t req_val;
    uint32_t req_len;
    uint32_t req_kernel;
    user_addr_t req_data;
};
static_assert(sizeof(apple80211req) == 40 && __builtin_offsetof(apple80211req, req_data) == 32, "apple80211req layout");

enum {
    kSsid = 1, kAuthType = 2, kCipherKey = 3, kChannel = 4, kPowerSave = 5,
    kTxPower = 7, kRate = 8, kBssid = 9, kScanReq = 10, kScanResult = 11,
    kCardCaps = 12, kState = 13, kPhyMode = 14, kOpMode = 15, kRssi = 16,
    kNoise = 17, kPower = 19, kAssociate = 20, kAssociateResult = 21,
    kDisassociate = 22, kSupportedChannels = 27, kLocale = 28, kDeauth = 29,
    kDriverVersion = 43, kHardwareVersion = 44, kCountryCode = 51,
    kRadioInfo = 54, kScanReqMultiple = 86, kScanCacheClear = 90,
    kCurrentNetwork = 103, kChannelsInfo = 207, kHwSupportedChannels = 254,
    kAbortScan = 382,
};
enum { kScanTypeCached = 3 };
enum { kEvPowerChanged = 1, kEvSsidChanged = 2, kEvBssidChanged = 3, kEvLinkChanged = 4, kEvAssocDone = 9, kEvScanDone = 10 };
enum { kAssocPending = 0, kAssocOk = 1, kAssocFailed = 2, kAssocTimeout = 9, kAssocBadKey = 21 };

struct assoc_event27 {
    uint8_t attempts[10][52];
    uint32_t reserved[2], reason, result, has_result;
};
static_assert(sizeof(assoc_event27) == 540 && __builtin_offsetof(assoc_event27, result) == 0x214 &&
              __builtin_offsetof(assoc_event27, has_result) == 0x218, "assoc_event27 layout");

struct channel { uint32_t version, channel, flags; };
struct channels_list { uint32_t version, count; channel list[401]; uint32_t unused; };
struct channels_info {
    uint8_t unknown_0[12];
    uint16_t count;
    uint8_t unknown_1[800];
    uint8_t number[400], indoor[400], dfs[400], passive[400], wide_40[400], wide_80[400];
    uint8_t unknown_2[1602];
    uint32_t flags[400];
    uint8_t unknown_3[3600];
} __attribute__((packed));
static_assert(sizeof(channels_info) == 10016, "channels_info size");
struct scan_result {
    uint32_t version; channel ch; uint16_t noise_known; int16_t noise, snr, rssi;
    uint16_t beacon_interval, capability; uint8_t bssid[6];
    uint8_t rate_count, unused0; uint32_t rates[15];
    uint8_t ssid_length, ssid[32], unused1[3]; uint32_t age_ms;
    uint8_t flags, unused2; uint16_t elements_length; uint8_t elements[2048];
    uint8_t unused3[68];
    uint64_t timestamp;
    uint8_t unused4[16];
};
struct assoc_parameters {
    uint32_t ssid_length; uint8_t ssid[32]; uint8_t bssid[6], unused1[2];
    uint32_t key_version, key_length, key_cipher; uint16_t key_flags, key_index;
    uint8_t key[64];
};
struct assoc_request {
    uint32_t version; uint16_t mode, auth_lower, auth_upper, unused0;
    assoc_parameters network;
    uint8_t rest[0x250 - 0x88];
};
struct assoc_request27 {
    uint32_t version; uint16_t mode, auth_lower, auth_upper, unused0; uint32_t unused_ext;
    assoc_parameters network;
    uint8_t rest[656 - 0x10 - sizeof(assoc_parameters)];
};
struct assoc_request26 {
    uint32_t version; uint32_t mode, auth_lower, auth_upper;
    assoc_parameters network;
    uint8_t rest[908 - 0x10 - sizeof(assoc_parameters)];
};
struct link_event {
    uint8_t down, unused0[3]; int32_t rssi; uint16_t snr, noise;
    uint8_t unused1[4]; uint8_t involuntary, unused2[3];
    uint32_t reason, subreason; uint8_t unused3[4];
};
static_assert(sizeof(scan_result) == 0x8e8 && __builtin_offsetof(scan_result, timestamp) == 0x8d0, "scan_result size");
static_assert(sizeof(assoc_request) == 592 && __builtin_offsetof(assoc_request, network) == 0x0c, "assoc_request size");
static_assert(sizeof(assoc_request27) == 656 && __builtin_offsetof(assoc_request27, network) == 0x10, "assoc_request27 size");
static_assert(sizeof(assoc_request26) == 908 && __builtin_offsetof(assoc_request26, network) == 0x10, "assoc_request26 size");
static_assert(sizeof(channels_list) == 4824, "channels_list size");
static_assert(sizeof(link_event) == 32, "link_event size");

static ifnet_t gIf = nullptr;
static uint8_t gMac[6] = {};
static bool gPower = true;
static bool gKeyed = false;
static uint32_t gAuthUpper = 0x10;
static bool gAssocModern = false;
static int gAssocResult = kAssocPending;
static unsigned gScanCursor = 0, gScanning = 0, gResultsShown = 0;
static uint32_t gLoggedGet[256 / 32] = {};
static uint32_t gLoggedSet[256 / 32] = {};
static uint32_t gRxFrames = 0, gRxErrors = 0;
static int gRxLastError = 0;
static thread_call_t gCachedScan = nullptr;

static void logf(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void logf(const char *fmt, ...) {
    char line[160];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line, sizeof line, fmt, ap);
    va_end(ap);
    zorn_wifi_log_push(line);
}

static void postEvent(uint32_t code, const void *payload, size_t length) {
    char name[16] = "en0";
    struct kev_msg msg{};
    msg.vendor_code = KEV_VENDOR_APPLE;
    msg.kev_class = 6;
    msg.kev_subclass = 1;
    msg.event_code = code;
    msg.dv[0].data_length = sizeof name;
    msg.dv[0].data_ptr = name;
    if (length && payload) {
        msg.dv[1].data_length = static_cast<uint32_t>(length);
        msg.dv[1].data_ptr = const_cast<void *>(payload);
    }
    zorn_wifi_kev_post(&msg);
}

static void postLink(bool up) {
    if (!gIf) return;
    ifnet_set_flags(gIf, up ? IFF_RUNNING : 0, IFF_RUNNING);
    struct { struct net_event_data data; } payload{};
    payload.data.if_family = IFNET_FAMILY_ETHERNET;
    payload.data.if_unit = 0;
    snprintf(payload.data.if_name, sizeof payload.data.if_name, "en");
    struct kev_msg msg{};
    msg.vendor_code = KEV_VENDOR_APPLE;
    msg.kev_class = KEV_NETWORK_CLASS;
    msg.kev_subclass = KEV_DL_SUBCLASS;
    msg.event_code = up ? KEV_DL_LINK_ON : KEV_DL_LINK_OFF;
    msg.dv[0].data_length = sizeof payload;
    msg.dv[0].data_ptr = &payload;
    zorn_wifi_kev_post(&msg);
}

static void onScanDone() {
    __atomic_store_n(&gScanning, 0u, __ATOMIC_RELEASE);
    gScanCursor = 0;
    postEvent(kEvScanDone, nullptr, 0);
    const int n = nw_wifi_bss_count();
    logf("wifi-net: scan done (%d APs)", n);
}

static void cachedScanDone(thread_call_param_t, thread_call_param_t) { onScanDone(); }

static void onConnectDone(int result) {
    gAssocResult = result == NW_RES_OK ? kAssocOk :
                   result == NW_RES_BAD_KEY ? kAssocBadKey :
                   result == NW_RES_TIMEOUT ? kAssocTimeout : kAssocFailed;
    logf("wifi-net: join finished: result=%d modern=%d", result, gAssocModern ? 1 : 0);
    postLink(result == NW_RES_OK);
    if (gAssocModern) {
        assoc_event27 *ev27 = static_cast<assoc_event27 *>(IOMallocData(sizeof(assoc_event27)));
        if (ev27) {
            memset(ev27, 0, sizeof(assoc_event27));
            struct nw_wifi_status st{};
            nw_wifi_status_get(&st);
            memcpy(ev27->attempts[0], st.bssid, 6);
            ev27->result = static_cast<uint32_t>(gAssocResult);
            ev27->has_result = 1;
            postEvent(kEvAssocDone, ev27, sizeof(assoc_event27));
            IOFreeData(ev27, sizeof(assoc_event27));
        } else {
            postEvent(kEvAssocDone, nullptr, 0);
        }
    } else {
        postEvent(kEvAssocDone, nullptr, 0);
    }
    if (result == NW_RES_OK) {
        postEvent(kEvSsidChanged, nullptr, 0);
        postEvent(kEvBssidChanged, nullptr, 0);
        struct nw_wifi_status st{};
        nw_wifi_status_get(&st);
        link_event ev{};
        ev.rssi = st.signal_dbm;
        ev.noise = static_cast<uint16_t>(-95);
        ev.snr = static_cast<uint16_t>(st.signal_dbm + 95);
        postEvent(kEvLinkChanged, &ev, sizeof ev);
    }
}

static void onLinkLost(int reason) {
    logf("wifi-net: link lost: reason=%d", reason);
    postLink(false);
    link_event ev{};
    ev.down = 1;
    ev.involuntary = 1;
    ev.reason = static_cast<uint32_t>(reason);
    postEvent(kEvLinkChanged, &ev, sizeof ev);
}

static mbuf_t gRxHead = nullptr, gRxTail = nullptr;
static uint32_t gRxPendingPackets = 0, gRxPendingBytes = 0;

static void flushRx() {
    if (!gIf || !gRxHead) return;
    mbuf_t packets = gRxHead;
    const uint32_t count = gRxPendingPackets, bytes = gRxPendingBytes;
    gRxHead = gRxTail = nullptr;
    gRxPendingPackets = gRxPendingBytes = 0;
    struct ifnet_stat_increment_param inc{};
    inc.packets_in = count;
    inc.bytes_in = bytes;
    const errno_t e = ifnet_input(gIf, packets, &inc);
    if (e) { gRxErrors += count; gRxLastError = e; } else gRxFrames += count;
}

static void onRxPacket(void *context, size_t length, nw_packet_reader reader) {
    if (!gIf || !reader || length < 14) return;
    enum : size_t { Align = 2 };
    mbuf_t m = nullptr;
    if (mbuf_allocpacket(MBUF_DONTWAIT, length + Align, nullptr, &m) || !m) {
        if (gRxHead) {
            flushRx();
            (void)mbuf_allocpacket(MBUF_DONTWAIT, length + Align, nullptr, &m);
        }
        if (!m) return;
    }
    size_t done = 0;
    bool first = true;
    for (mbuf_t n = m; n; n = mbuf_next(n)) {
        size_t room = mbuf_maxlen(n) - mbuf_leadingspace(n);
        if (first) {
            if (room < Align + 14) break;
            mbuf_setdata(n, static_cast<uint8_t *>(mbuf_datastart(n)) + mbuf_leadingspace(n) + Align, 0);
            room -= Align;
        }
        const size_t take = length - done < room ? length - done : room;
        if (take && reader(context, done, mbuf_data(n), take)) { done = 0; break; }
        mbuf_setlen(n, take);
        done += take;
        first = false;
    }
    if (done != length) { mbuf_freem(m); return; }
    mbuf_pkthdr_setlen(m, length);
    mbuf_pkthdr_setrcvif(m, gIf);
    mbuf_pkthdr_setheader(m, mbuf_data(m));
    mbuf_adj(m, 14);
    mbuf_setnextpkt(m, nullptr);
    if (gRxTail) mbuf_setnextpkt(gRxTail, m); else gRxHead = m;
    gRxTail = m;
    gRxPendingPackets++;
    gRxPendingBytes += static_cast<uint32_t>(length);
    if (gRxPendingPackets >= 64u) flushRx();
}

static int flatRead(void *context, size_t offset, void *destination, size_t length) {
    memcpy(destination, static_cast<const uint8_t *>(context) + offset, length);
    return 0;
}

static void onRx(const uint8_t *eth, size_t length) {
    onRxPacket(const_cast<uint8_t *>(eth), length, flatRead);
}

static const struct nw_wifi_events kEvents = { onScanDone, onConnectDone, onLinkLost, onRx, flushRx, onRxPacket, nullptr };

static int mbufRead(void *context, size_t offset, void *destination, size_t length) {
    return mbuf_copydata(static_cast<mbuf_t>(context), offset, length, destination);
}

static void mbufRelease(void *context) {
    mbuf_freem(static_cast<mbuf_t>(context));
}

static errno_t ifOutput(ifnet_t, mbuf_t m) {
    const size_t length = mbuf_pkthdr_len(m);
    if (length >= 14 && length <= 2000) {
        if (nw_wifi_tx_packet(m, length, mbufRead, mbufRelease) == 0) {
            ifnet_stat_increment_out(gIf, 1, static_cast<uint32_t>(length), 0);
            return 0;
        }
    }
    mbuf_freem(m);
    return 0;
}

static void ifEventStub(ifnet_t, const struct kev_msg *) {}

static void fillChannel(channel &c, uint32_t mhz) {
    c.version = 1;
    if (mhz >= 4900) { c.channel = (mhz - 5000) / 5; c.flags = 0x2 | 0x10; }
    else { c.channel = mhz == 2484 ? 14 : (mhz - 2407) / 5; c.flags = 0x2 | 0x8; }
}

static void fillResult(scan_result &r, const nw_bss_info &b, uint32_t reqLen) {
    memset(&r, 0, sizeof r);
    r.version = 1;
    fillChannel(r.ch, b.freq_mhz);
    r.noise_known = 1;
    r.noise = -95;
    r.rssi = b.signal_dbm;
    r.snr = b.signal_dbm + 95;
    r.beacon_interval = b.beacon_int;
    r.capability = b.caps;
    memcpy(r.bssid, b.bssid, 6);
    r.ssid_length = b.ssid_len;
    memcpy(r.ssid, b.ssid, 32);
    r.age_ms = b.age_ms;
    uint64_t nowNs = 0;
    absolutetime_to_nanoseconds(mach_continuous_time(), &nowNs);
    const uint64_t ageNs = static_cast<uint64_t>(b.age_ms) * 1000000ull;
    r.timestamp = nowNs > ageNs ? nowNs - ageNs : 0;
    const uint32_t room = reqLen > 0x8cu ? (reqLen - 0x8cu < sizeof r.elements ? reqLen - 0x8cu : sizeof r.elements) : 0u;
    r.elements_length = static_cast<uint16_t>(b.ie_len < room ? b.ie_len : room);
    memcpy(r.elements, b.ie, r.elements_length);
}

static int copyOut(const apple80211req &rq, const void *src, size_t size) {
    if (rq.req_len == 0 || !rq.req_data) return EINVAL;
    const size_t n = rq.req_len < size ? rq.req_len : size;
    if (rq.req_kernel) { memcpy(reinterpret_cast<void *>(rq.req_data), src, n); return 0; }
    return copyout(src, rq.req_data, n);
}
static int answerValue(apple80211req &rq, uint32_t value) {
    if (rq.req_len == 0 || !rq.req_data) { rq.req_val = static_cast<int32_t>(value); return 0; }
    const uint32_t w[2] = { 1, value };
    return copyOut(rq, w, sizeof w);
}
static int answerBytes(apple80211req &rq, const void *src, uint32_t size) {
    if (!rq.req_data) return EINVAL;
    const uint32_t cap = (rq.req_kernel && rq.req_len == 0) ? size : rq.req_len;
    const uint32_t n = cap < size ? cap : size;
    rq.req_len = size;
    if (rq.req_kernel) { memcpy(reinterpret_cast<void *>(rq.req_data), src, n); return 0; }
    return copyout(src, rq.req_data, n);
}
static int copyIn(const apple80211req &rq, void *dst, size_t size) {
    if (!rq.req_data) return EINVAL;
    memset(dst, 0, size);
    const size_t n = rq.req_len < size ? rq.req_len : size;
    if (rq.req_kernel) { memcpy(dst, reinterpret_cast<const void *>(rq.req_data), n); return 0; }
    return copyin(rq.req_data, dst, n);
}

static void country(char cc[3]) {
    cc[0] = 'C'; cc[1] = 'N'; cc[2] = 0;
    int best = -200;
    nw_bss_info b{};
    for (int i = 0, n = nw_wifi_bss_count(); i < n; ++i) {
        if (nw_wifi_bss_get(i, &b) || b.signal_dbm <= best) continue;
        for (unsigned o = 0; o + 2 <= b.ie_len && o + 2 + b.ie[o + 1] <= b.ie_len; o += 2 + b.ie[o + 1]) {
            if (b.ie[o] == 7 && b.ie[o + 1] >= 2 && b.ie[o + 2] >= 'A' && b.ie[o + 2] <= 'Z' && b.ie[o + 3] >= 'A' && b.ie[o + 3] <= 'Z') {
                cc[0] = static_cast<char>(b.ie[o + 2]);
                cc[1] = static_cast<char>(b.ie[o + 3]);
                best = b.signal_dbm;
                break;
            }
        }
    }
}

static int mapState(unsigned s) {
    switch (s) {
    case NW_STA_SCANNING: return 1;
    case NW_STA_AUTH: return 2;
    case NW_STA_ASSOC: case NW_STA_KEYS: return 3;
    case NW_STA_UP: return 4;
    default: return 0;
    }
}

static int apple80211(bool set, apple80211req &rq) {
    struct nw_wifi_status st{};
    nw_wifi_status_get(&st);
    const int type = rq.req_type;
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
            uint32_t in[6];
            if (copyIn(rq, in, sizeof in)) return EFAULT;
            gPower = in[2] != 0;
            logf("wifi-net: power set %u", in[2]);
            if (!gPower) {
                nw_wifi_disconnect();
                postLink(false);
            }
            nw_wifi_power(gPower ? 1 : 0);
            postEvent(kEvPowerChanged, nullptr, 0);
            return 0;
        }
        case kScanReq: case kScanReqMultiple: {
            uint8_t buf[0x240];
            if (copyIn(rq, buf, sizeof buf)) return EFAULT;
            uint32_t ssidLength = 0, scanType = 0;
            const uint8_t *ssid = nullptr;
            if (type == kScanReq) {
                memcpy(&ssidLength, buf + 16, 4);
                ssid = buf + 20;
                memcpy(&scanType, buf + 0x34, 4);
            } else {
                memcpy(&scanType, buf + 0x200, 4);
            }
            if (scanType == kScanTypeCached && nw_wifi_bss_count() > 0) {
                gScanCursor = 0;
                gResultsShown = 24;
                return 0;
            }
            if (st.state >= NW_STA_AUTH && nw_wifi_bss_count() > 0) {
                if (!gCachedScan) gCachedScan = thread_call_allocate(cachedScanDone, nullptr);
                gScanning = 1; gScanCursor = 0; gResultsShown = 24;
                uint64_t at = 0; clock_interval_to_deadline(1500, kMillisecondScale, &at);
                thread_call_enter_delayed(gCachedScan, at);
                return 0;
            }
            gScanning = 1; gScanCursor = 0; gResultsShown = 0;
            nw_wifi_scan(ssid && ssidLength && ssidLength <= 32 ? ssid : nullptr, ssid && ssidLength <= 32 ? ssidLength : 0);
            return 0;
        }
        case kAssociate: {
            if (rq.req_len != sizeof(assoc_request) &&
                rq.req_len != sizeof(assoc_request27) &&
                rq.req_len != sizeof(assoc_request26)) {
                logf("wifi-net: unsupported assoc len=%u val=%d", rq.req_len, (int)rq.req_val);
                uint32_t hdr[16]{};
                if (!copyIn(rq, hdr, sizeof hdr)) {
                    logf("wifi-net: assoc hdr0=%08x %08x %08x %08x %08x %08x %08x %08x",
                        hdr[0], hdr[1], hdr[2], hdr[3], hdr[4], hdr[5], hdr[6], hdr[7]);
                    logf("wifi-net: assoc hdr1=%08x %08x %08x %08x %08x %08x %08x %08x",
                        hdr[8], hdr[9], hdr[10], hdr[11], hdr[12], hdr[13], hdr[14], hdr[15]);
                }
                return EINVAL;
            }
            union Wire { assoc_request legacy; assoc_request27 modern; assoc_request26 ios26; };
            Wire *wire = static_cast<Wire *>(IOMallocData(sizeof(Wire)));
            if (!wire) return ENOMEM;
            struct FreeWire { Wire *p; ~FreeWire() { if (p) { memset(p, 0, sizeof(Wire)); IOFreeData(p, sizeof(Wire)); } } } freeWire{wire};
            if (copyIn(rq, wire, sizeof(Wire))) {
                logf("wifi-net: join copyIn failed len=%u", rq.req_len);
                return EFAULT;
            }
            const bool isIos26 = (rq.req_len == sizeof(assoc_request26));
            const bool isModern = (rq.req_len == sizeof(assoc_request27));
            const uint32_t ver = isIos26 ? wire->ios26.version : isModern ? wire->modern.version : wire->legacy.version;
            const uint32_t mode = isIos26 ? wire->ios26.mode : isModern ? wire->modern.mode : wire->legacy.mode;
            const uint32_t authLo = isIos26 ? wire->ios26.auth_lower : isModern ? wire->modern.auth_lower : wire->legacy.auth_lower;
            const uint32_t authHi = isIos26 ? wire->ios26.auth_upper : isModern ? wire->modern.auth_upper : wire->legacy.auth_upper;
            (void)mode;
            assoc_parameters a = isIos26 ? wire->ios26.network : isModern ? wire->modern.network : wire->legacy.network;
            struct ClearParams { assoc_parameters &p; ~ClearParams() { memset(&p, 0, sizeof p); } } clearParams{a};
            if (a.ssid_length == 0 || a.ssid_length > 32 || a.key_length > 64) {
                logf("wifi-net: join bad params len=%u ver=%u sl=%u kl=%u cipher=%u",
                    rq.req_len, ver, a.ssid_length, a.key_length, a.key_cipher);
                return EINVAL;
            }
            const bool hasBssid = (a.bssid[0] | a.bssid[1] | a.bssid[2] | a.bssid[3] | a.bssid[4] | a.bssid[5]) != 0;
            const bool hasKey = a.key_length != 0 && a.key_length <= 64;
            char pass[65]{};
            if (hasKey) memcpy(pass, a.key, a.key_length);
            unsigned keyLength = a.key_length;
            if (hasKey && a.key_cipher == 6 && a.key_length == 32) {
                static const char hex[] = "0123456789abcdef";
                for (int i = 0; i < 32; i++) {
                    pass[2 * i] = hex[a.key[i] >> 4];
                    pass[2 * i + 1] = hex[a.key[i] & 15];
                }
                keyLength = 64;
            }
            gAssocResult = kAssocPending;
            gAssocModern = isModern || isIos26;
            gKeyed = hasKey;
            gAuthUpper = authHi ? authHi : (hasKey ? 0x10u : 0u);
            bool keyAscii = true;
            for (unsigned i = 0; i < a.key_length; ++i) {
                if (a.key[i] < 0x20 || a.key[i] > 0x7e) { keyAscii = false; break; }
            }
            uint8_t prefBssid[6]{};
            bool usePrefBssid = false;
            int prefSignal = -999;
            if (!hasBssid) {
                const int cnt = nw_wifi_bss_count();
                for (int i = 0; i < cnt; ++i) {
                    struct nw_bss_info b{};
                    if (nw_wifi_bss_get(i, &b) != 0) continue;
                    if (b.ssid_len == a.ssid_length && memcmp(b.ssid, a.ssid, a.ssid_length) == 0 &&
                        b.freq_mhz >= 5000u && (int)b.signal_dbm >= -78 && (int)b.signal_dbm > prefSignal) {
                        memcpy(prefBssid, b.bssid, 6);
                        prefSignal = (int)b.signal_dbm;
                        usePrefBssid = true;
                    }
                }
            }
            const uint8_t *targetBssid = hasBssid ? a.bssid : (usePrefBssid ? prefBssid : nullptr);
            const int r = nw_wifi_connect(a.ssid, a.ssid_length, targetBssid, hasKey ? pass : nullptr, hasKey ? keyLength : 0);
            memset(pass, 0, sizeof pass);
            logf("wifi-net: join len=%u ver=%u auth=%x/%x ssid=%.*s bssid=%d pref5g=%d kv=%u kl=%u c=%u kf=%x ki=%u asc=%d rc=%d",
                rq.req_len, ver, authLo, authHi,
                static_cast<int>(a.ssid_length), reinterpret_cast<const char *>(a.ssid),
                hasBssid ? 1 : 0, usePrefBssid ? 1 : 0, a.key_version, a.key_length, a.key_cipher, a.key_flags, a.key_index,
                hasKey ? (keyAscii ? 1 : 0) : -1, r);
            return r ? EINVAL : 0;
        }
        case kDisassociate: case kDeauth:
            logf("wifi-net: leave");
            nw_wifi_disconnect();
            postLink(false);
            return 0;
        case kScanCacheClear: case kLocale: case kCountryCode: case kPowerSave: case kAuthType: case kCipherKey: case kAbortScan:
            return 0;
        default:
            return EOPNOTSUPP;
        }
    }
    switch (type) {
    case kPower: w[0] = 1; w[1] = 1; w[2] = gPower ? 1 : 0; return copyOut(rq, w, 24);
    case kState: return answerValue(rq, static_cast<uint32_t>(gPower ? mapState(st.state) : 0));
    case kOpMode: return answerValue(rq, 1);
    case kAuthType: w[0] = 1; w[1] = 1; w[2] = gKeyed ? gAuthUpper : 0; w[3] = 0; return copyOut(rq, w, 16);
    case kPowerSave: return answerValue(rq, 0);
    case kCardCaps: {
        static const uint8_t has[] = { 2, 3, 6, 9, 10, 14, 17, 19, 22, 46 };
        for (uint8_t b : has) out.raw[b / 8] |= static_cast<uint8_t>(1u << (b % 8));
        return answerBytes(rq, out.raw, 12);
    }
    case kPhyMode: w[0] = 1; w[1] = 0x7f; w[2] = st.state == NW_STA_UP ? 0x8 : 0; return copyOut(rq, w, 12);
    case kSsid: if (st.state < NW_STA_ASSOC) return ENOENT; return answerBytes(rq, st.ssid, st.ssid_len);
    case kBssid: if (st.state < NW_STA_ASSOC) return ENOENT; return answerBytes(rq, st.bssid, 6);
    case kChannel: if (st.state < NW_STA_AUTH) return ENOENT; w[0] = 1; fillChannel(*reinterpret_cast<channel *>(out.raw + 4), st.freq_mhz); return copyOut(rq, w, 16);
    case kRssi: case kNoise: {
        if (type == kRssi && st.state != NW_STA_UP) return ENOENT;
        const uint32_t v = static_cast<uint32_t>(type == kRssi ? static_cast<int32_t>(st.signal_dbm) : -95);
        w[0] = 1; w[1] = 1; w[2] = 0; for (int i = 3; i < 13; i++) w[i] = v;
        return copyOut(rq, w, 13 * 4);
    }
    case kRate: return answerValue(rq, st.state == NW_STA_UP ? 54 : 0);
    case kTxPower: return answerValue(rq, 15);
    case kDriverVersion: case kHardwareVersion: {
        const char *v = type == kDriverVersion ? "nativewifi 1" : "WCN7850";
        strlcpy(reinterpret_cast<char *>(out.raw), v, 256);
        return copyOut(rq, out.raw, 256);
    }
    case kCountryCode: { char cc[3]; country(cc); return answerBytes(rq, cc, 3); }
    case kAssociateResult: return answerValue(rq, static_cast<uint32_t>(gAssocResult));
    case kDeauth: w[0] = 1; w[1] = 0; return copyOut(rq, w, 16);
    case kSupportedChannels: case kHwSupportedChannels: {
        out.chans.version = 1; unsigned n = 0;
        static const uint16_t known[] = { 2412, 2417, 2422, 2427, 2432, 2437, 2442, 2447, 2452, 2457, 2462, 2467, 2472, 5180, 5200, 5220, 5240, 5260, 5280, 5300, 5320, 5745, 5765, 5785, 5805, 5825 };
        for (uint16_t f : known) { fillChannel(out.chans.list[n], f); out.chans.list[n].flags |= 0x80; n++; }
        out.chans.count = n;
        return copyOut(rq, &out.chans, sizeof out.chans);
    }
    case kChannelsInfo: {
        channels_info *ci = static_cast<channels_info *>(IOMallocData(sizeof(channels_info)));
        if (!ci) return ENOMEM;
        memset(ci, 0, sizeof(channels_info));
        static const uint16_t known[] = { 2412, 2417, 2422, 2427, 2432, 2437, 2442, 2447, 2452, 2457, 2462, 2467, 2472, 5180, 5200, 5220, 5240, 5260, 5280, 5300, 5320, 5745, 5765, 5785, 5805, 5825 };
        unsigned n = 0;
        for (uint16_t f : known) {
            channel c{};
            fillChannel(c, f);
            c.flags |= 0x80;
            ci->number[n] = static_cast<uint8_t>(c.channel);
            ci->flags[n] = c.flags;
            n++;
        }
        ci->count = static_cast<uint16_t>(n);
        const int r = copyOut(rq, ci, sizeof(channels_info));
        IOFreeData(ci, sizeof(channels_info));
        return r;
    }
    case kScanResult: {
        nw_bss_info b{};
        const int count = nw_wifi_bss_count();
        if (gScanCursor >= static_cast<unsigned>(count) || nw_wifi_bss_get(static_cast<int>(gScanCursor), &b)) { gScanCursor = 0; return EIO; }
        gScanCursor++;
        fillResult(out.res, b, rq.req_len);
        if (b.ssid_len == 1 && b.ssid[0] == 'K') {
            static unsigned kShown = 0;
            if (kShown++ < 4u) {
                logf("wifi-net: scan[K] freq=%u rssi=%d caps=%04x ie=%u reqLen=%u",
                    b.freq_mhz, b.signal_dbm, (unsigned)b.caps, b.ie_len, rq.req_len);
            }
        }
        if (gResultsShown < 16) {
            ++gResultsShown;
            logf("wifi-net: scan[%u] %uMHz %ddBm %.*s", gScanCursor, b.freq_mhz, b.signal_dbm, b.ssid_len, reinterpret_cast<const char *>(b.ssid));
        }
        return copyOut(rq, &out.res, sizeof out.res);
    }
    case kCurrentNetwork: {
        if (st.state < NW_STA_ASSOC) return ENOENT;
        nw_bss_info b{};
        const int count = nw_wifi_bss_count();
        for (int i = 0; i < count; i++) {
            if (!nw_wifi_bss_get(i, &b) && !memcmp(b.bssid, st.bssid, 6)) {
                fillResult(out.res, b, rq.req_len);
                return copyOut(rq, &out.res, sizeof out.res);
            }
        }
        return ENOENT;
    }
    case 0x7a64: {
        if (!set) return EOPNOTSUPP;
        char msg[144] = {};
        const uint32_t n = rq.req_len < sizeof(msg) - 1 ? rq.req_len : (uint32_t)(sizeof(msg) - 1);
        if (n && rq.req_data) (void)copyin(rq.req_data, msg, n);
        msg[sizeof(msg) - 1] = '\0';
        logf("DIAG: %s", msg);
        return 0;
    }
    default: return EOPNOTSUPP;
    }
}

static errno_t ifIoctl(ifnet_t ifp, unsigned long cmd, void *data) {
    switch (cmd) {
    case SIOCGA80211: case SIOCSA80211: {
        apple80211req *rq = static_cast<apple80211req *>(data);
        const bool isUc = (ifp == reinterpret_cast<ifnet_t>(static_cast<uintptr_t>(1)));
        if (!isUc) rq->req_kernel = 0;
        const bool isSet = (cmd == SIOCSA80211);
        const uint32_t inLen = rq->req_len;
        const int32_t inVal = rq->req_val;
        const int e = apple80211(isSet, *rq);
        if (rq->req_type == 0x7a64) return e;
        static unsigned hiSetShown = 0;
        const int type = rq->req_type;
        uint32_t *seen = isSet ? gLoggedSet : gLoggedGet;
        const bool first = type >= 0 && type < 256 && !(seen[type / 32] & (1u << (type % 32)));
        if (type >= 0 && type < 256) seen[type / 32] |= 1u << (type % 32);
        const bool joinOp = (type == kAssociate || type == kAssociateResult || type == kDisassociate || type == kDeauth ||
                             (isSet && type == kPower) || type == kScanReq || type == kScanReqMultiple);
        const bool hiSet = isSet && type >= 256 && hiSetShown < 32u;
        if (hiSet) ++hiSetShown;
        if (joinOp || first || hiSet) {
            char pname[32] = {};
            proc_selfname(pname, sizeof pname);
            logf("wifi-net: a80211 %s %s type=%d len=%u val=%d -> %d (%s)",
                isUc ? "uc" : "ioctl", isSet ? "set" : "get", type, inLen, (int)inVal, e, pname);
        }
        return e;
    }
    case SIOCGIFMEDIA:
#ifdef SIOCGIFMEDIA32
    case SIOCGIFMEDIA32:
#endif
    {
        static unsigned mediaLogged = 0;
        if (mediaLogged++ < 8u) {
            char pname[32] = {};
            proc_selfname(pname, sizeof pname);
            logf("wifi-net: SIOCGIFMEDIA #%u (%s)", mediaLogged, pname);
        }
        const int media[1] = { IFM_IEEE80211 | IFM_AUTO };
        struct ifmediareq *m = static_cast<struct ifmediareq *>(data);
        struct nw_wifi_status st{};
        nw_wifi_status_get(&st);
        user_addr_t ulist = USER_ADDR_NULL;
#ifdef SIOCGIFMEDIA64
        if (cmd == SIOCGIFMEDIA64) {
            ulist = reinterpret_cast<struct ifmediareq64 *>(data)->ifmu_ulist;
        }
#ifdef SIOCGIFMEDIA32
        else if (cmd == SIOCGIFMEDIA32) {
            ulist = CAST_USER_ADDR_T(reinterpret_cast<struct ifmediareq32 *>(data)->ifmu_ulist);
        }
#endif
#endif
        m->ifm_current = media[0];
        m->ifm_mask = 0;
        m->ifm_status = IFM_AVALID | (st.state == NW_STA_UP ? IFM_ACTIVE : 0);
        m->ifm_active = media[0];
        errno_t err = 0;
        if (ulist != USER_ADDR_NULL && m->ifm_count > 0) {
            err = copyout(media, ulist, sizeof media);
        }
        m->ifm_count = 1;
        return err;
    }
    case SIOCGIFDEVMTU: {
        struct ifreq *ifr = static_cast<struct ifreq *>(data);
        ifr->ifr_devmtu.ifdm_current = ifnet_mtu(ifp);
        ifr->ifr_devmtu.ifdm_max = ETHERMTU;
        ifr->ifr_devmtu.ifdm_min = IF_MINMTU;
        return 0;
    }
    case SIOCSIFFLAGS:
        ifnet_set_flags(ifp, (ifnet_flags(ifp) & IFF_UP) ? IFF_RUNNING : 0, IFF_RUNNING);
        return 0;
    case SIOCSIFADDR:
        ifnet_set_flags(ifp, IFF_UP | IFF_RUNNING, IFF_UP | IFF_RUNNING);
        return 0;
    case SIOCSIFMTU: case SIOCADDMULTI: case SIOCDELMULTI: case SIOCSIFMEDIA:
        return 0;
    default: {
        static unsigned unlogged;
        if (unlogged++ < 16) {
            char pname[32] = {};
            proc_selfname(pname, sizeof pname);
            logf("wifi-net: ioctl 0x%lx unhandled (%s)", cmd, pname);
        }
        return EOPNOTSUPP;
    }
    }
}

static int kernelRequest(unsigned long cmd, void *reqBuf, void *dataBuf, uint32_t dataLen) {
    apple80211req *rq = static_cast<apple80211req *>(reqBuf);
    rq->req_kernel = 1;
    rq->req_data = reinterpret_cast<user_addr_t>(dataBuf);
    rq->req_len = dataLen;
    return ifIoctl(reinterpret_cast<ifnet_t>(static_cast<uintptr_t>(1)), cmd, rq);
}

static IOService *publishService(IOService *service, IOService *provider, const char *name) {
    if (!service || !service->attach(provider)) { OSSafeReleaseNULL(service); return nullptr; }
    service->setName(name);
    if (!service->start(provider)) { service->detach(provider); service->release(); return nullptr; }
    service->registerService();
    return service;
}

static void ensureNetworkStack() {
    auto stack = IORegistryEntry::fromPath("/IOResources/IONetworkStack", gIOServicePlane);
    if (!stack) {
        MiniIONetworkStackStart();
        stack = IORegistryEntry::fromPath("/IOResources/IONetworkStack", gIOServicePlane);
    }
    if (stack) {
        stack->setProperty("IOUserClientClass", "ZornNetworkStackUserClient");
        logf("wifi-net: IONetworkStack ready (ZornNetworkStackUserClient)");
    } else {
        logf("wifi-net: IONetworkStack missing!");
    }
}

static void publishMacAndRegistry(const uint8_t mac[6]) {
    if (auto chosen = IORegistryEntry::fromPath("/chosen", gIODTPlane)) {
        if (!chosen->getProperty("mac-address-wifi0")) chosen->setProperty("mac-address-wifi0", const_cast<uint8_t *>(mac), 6);
    }
    IOService *platform = IOService::getPlatform();
    if (auto armIo = IORegistryEntry::fromPath("/arm-io", gIODTPlane)) {
        auto wlan = IORegistryEntry::fromPath("/arm-io/wlan", gIODTPlane);
        if (!wlan) {
            if (IOService *node = OSTypeAlloc(IOService)) {
                if (node->init()) {
                    node->setName("wlan");
                    node->setName("wlan", gIODTPlane);
                    static const char kName[] = "wlan";
                    static const char kCompat[] = "qcom,wcn7850";
                    static const char kStatus[] = "okay";
                    node->setProperty("name", const_cast<char *>(kName), sizeof kName);
                    node->setProperty("compatible", const_cast<char *>(kCompat), sizeof kCompat);
                    node->setProperty("status", const_cast<char *>(kStatus), sizeof kStatus);
                    node->setProperty("local-mac-address", const_cast<uint8_t *>(mac), 6);
                    const bool dtOk = node->attachToParent(armIo.get(), gIODTPlane);
                    bool svcOk = false;
                    if (platform && node->attach(platform)) {
                        if (node->start(platform)) {
                            node->registerService();
                            svcOk = true;
                        } else {
                            node->detach(platform);
                        }
                    }
                    logf("wifi-net: created /arm-io/wlan dt=%d svc=%d", dtOk ? 1 : 0, svcOk ? 1 : 0);
                }
                node->release();
            }
        } else {
            if (!wlan->getProperty("local-mac-address")) wlan->setProperty("local-mac-address", const_cast<uint8_t *>(mac), 6);
            logf("wifi-net: found existing /arm-io/wlan in ADT");
        }
    }
    if (!platform) return;
    if (IOService *resources = IOService::getResourceService()) {
        IOService *provider = platform->getProvider();
        if (!resources->getProperty("IOPlatformUUID")) {
            char uuidStr[40];
            snprintf(uuidStr, sizeof uuidStr,
                     "7A08%02X%02X-%02X%02X-4%02X%01X-8%01X%02X-%02X%02X%02X%02X%02X%02X",
                     mac[0], mac[1], mac[2], mac[3],
                     mac[4], (unsigned)(mac[5] & 0x0fu),
                     (unsigned)((mac[5] >> 4) & 0x0fu), mac[0],
                     mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
            if (auto uuid = OSString::withCString(uuidStr)) {
                if (provider && !provider->getProperty("IOPlatformUUID")) {
                    provider->setProperty("IOPlatformUUID", uuid.get());
                }
                if (!platform->getProperty("IOPlatformUUID")) {
                    platform->setProperty("IOPlatformUUID", uuid.get());
                }
                IOService::publishResource("IOPlatformUUID", uuid.get());
                logf("wifi-net: published IOPlatformUUID=%s prov=%d res=%d",
                     uuidStr,
                     (provider && provider->getProperty("IOPlatformUUID")) ? 1 : 0,
                     resources->getProperty("IOPlatformUUID") ? 1 : 0);
            }
        }
    }
    ensureNetworkStack();
    IOService *controller = OSDynamicCast(IOService, OSMetaClass::allocClassWithName("IO80211Controller"));
    IO80211Interface *iface = OSTypeAlloc(IO80211Interface);
    if (!controller || !iface || !controller->init() || !iface->init()) {
        OSSafeReleaseNULL(controller);
        OSSafeReleaseNULL(iface);
        logf("wifi-net: registry alloc failed");
        return;
    }
    if (auto md = OSData::withBytes(mac, 6)) { controller->setProperty("IOMACAddress", md.get()); }
    controller->setProperty("IOBuiltin", true);
    controller = publishService(controller, platform, "ZornWLANController");
    if (!controller) { iface->release(); logf("wifi-net: controller start failed"); return; }
    iface->setProperty("IOInterfaceName", "en0");
    iface->setProperty("BSD Name", "en0");
    iface->setProperty("IOInterfaceNamePrefix", "en");
    if (auto n = OSNumber::withNumber(static_cast<unsigned long long>(IFT_ETHER), 32)) { iface->setProperty("IOInterfaceType", n.get()); }
    if (auto n = OSNumber::withNumber(0ULL, 32)) { iface->setProperty("IOInterfaceUnit", n.get()); }
    iface->setProperty("IOBuiltin", true);
    iface->setProperty("IOPrimaryInterface", true);
    iface->setProperty("IO80211InterfaceRole", "Infrastructure");
    if (!publishService(iface, controller, "ZornWLAN")) logf("wifi-net: iface start failed");
    else iface->release();
    controller->release();
}

static void start(const uint8_t mac[6]) {
    if (gIf) return;
    memcpy(gMac, mac, 6);
    struct ifnet_init_eparams p{};
    p.ver = IFNET_INIT_CURRENT_VERSION;
    p.len = sizeof p;
    p.flags = IFNET_INIT_LEGACY | IFNET_INIT_NX_NOAUTO;
    p.uniqueid = "zorn-en0";
    p.uniqueid_len = 8;
    p.name = "en";
    p.unit = 0;
    p.family = IFNET_FAMILY_ETHERNET;
    p.subfamily = IFNET_SUBFAMILY_WIFI;
    p.type = IFT_ETHER;
    p.output = ifOutput;
    p.demux = ether_demux;
    p.add_proto = ether_add_proto;
    p.del_proto = ether_del_proto;
    p.check_multi = ether_check_multi;
    p.framer = ether_frameout;
    p.ioctl = ifIoctl;
    p.event = ifEventStub;
    static const uint8_t bcast[6] = { 0xff, 0xff, 0xff, 0xff, 0xff, 0xff };
    p.broadcast_addr = bcast;
    p.broadcast_len = 6;

    ifnet_t ifp = nullptr;
    errno_t e = ifnet_allocate_extended(&p, &ifp);
    if (e || !ifp) { logf("wifi-net: ifnet alloc failed: %d", e); return; }
    ifnet_set_mtu(ifp, 1500);
    ifnet_set_flags(ifp, IFF_BROADCAST | IFF_SIMPLEX | IFF_MULTICAST, 0xffff);
    ifnet_set_baudrate(ifp, 54000000ULL);
    ifnet_set_hdrlen(ifp, 14);
    ifnet_set_addrlen(ifp, 6);
    ifnet_set_eflags(ifp, IFEF_ENQUEUE_MULTI, IFEF_ENQUEUE_MULTI);
    e = ifnet_attach(ifp, nullptr);
    if (e) { logf("wifi-net: ifnet attach failed: %d", e); ifnet_release(ifp); return; }
    ifnet_set_lladdr(ifp, mac, 6);
    e = bpf_attach(ifp, DLT_EN10MB, 14, nullptr, nullptr);
    if (e) logf("wifi-net: bpf_attach failed: %d", e);
    gIf = ifp;
    ifnet_set_flags(ifp, IFF_UP, IFF_UP);
    nw_wifi_set_events(&kEvents);
    publishMacAndRegistry(mac);
    postEvent(kEvPowerChanged, nullptr, 0);
    logf("wifi-net: en0 up mac=%02x:%02x:%02x:%02x:%02x:%02x",
        mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
}

}  // namespace zorn_wifi_net
