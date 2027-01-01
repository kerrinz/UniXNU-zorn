// SPDX-License-Identifier: BSD-2-Clause-Patent
// Adapted from UniXNU-sheng 08cde20e. Houji-specific addresses and own modem_a
// firmware only. Runs only after explicit mode 4 and successful read-only
// qualification. Resources touched by PAS are retained until reset on failure.
#include <IOKit/IOLib.h>
#include <IOKit/IOMemoryDescriptor.h>
#include <IOKit/IOBufferMemoryDescriptor.h>
#include <IOKit/IODeviceMemory.h>
#include <kern/thread.h>
#include <sys/errno.h>
#include <pexpert/pexpert.h>
#include "ZornMpssDsm.h"
#ifdef ZORN_SENSORS27
#include "ZornSensors.h"
#endif
extern "C" {
#include "QcomGlink.h"
#include "QcomQrtr.h"
#include "QcomMdt.h"
#include "QcomQmp.h"
#include "QcomRpmh.h"
#include "QcomScm.h"
#include "QcomSmem.h"
#include "QcomSmp2p.h"
#include "HoujiCmdDb.h"
#include "HoujiSmemSurvey.h"
#include "HoujiSpi.h"
#include "HoujiAdsp.h"
#if UNIXNU_IOS26 || defined(ZORN_MPSS_LOWDMA)
#define ZORN_MPSS_HW_PATH 1
#else
#define ZORN_MPSS_HW_PATH 0
#endif
#if UNIXNU_IOS26
#include "HoujiFirmwareWrite26.h"
bool zorn26_ipa_tail_write(uint64_t,const uint8_t *,size_t,bool);
void zorn26_ipa_tail_close(void);
#elif ZORN_MPSS_HW_PATH
#include "HoujiFirmwareWrite26.h"
static IOMemoryMap *gIpaTailMap27;
static volatile uint8_t *gIpaTailVa27;
static bool zorn26_ipa_tail_write(uint64_t offset, const uint8_t *data, size_t bytes, bool zero) {
    constexpr uint64_t kIpaTailBase = 0x9b098000ULL;
    constexpr uint64_t kIpaTailSize = 0x2000u; // Strictly [0x9b098000, 0x9b09a000); ZAP owns 0x9b09a000+.
    if (offset > kIpaTailSize || bytes > kIpaTailSize - offset) return false;
    if (!bytes) return true;
    if (!gIpaTailVa27) {
        IOMemoryDescriptor *mem = IOMemoryDescriptor::withPhysicalAddress(
            kIpaTailBase, kIpaTailSize, kIODirectionInOut);
        gIpaTailMap27 = mem ? mem->map(kIOMapWriteCombineCache) : nullptr;
        if (mem) mem->release();
        const uintptr_t va = gIpaTailMap27 ? static_cast<uintptr_t>(gIpaTailMap27->getVirtualAddress()) : 0;
        if (!gIpaTailMap27 || gIpaTailMap27->getLength() != kIpaTailSize || (va & 0x3fffu) != 0) {
            if (gIpaTailMap27) { gIpaTailMap27->release(); gIpaTailMap27 = nullptr; }
            return false;
        }
        gIpaTailVa27 = reinterpret_cast<volatile uint8_t *>(va);
    }
    return hjfw26_write(gIpaTailVa27, kIpaTailSize, offset, data, bytes, zero);
}
static void zorn26_ipa_tail_close(void) {
    if (gIpaTailMap27) { gIpaTailMap27->release(); gIpaTailMap27 = nullptr; }
    gIpaTailVa27 = nullptr;
}
#endif
extern uint64_t gPhysBase, gPhysSize;
int houji_fw_open(const char *path, void **handle, uint64_t *size);
void houji_qrtr_start(void);
int houji_fw_read(void *handle, uint64_t offset, void *to, size_t length);
void houji_fw_close(void *handle);
}
#include "ZornMpssRmtfs.h"
#include "ZornMpssTftp.h"
extern "C" bool zorn_mcfg_read(const char *,uint32_t,uint8_t *,uint32_t,uint32_t *);
#include "ZornMpssWindow.h"
extern "C" bool zorn_rmtfs_snapshot(uint8_t *const *, const uint32_t *);
#include "ZornTcs2.h"
#include "ZornMpssIcc.h"
#include "ZornMpssIpaSmem.h"
#include "ZornMpssReason.h"
#ifdef ZORN_MPSS_IPA_TABLES
#include "ZornMpssIpaRoutes.h"
#include "ZornMpssGsi.h"
#include "ZornMpssIpaCommands.h"
#include "ZornMpssIpaQmi.h"
#include "ZornMpssPackets.h"
#include "ZornMpssPdp.inc"
#if UNIXNU_IOS26
#include "../../native/ios26/ZornGicSpiObservation26.h"
extern "C" processor_t thread_bind(processor_t);
extern "C" processor_t cpu_to_processor(int);
extern "C" int ml_get_boot_cpu_number(void);
extern "C" kern_return_t gic_v3_spi_set_enabled_checked(uint32_t,void *,bool);
#else
extern "C" IOReturn armcpu_spi_attach(uint32_t intid, bool edge, void (*handler)(void *), void *context,
                                      uint32_t *readback, uint64_t *router);
extern "C" IOReturn armcpu_spi_mask(uint32_t intid, bool masked);
#endif
#endif
#include "ZornMpssIpa.h"
#include "../../native/video/platform/Sm8650AppsSmmuPlan.h"


extern "C" void houji_battery_start(void);
extern "C" void zorn_audio_register_adsp_channel(void);
extern "C" void zorn_adsp_notify_modem_up(void) __attribute__((weak_import));
extern "C" void zorn_adsp_qrtr_replay_to_mpss(void) __attribute__((weak_import));
extern "C" int zorn_adsp_qrtr_bridge_server(uint32_t type, uint32_t service, uint32_t instance, uint32_t node, uint32_t port) __attribute__((weak_import));
extern "C" int zorn_adsp_qrtr_bridge_pkt(const uint8_t *pkt, uint32_t len) __attribute__((weak_import));
// [0] stage (see Stage; negative: the step that failed), [1] last error, [2] IPCC interrupts, [3] the DSP's slave-kernel bits (-1 no
// item), [4] items (bit 0 SMP2P in 443, 1 out 429, 2 GLINK 478, 3 479, 4 480, 8 our partition, 9 global partition), [5] QMP state | AOSS
// link bits << 8, [6] RSC DRV id, [7] adsp.mbn KiB, [8] ms from the start call to "ready", [9] GLINK messages in, [10] out, [11] channels
// up (bit per client) | version agreed << 14 | link broken << 15, [12] channel opens nobody serves, [13] last SCM x0, [14] its x1,
// [15] votes: lcx index | lmx index << 8 | RSC done interrupts << 16
extern "C" {volatile int32_t native_adsp_stats[16]; char native_adsp_text[96];}

// Iris and IPA both select free APPS SMMU banks dynamically. Serialize
// selection through publication without holding a spinlock over allocations.
static uint32_t gAppsConfig;
extern "C" bool zorn_apps_config_begin(void) {
    for (unsigned i = 0; i < 120; ++i) {
        uint32_t empty = 0;
        if (__atomic_compare_exchange_n(&gAppsConfig,&empty,1u,false,
                                        __ATOMIC_ACQUIRE,__ATOMIC_RELAXED)) return true;
        IOSleep(1);
    }
    return false;
}
extern "C" void zorn_apps_config_end(void) {
    __atomic_store_n(&gAppsConfig,0u,__ATOMIC_RELEASE);
}

// Probe hands off to the transport worker before it starts. Only one
// producer at a time, and one CDC packet consumer. Never block either.
// Iris and the polled audio/MPSS path share APPS RSC TCS2. The owner
// sleeps during hardware completion, so never hold a spin lock across it.
static uint32_t gTcs2Owner;
extern "C" bool zorn_tcs2_try(void) {
    uint32_t expected = 0;
    return __atomic_compare_exchange_n(&gTcs2Owner, &expected, 1u, false,
                                       __ATOMIC_ACQUIRE, __ATOMIC_RELAXED);
}
extern "C" bool zorn_tcs2_acquire(void) {
    for (unsigned i = 0; i < 120; ++i) {
        uint32_t expected = 0;
        if (__atomic_compare_exchange_n(&gTcs2Owner, &expected, 1u, false,
                                        __ATOMIC_ACQUIRE, __ATOMIC_RELAXED)) return true;
        if (expected == 2u) return false;
        IOSleep(1);
    }
    return false;
}
extern "C" void zorn_tcs2_release(bool idle) {
    __atomic_store_n(&gTcs2Owner, idle ? 0u : 2u, __ATOMIC_RELEASE);
}

using ZornMpss::Bandwidth;
static ZornMpss::DdrState gCpuDdr;
static ZornMpss::IccPlan gPilPlan;
static ZornMpss::IpaPower gIpaPower;
static bool gIpaClockHeld;
// Called only under TCS2. A null output acknowledges a completed CPU vote.
extern "C" void zorn_mpss_ddr(const uint32_t *addr, const uint32_t *raw, uint32_t *out) {
    using namespace ZornMpss;
    for (unsigned i = 0; i < 3; ++i) {
        if (!out) {
            gCpuDdr.address[i] = addr[i];
            gCpuDdr.word[i] = raw[i];
            continue;
        }
        out[i] = raw[i];
        if (gCpuDdr.mode == Bandwidth::Off) continue;
        for (unsigned j = 0; j < gPilPlan.count; ++j) {
            const BcmVote &v = gPilPlan.votes[j];
            if (v.address != addr[i]) continue;
            // CPU and PIL use different VCD batch boundaries.
            const uint32_t commit = 1u << 30;
            out[i] = (combined(v, gCpuDdr.mode, raw[i]) & ~commit) | (raw[i] & commit);
            break;
        }
    }
}

namespace {
constexpr unsigned kMpssLines = 256;
char gMpssLines[kMpssLines][144];
uint32_t gMpssHead, gMpssTail, gMpssDropped;

constexpr unsigned kVoiceLines = 64;
char gVoiceLines[kVoiceLines][144];
uint32_t gVoiceHead, gVoiceTail, gVoiceDropped;

bool isPriorityVoiceLine(const char *s) {
    return !strncmp(s, "ZORN voice", 10) || !strncmp(s, "ZORN audio", 10) ||
           !strncmp(s, "K80 ADSP", 8) || !strncmp(s, "K80 QRTR", 8);
}

void pushVoiceLine(char *text) {
    const uint32_t head = __atomic_load_n(&gVoiceHead, __ATOMIC_RELAXED);
    if (head - __atomic_load_n(&gVoiceTail, __ATOMIC_ACQUIRE) >= kVoiceLines) {
        __atomic_fetch_add(&gVoiceDropped, 1u, __ATOMIC_RELAXED);
        return;
    }
    for (char *c = text; *c; ++c)
        if (*c == '\r' || *c == '\n') { *c = 0; break; }
    strlcpy(gVoiceLines[head % kVoiceLines], text, sizeof(gVoiceLines[0]));
    __atomic_store_n(&gVoiceHead, head + 1, __ATOMIC_RELEASE);
}

void voiceLog(const char *format, ...) __attribute__((format(printf, 1, 2)));
void voiceLog(const char *format, ...) {
    char text[sizeof(gVoiceLines[0])];
    va_list args;
    va_start(args, format);
    const int n = vsnprintf(text, sizeof(text), format, args);
    va_end(args);
    if (n <= 0) return;
#if UNIXNU_IOS26
    IOLog("%s", text);
#else
    printf("[ZORN27] %s", text);
#endif
    pushVoiceLine(text);
}

void mpssLog(const char *format, ...) __attribute__((format(printf, 1, 2)));
void mpssLog(const char *format, ...) {
    char text[sizeof(gMpssLines[0])];
    va_list args;
    va_start(args, format);
    const int n = vsnprintf(text, sizeof(text), format, args);
    va_end(args);
    if (n <= 0) return;
#if UNIXNU_IOS26
    IOLog("%s", text);
#else
    printf("[ZORN27] %s", text);
#endif
    if (isPriorityVoiceLine(text)) {
        pushVoiceLine(text);
        return;
    }
    const uint32_t head = __atomic_load_n(&gMpssHead, __ATOMIC_RELAXED);
    if (head - __atomic_load_n(&gMpssTail, __ATOMIC_ACQUIRE) >= kMpssLines) {
        __atomic_fetch_add(&gMpssDropped, 1u, __ATOMIC_RELAXED);
        return;
    }
    for (char *c = text; *c; ++c)
        if (*c == '\r' || *c == '\n') { *c = 0; break; }
    strlcpy(gMpssLines[head % kMpssLines], text, sizeof(text));
    __atomic_store_n(&gMpssHead, head + 1, __ATOMIC_RELEASE);
}
}

extern "C" unsigned zorn_mpss_packet(char *line, unsigned cap) {
    const uint32_t vtail = __atomic_load_n(&gVoiceTail, __ATOMIC_RELAXED);
    if (vtail != __atomic_load_n(&gVoiceHead, __ATOMIC_ACQUIRE)) {
        const int n = snprintf(line, cap, "%s vdrop=%u\r\n", gVoiceLines[vtail % kVoiceLines],
                               __atomic_load_n(&gVoiceDropped, __ATOMIC_RELAXED));
        if (n <= 0 || unsigned(n) >= cap) return 0;
        __atomic_store_n(&gVoiceTail, vtail + 1, __ATOMIC_RELEASE);
        return unsigned(n);
    }
    const uint32_t tail = __atomic_load_n(&gMpssTail, __ATOMIC_RELAXED);
    if (tail == __atomic_load_n(&gMpssHead, __ATOMIC_ACQUIRE)) return 0;
    const int n = snprintf(line, cap, "%s drop=%u\r\n", gMpssLines[tail % kMpssLines],
                           __atomic_load_n(&gMpssDropped, __ATOMIC_RELAXED));
    if (n <= 0 || unsigned(n) >= cap) return 0;
    __atomic_store_n(&gMpssTail, tail + 1, __ATOMIC_RELEASE);
    return unsigned(n);
}

namespace {
enum Stage {
    StMapped = 1, StSurveyed = 2, StFirmware = 3, StSmp2p = 4, StDoorbells = 5, StLoadState = 6, StRails = 7, StDtb = 8, StLoaded = 9,
    StStarted = 10, StReady = 11, StGlink = 12, StChannel = 13,
};
constexpr uint64_t kSmem = 0x81d00000, kSmemSize = 0x200000, kMutex = 0x1f40000 + 3 * 0x1000, kIpcc = 0x406000, kAoss = 0xc300000;
constexpr uint64_t kRscDrv = 0x17a20000, kRscTcs = 0xd00, kCmdDb = 0x81c60000, kCmdDbSize = 0x20000;
constexpr uint64_t kAdspBase = 0x9df00000, kAdspSize = 0x4680000, kDtbBase = 0x9de80000, kDtbSize = 0x80000;
constexpr uint32_t kPasAdsp = 1, kPasDtb = 36, kRemotePid = 2, kItemIn = 443, kItemOut = 429, kItemCrash = 423;
constexpr uint32_t kItemGlinkDesc = 478, kItemGlinkTx = 479, kItemGlinkRx = 480, kGlinkFifo = 0x4000;
constexpr uint32_t kSpiIpcc = 229, kSpiRsc = 5;
constexpr uint32_t kFatal = 1u << 0, kReady = 1u << 1, kHandover = 1u << 2;
constexpr uint32_t kEvSmp2p = 1, kEvGlink = 2, kEvAop = 4, kEvRsc = 8, kEvSend = 16;
// pineapple.dtsi smp2p-modem and modem glink-edge, qcom-ipcc.h.
constexpr uint32_t kMpssPid = 1, kMpssClient = 2, kMpssIn = 435, kMpssOut = 428;
constexpr uint32_t kEvModemState = 32, kEvModemGlink = 64;
bool gMpssProbe = false; // selected before the worker and IRQ handler start
constexpr unsigned kClients = 6, kQueue = 128;

struct Window {IOMemoryMap *map; volatile uint8_t *va;};
bool mapWindow(Window &w, uint64_t base, uint64_t size, IOOptionBits cache = kIOMapInhibitCache) {
    IODeviceMemory *memory = IODeviceMemory::withRange(base, size);
    w.map = memory ? memory->map(kIOMapAnywhere | cache) : nullptr;
    if (memory) memory->release();
    w.va = w.map ? reinterpret_cast<volatile uint8_t *>(w.map->getVirtualAddress()) : nullptr;
    return w.va != nullptr;
}
void unmap(Window &w) {if (w.map) w.map->release(); w = {};}
uint32_t rd(const Window &w, uint64_t at) {return *reinterpret_cast<volatile uint32_t *>(w.va + at);}
void wr(const Window &w, uint64_t at, uint32_t value) {*reinterpret_cast<volatile uint32_t *>(w.va + at) = value; __asm__ volatile("dsb sy" ::: "memory");}
void readCrashReason();
void fail(int step, int error) {
    native_adsp_stats[1] = error;
    native_adsp_stats[0] = -step;
    IOLog("HOUJI ADSP failure: step=%d error=%d\n",step,error);
    if (step == StChannel && error == -5) {
        readCrashReason();
        IOLog("HOUJI ADSP crash reason: %s\n",
              native_adsp_text[0] ? native_adsp_text : "unavailable");
    }
}
void stage(int value) {
    // serviceGlink revisits the current stage for every packet.
    if(native_adsp_stats[0]==value)return;
    native_adsp_stats[0]=value;IOLog("HOUJI ADSP stage=%d\n",value);
}
void note(const char *prefix, const char *text) {
    size_t at = 0;
    for (; prefix[at] && at < sizeof native_adsp_text - 1; ++at) native_adsp_text[at] = prefix[at];
    for (size_t i = 0; text[i] && at < sizeof native_adsp_text - 1; ++i) native_adsp_text[at++] = text[i];
    native_adsp_text[at] = 0;
}

Window gSmemW, gMutex, gIpcc, gAoss, gRsc;
QcomSmem gSmem;
QcomSmemPartition gPart;
QcomSmp2p gP2p;
int gStopEntry = -1;
QcomQmp gQmp;
QcomGlink gGlink;
bool gGlinkStarted;
QcomRscLayout gLayout;
uint32_t gRscIrqBits;
volatile uint32_t gPending, gRscDone;

// ---- clients ----
struct Message {uint32_t length; uint8_t data[HOUJI_ADSP_MAX_MESSAGE];};
}  // namespace
struct HoujiAdspChannel {
    char name[QCOM_GLINK_NAME];
    uint32_t intent_size, intent_count;
    int initiator;
    HoujiAdspClient client;
    void *context;
    uint8_t *storage;
    QcomGlinkChannel *glink;
    Message *queue;  // kQueue slots
    uint32_t head, count;
    bool online;
};
namespace {
HoujiAdspChannel gClients[kClients];
uint32_t gClientCount;
IOLock *gClientLock;

void wake(uint32_t bits) {
    __atomic_fetch_or(&gPending, bits, __ATOMIC_RELEASE);
    thread_wakeup((event_t)&gPending);
}

// ---- interrupts: acknowledge, record, wake ----
void ipccIrq(void *) {
    uint32_t bits = 0;
    for (unsigned n = 0; n < 32; ++n) {
        const uint32_t id = rd(gIpcc, QCOM_IPCC_RECV_ID);
        if (id == QCOM_IPCC_NONE) break;
        wr(gIpcc, QCOM_IPCC_RECV_CLEAR, id);
        if (id == qcom_ipcc_id(QCOM_IPCC_CLIENT_LPASS, QCOM_IPCC_SIGNAL_SMP2P)) bits |= kEvSmp2p;
        else if (id == qcom_ipcc_id(QCOM_IPCC_CLIENT_LPASS, QCOM_IPCC_SIGNAL_GLINK_QMP)) bits |= kEvGlink;
        else if (id == qcom_ipcc_id(QCOM_IPCC_CLIENT_AOP, QCOM_IPCC_SIGNAL_GLINK_QMP)) bits |= kEvAop;
        else if (gMpssProbe && id == qcom_ipcc_id(kMpssClient, QCOM_IPCC_SIGNAL_SMP2P)) bits |= kEvModemState;
        else if (gMpssProbe && id == qcom_ipcc_id(kMpssClient, QCOM_IPCC_SIGNAL_GLINK_QMP)) bits |= kEvModemGlink;
    }
    native_adsp_stats[2] = native_adsp_stats[2] + 1;
    if (bits) wake(bits);
}
void rscIrq(void *) {
    const uint32_t status = rd(gRsc, kRscTcs + gLayout.irq_status) & gRscIrqBits;
    if (!status) return;
    wr(gRsc, kRscTcs + gLayout.irq_clear, status);
    __atomic_fetch_or(&gRscDone, status, __ATOMIC_RELEASE);
    native_adsp_stats[15] = native_adsp_stats[15] + (1 << 16);
    wake(kEvRsc);
}

// Waits for an event up to ms milliseconds; returns the event bits (0: the deadline passed).
uint32_t waitEvents(uint32_t ms) {
    uint32_t bits = __atomic_exchange_n(&gPending, 0, __ATOMIC_ACQ_REL);
    if (bits) return bits;
    assert_wait_timeout((event_t)&gPending, THREAD_UNINT, ms, kMillisecondScale);
    bits = __atomic_exchange_n(&gPending, 0, __ATOMIC_ACQ_REL);
    if (bits) {clear_wait(current_thread(), THREAD_AWAKENED); return bits;}
    thread_block(THREAD_CONTINUE_NULL);
    return __atomic_exchange_n(&gPending, 0, __ATOMIC_ACQ_REL);
}

void ring(uint32_t client, uint32_t signal) {wr(gIpcc, QCOM_IPCC_SEND, qcom_ipcc_id(client, signal));}
void kickAop(void *) {ring(QCOM_IPCC_CLIENT_AOP, QCOM_IPCC_SIGNAL_GLINK_QMP);}
void kickGlink(void *) {ring(QCOM_IPCC_CLIENT_LPASS, QCOM_IPCC_SIGNAL_GLINK_QMP);}
void kickSmp2p() {ring(QCOM_IPCC_CLIENT_LPASS, QCOM_IPCC_SIGNAL_SMP2P);}

// ---- SMEM helpers (allocation under the TCSR hardware mutex) ----
bool lockSmem() {
    // The mutex is held only for the few writes of one allocation by whichever processor has it; it is tried a bounded number of times.
    for (unsigned i = 0; i < 1000; ++i) {
        wr(gMutex, 0, 1);
        if (rd(gMutex, 0) == 1) return true;
        IODelay(10);
    }
    return false;
}
void unlockSmem() {wr(gMutex, 0, 0);}
int sparseWord(void *ctx,uint32_t at,uint32_t *value) {
    const Window *w=static_cast<const Window *>(ctx);*value=rd(*w,at);return 1;
}
int partition(QcomSmemPartition *out) {
    HoujiSmemReader reader={sparseWord,&gSmemW,(uint32_t)kSmemSize,0,8192,0,0};
    HoujiSmemPart part={};int rc=houji_smem_partition_ro(&reader,0,kRemotePid,&part);
    if(rc)return rc;
    // The upstream writer uses exactly the same validated partition fields.
    return qcom_smem_partition(&gSmem,0,kRemotePid,out);
}
volatile uint8_t *item(uint16_t id,uint32_t *size) {
    HoujiSmemReader reader={sparseWord,&gSmemW,(uint32_t)kSmemSize,0,8192,0,0};
    HoujiSmemPart part={};uint32_t at=0,bytes=0;
    if(houji_smem_partition_ro(&reader,0,kRemotePid,&part) ||
       houji_smem_item_ro(&reader,&part,id,&at,&bytes) || (at&3))return nullptr;
    if(size)*size=bytes;return gSmemW.va+at;
}
int allocItem(uint16_t id,uint32_t size) {
    if(!lockSmem())return -16;
    int rc=partition(&gPart);
    if(!rc)rc=qcom_smem_alloc(&gSmem,&gPart,id,size);
    unlockSmem();
    if(rc && rc!=QcomSmemExists)return rc;
    uint32_t actual=0;return item(id,&actual) && actual>=size?0:-22;
}

void readCrashReason() {
    native_adsp_text[0] = 0;
    QcomSmemPartition global;
    uint32_t at = 0, size = 0;
    if (qcom_smem_partition(&gSmem, QCOM_SMEM_HOST_GLOBAL, QCOM_SMEM_HOST_GLOBAL, &global))
        return;
    // SM8650 firmware has used 605 and 601 for SMEM_SSR_REASON_ADSP. 423 is
    // retained as the older ADSP item used by the original bring-up image.
    const uint16_t ids[] = {605, 601, kItemCrash};
    bool found = false;
    for (unsigned i = 0; i < sizeof(ids) / sizeof(ids[0]); ++i) {
        at = size = 0;
        if (!qcom_smem_find(&gSmem, &global, ids[i], &at, &size) && size &&
            (at & 3u) == 0 && at < kSmemSize && size <= kSmemSize - at) {
            found = true;
            break;
        }
    }
    if (!found) return;
    char text[80];
    size_t n = 0;
    for (; n < sizeof text - 1 && n < size; ++n) {const char c = (char)(rd(gSmemW,(at+(uint32_t)n)&~3u) >> (8*((at+n)&3))); if (!c) break; text[n] = c >= 32 && c < 127 ? c : '.';}
    text[n] = 0;
    if (n) note("crash: ", text);
}

// ---- startup survey: reads only ----
void survey() {
    int32_t bits = 0;
    if (!qcom_smem_partition(&gSmem, QCOM_SMEM_HOST_APPS, kRemotePid, &gPart)) {
        bits |= 1 << 8;
        const uint16_t ids[5] = {kItemIn, kItemOut, kItemGlinkDesc, kItemGlinkTx, kItemGlinkRx};
        for (unsigned i = 0; i < 5; ++i) if (item(ids[i], nullptr)) bits |= 1 << i;
    }
    QcomSmemPartition global;
    if (!qcom_smem_partition(&gSmem, QCOM_SMEM_HOST_GLOBAL, QCOM_SMEM_HOST_GLOBAL, &global)) bits |= 1 << 9;
    native_adsp_stats[4] = bits;
    native_adsp_stats[3] = -1;
    uint32_t inBytes=0;
    if (volatile uint8_t *in = item(kItemIn, &inBytes)) {
        if(inBytes<QCOM_SMP2P_ITEM_BYTES){native_adsp_stats[3]=1;return;}
        QcomSmp2p view = {};
        view.in = reinterpret_cast<volatile uint32_t *>(in);
        view.local_pid = 0; view.remote_pid = kRemotePid;
        const int index = qcom_smp2p_check_in(view.in, 0, kRemotePid) ? -1 : qcom_smp2p_find_in(&view, "slave-kernel");
        if (index >= 0) native_adsp_stats[3] = (int32_t)qcom_smp2p_in_value(&view, index);
    }
    const uint32_t up = 0xffff;
    native_adsp_stats[5] = (rd(gAoss, 0) == 0x4d41494cu ? 1 : 0) << 12 | (rd(gAoss, 0xc) == up) << 8 | (rd(gAoss, 0x24) == up) << 9 |
                           (rd(gAoss, 0x14) == up) << 10 | (rd(gAoss, 0x2c) == up) << 11;
    native_adsp_stats[6] = (int32_t)rd(gRsc, 0);
    readCrashReason();
}

void service(uint32_t bits);

// ---- RPMh proxy votes ----
QcomRpmhResource gLcx,gLmx,gXo;
bool gProxyHeld;
bool gRscPolling = false;
int gTcs=-1;
// pineapple-regulators.dtsi maps the modem's "mx" supply to MSS, not MX.
// Resolve ARC indices from this boot's command DB. The generic lookup clamps
// an unsatisfied request to the highest index, which is unsafe for PIL.
struct MpssPower {
    uint32_t address[3], value[3]; // XO, CX, MSS
};

int resolveMpssPower(HoujiCmdDb &db, MpssPower &power) {
    const char *names[] = {"xo.lvl", "cx.lvl", "mss.lvl"};
    const uint32_t minimum[] = {0, 384, 320}; // TURBO, NOM_L1
    for (unsigned i = 0; i < 3; ++i) {
        QcomRpmhResource r = {};
        int rc = houji_cmd_find(&db, names[i], &r);
        if (rc) return rc;
        for (unsigned j = 0; j < i; ++j)
            if (power.address[j] == r.address) return QcomRpmhCorrupt;
        power.address[i] = r.address;
        if (!i) {
            power.value[i] = 3; // RPMH_CXO_CLK on
            continue;
        }
        uint32_t index = 0;
        rc = qcom_rpmh_level_index(&r, minimum[i], &index);
        if (rc || !index || index >= r.level_count || r.levels[index] < minimum[i])
            return QcomRpmhNoLevel;
        power.value[i] = index;
    }
    return 0;
}

MpssPower gMpssPower;
bool gMpssPowerReady;
void previewMpssPower() {
    Window window = {};
    if (!mapWindow(window, kCmdDb, kCmdDbSize)) {
        mpssLog("K80 MPSS cmd-db map failed\n");
        return;
    }
    HoujiCmdDb db = {sparseWord, &window, (uint32_t)kCmdDbSize, 0, 0};
    MpssPower power = {};
    const int rc = resolveMpssPower(db, power);
    ZornMpss::IccPlan bus = {}, crypto = {};
    const int busRc = ZornMpss::planIcc(db, ZornMpss::Path::Bus, bus);
    const int cryptoRc = ZornMpss::planIcc(db, ZornMpss::Path::Crypto, crypto);
    ZornMpss::IpaPower ipa = {};
    const int ipRc = ZornMpss::planIpaPower(db, ipa);
    mpssLog("K80 MPSS ipa IP0=%d addr=%x unitKhz=%u vcd=%u vote=%x fabric=%u/%u\n",
            ipRc, ipa.address, ipa.unitKhz, ipa.vcd, ipa.enable, ipa.fabric.count, ipa.fabric.groups);
    int ro = 0;
    const bool shared = !ipRc && ipa.address == 0x50038 && ipa.unitKhz == 40 &&
                        ipa.vcd == 7 && PE_parse_boot_argn("zmro", &ro, sizeof(ro)) && (ro == 1 || ro == 2);
    if (!busRc && !cryptoRc && zorn_tcs2_acquire()) {
        if (shared) gIpaPower = ipa;
        gPilPlan = shared ? ipa.fabric : crypto;
        if (!gCpuDdr.address[0] && !gCpuDdr.address[1] && !gCpuDdr.address[2]) {
            for (unsigned i = 0; i < gPilPlan.count; ++i) {
                const int j = ZornMpss::cpuIndex(gPilPlan.votes[i].id);
                if (j >= 0) gCpuDdr.address[j] = gPilPlan.votes[i].address;
            }
        }
        auto snapshot = gCpuDdr;
        zorn_tcs2_release(true);
        bool uncertain = false;
        unsigned writes = 0;
        int dry = ZornMpss::transition(gPilPlan, snapshot, Bandwidth::Crypto, uncertain,
            [&](const uint32_t *addresses, const uint32_t *values, unsigned count) {
                QcomRpmhWrite ops[20];
                unsigned n = qcom_rpmh_active_request(&gLayout, 2, addresses, values, count, ops, 20);
                writes += n;
                return n ? 0 : -22;
            });
        mpssLog("K80 MPSS icc merge=%d writes=%u\n", dry, writes);
    }
    mpssLog("K80 MPSS icc bus=%d/%u/%u crypto=%d/%u/%u reads=%u\n",
            busRc, bus.count, bus.groups, cryptoRc, crypto.count, crypto.groups, db.reads);
    unmap(window);
    // Encode only. No RSC writes or changes to shared CX/XO votes.
    QcomRpmhWrite writes[20];
    const unsigned n = rc ? 0 : qcom_rpmh_active_request(&gLayout, gRscPolling ? 2 : 1,
        power.address, power.value, 3, writes, 20);
    if (n) {
        gMpssPower = power;
        gMpssPowerReady = true;
    }
    mpssLog("K80 MPSS rpmh=%d xo=%x/%u cx=%x/%u mss=%x/%u writes=%u\n",
          rc, power.address[0], power.value[0], power.address[1], power.value[1],
          power.address[2], power.value[2], n);
}

bool readResources() {
    Window db={};if(!mapWindow(db,kCmdDb,kCmdDbSize))return false;
    HoujiCmdDb r={sparseWord,&db,(uint32_t)kCmdDbSize,0,0};
    const bool ok=!houji_cmd_find(&r,"lcx.lvl",&gLcx) &&
      !houji_cmd_find(&r,"lmx.lvl",&gLmx) && !houji_cmd_find(&r,"xo.lvl",&gXo);
    unmap(db);return ok;
}
int pollOwnedTcs2(const uint32_t *addresses, const uint32_t *values, unsigned count) {
    return zornPollTcs2(gLayout, addresses, values, count,
            [&](unsigned off) { return rd(gRsc, kRscTcs + off); },
            [&](unsigned off, uint32_t data) {
                wr(gRsc, kRscTcs + off, data);
                __asm__ volatile("dsb sy" ::: "memory");
            }, [] { IOSleep(2); });
}

static bool gIccUncertain;
// IP0 is a separate RPMh clock request. Take the fabric vote first,
// and keep it until IP0 disable has completed, including failure unwind.
int setIpaClock(bool enable) {
    if (enable == gIpaClockHeld) return 0;
    if (!gIpaPower.address || !zorn_tcs2_acquire()) return -16;
    const int rc = ZornMpss::clockTransition(gIpaPower,gCpuDdr.mode,enable,
                                            gIpaClockHeld,gIccUncertain,pollOwnedTcs2);
    zorn_tcs2_release(!gIccUncertain);
    mpssLog("K80 MPSS ipa clock=%u rc=%d held=%u uncertain=%u\n",
            unsigned(enable),rc,unsigned(gIpaClockHeld),unsigned(gIccUncertain));
    return rc;
}

Bandwidth afterHandover() {
    return gIpaClockHeld ? Bandwidth::Ipa : Bandwidth::Off;
}

int setModemBandwidth(Bandwidth next) {
    if (next == Bandwidth::Off && gIpaClockHeld) {
        const int rc = setIpaClock(false);
        if (rc) return rc;
    }
    if (!zorn_tcs2_acquire()) return -16;
    const int rc = ZornMpss::transition(gPilPlan, gCpuDdr, next, gIccUncertain, pollOwnedTcs2);
    zorn_tcs2_release(!gIccUncertain);
    mpssLog("K80 MPSS icc mode=%u rc=%d uncertain=%u\n", unsigned(next), rc, unsigned(gIccUncertain));
    return rc;
}

int submitRails(const uint32_t *addresses, const uint32_t *values, unsigned count = 3) {
    if (!count || count > 4) return -22;
    if (gRscPolling) {
        if (!zorn_tcs2_acquire()) return -16;
        const int rc = pollOwnedTcs2(addresses, values, count);
        zorn_tcs2_release(rc != -60);
        return rc;
    }
    const unsigned tcs=1;const uint32_t base=kRscTcs+tcs*gLayout.tcs_stride;
    if(!rd(gRsc,base+gLayout.status) || rd(gRsc,base+gLayout.cmd_enable) ||
       (rd(gRsc,kRscTcs+gLayout.irq_status)&(1u<<tcs)))return -16;
    if(gTcs<0) {
        gTcs=tcs;gRscIrqBits=1u<<tcs;
        wr(gRsc,kRscTcs,rd(gRsc,kRscTcs)|gRscIrqBits);
    }
    QcomRpmhWrite writes[20];
    const unsigned n=qcom_rpmh_active_request(&gLayout,tcs,addresses,values,count,writes,20);
    if(!n)return -22;
    __atomic_store_n(&gRscDone,0,__ATOMIC_RELEASE);
    for(unsigned i=0;i<n;i++)wr(gRsc,kRscTcs+writes[i].offset,writes[i].value);
    uint64_t deadline;clock_interval_to_deadline(100,kMillisecondScale,&deadline);
    bool done=false;
    do {
        done=((__atomic_load_n(&gRscDone,__ATOMIC_ACQUIRE)|rd(gRsc,kRscTcs+gLayout.irq_status))&gRscIrqBits)!=0;
        if(done && rd(gRsc,base+gLayout.status))break;
        done=false;service(waitEvents(10));
    }while(mach_absolute_time()<deadline);
    if(!done)done=((__atomic_load_n(&gRscDone,__ATOMIC_ACQUIRE)|rd(gRsc,kRscTcs+gLayout.irq_status))&gRscIrqBits) &&
                 rd(gRsc,base+gLayout.status);
    if(!done)return -60; // Do not clear or reprogram an uncertain in-flight TCS.
    const unsigned m=qcom_rpmh_finish(&gLayout,tcs,writes,20);
    for(unsigned i=0;i<m;i++)wr(gRsc,kRscTcs+writes[i].offset,writes[i].value);
    return 0;
}

int vote(uint32_t lcx, uint32_t lmx) {
    const uint32_t addresses[] = {gLcx.address, gLmx.address, gXo.address};
    const uint32_t values[] = {lcx, lmx, (lcx || lmx) ? 3u : 0u};
    int rc = submitRails(addresses, values);
    if (!rc) {
        native_adsp_stats[15] = (native_adsp_stats[15] & ~0xffff) | (int32_t)(lcx | lmx << 8);
        gProxyHeld = lcx || lmx;
    }
    return rc;
}

// ---- secure world calls ----
static bool scmPending; // Serialized ADSP/MPSS owner.
struct ScmResult {int64_t x0; uint64_t x1;};
ScmResult scmCall(uint32_t fn, uint32_t arginfo, uint64_t a, uint64_t b, uint64_t c, uint64_t extra) {
    if (scmPending) return {QCOM_SCM_INTERRUPTED, 0};
    ScmResult result = {-1, 0};
    uint64_t deadline;
    clock_interval_to_deadline(20000, kMillisecondScale, &deadline);
    unsigned totalResumes = 0;
    for (unsigned busy = 0; busy < 20; ++busy) {
        uint64_t function = fn, session = 0;
        unsigned resumes = 0;
        for (;;) {
            register uint64_t x0 __asm__("x0") = function, x1 __asm__("x1") = arginfo, x2 __asm__("x2") = a, x3 __asm__("x3") = b,
                              x4 __asm__("x4") = c, x5 __asm__("x5") = extra, x6 __asm__("x6") = session, x7 __asm__("x7") = 0;
            __asm__ volatile("smc #0" : "+r"(x0), "+r"(x1), "+r"(x2), "+r"(x3), "+r"(x4), "+r"(x5), "+r"(x6), "+r"(x7)
                             :: "x8", "x9", "x10", "x11", "x12", "x13", "x14", "x15", "x16", "x17", "cc", "memory");
            result = {int32_t(x0), x1};
            if (result.x0 != QCOM_SCM_INTERRUPTED || ++resumes >= 20000000u ||
                mach_absolute_time() >= deadline) break;
            function = QCOM_SCM_INTERRUPTED;  // resume the interrupted call in its session
            session = x6;
        }
        totalResumes += resumes;
        if (result.x0 != QCOM_SCM_V2_EBUSY) break;
        IOSleep(30);
    }
    // A WAITQ response is not a completed error. Never replay those
    // requests or recycle their DMA backing before a platform reset.
    if (result.x0 == QCOM_SCM_INTERRUPTED || result.x0 == 2 || result.x0 == 3)
        scmPending = true;
    if (result.x0 != 0 || result.x1 != 0)
        mpssLog("K80 SCM fn=%x rc=%lld/%llu res=%u pend=%u\n",
                fn, (long long)result.x0, (unsigned long long)result.x1,
                totalResumes, unsigned(scmPending));
    return result;
}
ScmResult scm(uint32_t command, uint32_t arginfo, uint64_t a, uint64_t b, uint64_t c) {
    const auto result = scmCall(qcom_scm_fn(QCOM_SCM_SVC_PIL, command), arginfo, a, b, c, 0);
    native_adsp_stats[13] = (int32_t)result.x0;
    native_adsp_stats[14] = (int32_t)result.x1;
    return result;
}
bool scmOk(const ScmResult &r) {return r.x0 == 0 && r.x1 == 0;}

void cleanToPoc(const void *start, size_t length) {
    uint64_t ctr;
    __asm__ volatile("mrs %0, ctr_el0" : "=r"(ctr));
    const uintptr_t line = static_cast<uintptr_t>(4) << ((ctr >> 16) & 15);
    for (uintptr_t a = reinterpret_cast<uintptr_t>(start) & ~(line - 1); a < reinterpret_cast<uintptr_t>(start) + length; a += line)
        __asm__ volatile("dc civac, %0" :: "r"(a) : "memory");
    __asm__ volatile("dsb sy" ::: "memory");
}

// ---- a firmware image: parsed from its file, metadata handed over, segments written into the carveout ----
struct Image {  // plain data, zero at start: the two live in static storage (a few KiB of header table each, kept off the stack)
    void *file;
    uint64_t size;
    QcomMdtImage mdt;
    IOBufferMemoryDescriptor *meta;
    bool prepared,submitted,pasInitialized;
    Window low;
    uint64_t lowPhys, lowBytes;
};
Image gDtbImage, gAdspImage;
int fileRead(void *context, uint64_t offset, void *to, size_t length) {return houji_fw_read(context, offset, to, length);}
void release(Image &image) {
    if (image.file) houji_fw_close(image.file);
    if (image.low.map && !image.submitted) {
#if ZORN_MPSS_HW_PATH
        if (image.low.va && image.lowBytes)
            hjfw26_write(image.low.va, image.lowBytes, 0, nullptr, image.lowBytes, true);
#endif
        unmap(image.low);
        image.lowPhys = image.lowBytes = 0;
    }
    if(image.meta && !image.submitted) {
        if(image.prepared)image.meta->complete();
        image.meta->release();image.meta=nullptr;image.prepared=false;
    }
    // Submitted metadata is deliberately retained until reset, even on error.
    image.file=nullptr;
}
int openImage(Image &image, const char *path) {
    int rc = houji_fw_open(path, &image.file, &image.size);
    if (rc) {image.file = nullptr; return rc;}
    rc = qcom_mdt_parse(&image.mdt, image.size, fileRead, image.file);
    return rc ? 1000 - rc : 0;
}
// Shared by ADSP and MPSS. Preparing the buffer does not transfer ownership.
int prepareMetadata(Image &image, uint64_t mask, uint64_t &phys) {
    const uint64_t bytes = qcom_mdt_metadata_size(&image.mdt);
    image.meta = IOBufferMemoryDescriptor::inTaskWithPhysicalMask(kernel_task, (IOOptionBits)kIODirectionInOut | (IOOptionBits)kIOMemoryPhysicallyContiguous, bytes,
                                                                 mask);
    if (!image.meta || image.meta->prepare() != kIOReturnSuccess) return -12;
    image.prepared=true;
    uint8_t *va = static_cast<uint8_t *>(image.meta->getBytesNoCopy());
    if (qcom_mdt_metadata(&image.mdt, fileRead, image.file, va, bytes)) return -5;
    cleanToPoc(va, bytes);
    phys = image.meta->getPhysicalSegment(0, nullptr, kIOMemoryMapperNone);
    return phys ? 0 : -12;
}

// init_image with the metadata in physically contiguous memory, then the memory setup of a relocatable image.
int authenticateHeader(Image &image, uint32_t pas, uint64_t base) {
#if UNIXNU_IOS26
    if(pas==kPasDtb)IOLog("ZORN ADSP: DTB metadata authentication begin\n");
#endif
    uint64_t phys = 0;
    int rc = 0;
    if (image.prepared && image.meta && !image.submitted) {
        phys = image.lowPhys ? image.lowPhys :
            image.meta->getPhysicalSegment(0, nullptr, kIOMemoryMapperNone);
        if (!phys) return -12;
    } else if (!image.meta) {
        rc = prepareMetadata(image, 0xfffffffffffff000ull, phys);
    } else return -16;
    if (rc) return rc;
    image.submitted = true;
    if (!scmOk(scm(QCOM_SCM_PAS_INIT_IMAGE, qcom_scm_args(2, QCOM_SCM_VAL, QCOM_SCM_RW, 0), pas, phys, 0))) return -1;
    image.pasInitialized = true;
    if (image.mdt.relocatable &&
        !scmOk(scm(QCOM_SCM_PAS_MEM_SETUP, qcom_scm_args(3, 0, 0, 0), pas, base, qcom_mdt_span(&image.mdt))))
        return -2;
#if UNIXNU_IOS26
    if(pas==kPasDtb)IOLog("ZORN ADSP: DTB metadata accepted\n");
#endif
    return 0;
}
// Xiaomi pineapple_mpss_resource and pineapple.dtsi memory-region order.
struct MpssRegion {
    const char *name;
    uint32_t pas;
    uint64_t base, capacity;
};
constexpr MpssRegion kModem = {"modem", 4, 0x8bc00000ULL, 0xf400000ULL};
// data/ipa.dtsi selects ipa_gsi_mem, not the adjacent ipa_fw_mem.
constexpr MpssRegion kIpaGsi = {"ipa_fws", 15, 0x9b090000ULL, 0xa000ULL};
constexpr MpssRegion kModemDtb = {"modem_dtb", 0x26, 0x9b000000ULL, 0x80000ULL};
static_assert(kModem.base + kModem.capacity == kModemDtb.base, "MPSS layout");

// The K80 loader hands XNU one contiguous DRAM window. Reject conflicts
// before allocating metadata. Exclusion alone does not imply VM ownership.
bool mpssOutsideKernelRam() {
    const uint64_t base = gPhysBase, size = gPhysSize;
    if (!size || size > UINT64_MAX - base) return false;
    const ZornMpss::Region regions[] = {
        ZornMpss::dsm[0], ZornMpss::dsm[1], ZornMpss::dsm[2],
        {kModem.base, kModem.capacity}, {kModemDtb.base, kModemDtb.capacity},
        {kIpaGsi.base, kIpaGsi.capacity}
    };
    for (const auto &r : regions) {
        if (base < r.start + r.length && r.start < base + size) {
            mpssLog("K80 MPSS RAM conflict at %llx\n", (unsigned long long)r.start);
            return false;
        }
    }
    return true;
}

// Called serially by the firmware owner. Never replay a partially accepted
// sequence. Probe only exercises the DMA layout and never invokes SCM.
enum class DsmOwner { Initial, Uncertain, Modem, Reclaimed };
DsmOwner gDsmOwner = DsmOwner::Initial;
DsmOwner gStorageOwner = DsmOwner::Initial;
int mpssDsm(bool submit, bool reclaim = false, bool storage = false) {
    using namespace ZornMpss;
    auto &owner = storage ? gStorageOwner : gDsmOwner;
    const unsigned entries = storage ? 1 : count;
    if ((reclaim && !submit) || scmPending || !mpssOutsideKernelRam() ||
        owner != (reclaim ? DsmOwner::Modem : DsmOwner::Initial)) return -16;
    const auto options = (IOOptionBits)kIODirectionInOut | (IOOptionBits)kIOMemoryPhysicallyContiguous;
    auto *buffer = IOBufferMemoryDescriptor::inTaskWithPhysicalMask(kernel_task,
        options, sizeof(Descriptor) * entries, 0xfffffffffffff000ULL);
    if (!buffer) return -12;
    if (buffer->prepare() != kIOReturnSuccess) {
        buffer->release();
        return -12;
    }
    auto *records = static_cast<Descriptor *>(buffer->getBytesNoCopy());
    IOByteCount length = 0;
    const uint64_t base = buffer->getPhysicalSegment(0, &length, kIOMemoryMapperNone);
    int rc = 0;
    if (!records || (reinterpret_cast<uintptr_t>(records) & 63) ||
        length < sizeof(Descriptor) * entries || base > UINT64_MAX - sizeof(Descriptor) * entries)
        rc = -12;
    for (unsigned i = 0; !rc && i < entries; ++i)
        if (!(storage ? encodeRmtfs(records[i], base, reclaim) :
                        encode(records[i], base + i * sizeof(Descriptor), i, reclaim))) rc = -22;
    if (!rc && submit) {
        owner = DsmOwner::Uncertain;
        cleanToPoc(records, sizeof(Descriptor) * entries);
        const uint32_t info = qcom_scm_args(7, QCOM_SCM_RO, QCOM_SCM_VAL, QCOM_SCM_RO)
                              | (QCOM_SCM_RO << 12);
        for (unsigned i = 0; i < entries; ++i) {
            const uint64_t pa = base + i * sizeof(Descriptor);
            const auto result = scmCall(qcom_scm_fn(0x0c, 0x16), info,
                pa + offsetof(Descriptor, memory), sizeof(Region), pa,
                pa + offsetof(Descriptor, extra));
            if (!scmOk(result)) {
                mpssLog("K80 MPSS DSM storage=%u stopped index=%u rc=%lld/%llu\n", unsigned(storage), i,
                      (long long)result.x0, (unsigned long long)result.x1);
                // Keep uncertain DMA ownership intact until reset.
                return -5;
            }
        }
        owner = reclaim ? DsmOwner::Reclaimed : DsmOwner::Modem;
    }
    buffer->complete();
    buffer->release();
    return rc;
}

int openPilImage(Image &image, const MpssRegion &region, unsigned &loads) {
    int rc = openImage(image, region.name);
    if (rc) {
        mpssLog("K80 MPSS pas=%u open-parse=%d\n", region.pas, rc);
        return rc;
    }
    const auto &mdt = image.mdt;
    loads = 0;
    for (unsigned i = 0; i < mdt.count; ++i) {
        if (!mdt.segment[i].load) continue;
        uint64_t offset = 0;
        rc = qcom_mdt_place(&mdt, i, region.base, region.capacity, &offset);
        if (rc) {
            mpssLog("K80 MPSS pas=%u place=%d segment=%u reloc=%u span=%llu capacity=%llu\n",
                    region.pas, rc, i, unsigned(mdt.relocatable),
                    (unsigned long long)qcom_mdt_span(&mdt), (unsigned long long)region.capacity);
            return rc;
        }
        ++loads;
    }
    const uint64_t bytes = qcom_mdt_metadata_size(&mdt);
    if (!loads || qcom_mdt_span(&mdt) > region.capacity || !bytes || bytes > region.capacity) {
        mpssLog("K80 MPSS pas=%u layout loads=%u span=%llu metadata=%llu capacity=%llu\n",
                region.pas, loads, (unsigned long long)qcom_mdt_span(&mdt),
                (unsigned long long)bytes, (unsigned long long)region.capacity);
        return -7;
    }
    return 0;
}

int prepareMpss(Image &image, const MpssRegion &region) {
    unsigned loads = 0;
    int rc = openPilImage(image, region, loads);
    if (rc) return rc;
    const auto &mdt = image.mdt;
    const uint64_t bytes = qcom_mdt_metadata_size(&mdt);
    uint64_t phys = 0;
    int low = 0;
#if ZORN_MPSS_HW_PATH
    // Only the paired FD excludes this 64 KiB range from its DXE heap.
    if (PE_parse_boot_argn("zm32", &low, sizeof(low)) && low == 1) {
        const auto dma = ZornMpss::metadataSlot(region.pas, bytes);
        if (!dma.length || !gPhysSize || gPhysBase < 0x100000000ULL) return -7;
        const uint64_t target = dma.start, slot = dma.length;
        rc = prepareMetadata(image, 0xfffffffffffff000ULL, phys);
        if (rc) return rc;
        if (!mapWindow(image.low, target, slot)) return -12;
        image.lowBytes = slot;
        const auto *src = static_cast<const uint8_t *>(image.meta->getBytesNoCopy());
        if (!hjfw26_write(image.low.va, slot, 0, nullptr, slot, true) ||
            !hjfw26_write(image.low.va, slot, 0, src, bytes, false)) return -5;
        for (uint64_t i = 0; i < bytes; ++i)
            if (image.low.va[i] != src[i]) return -5;
        image.lowPhys = target;
        mpssLog("K80 MPSS pas=%u dma32=1 loads=%u bytes=%llu\n", region.pas, loads,
                (unsigned long long)bytes);
        return 0;
    }
#endif
    rc = prepareMetadata(image, 0xfffff000ULL, phys);
    IOByteCount contiguous = 0;
    const uint64_t actual = rc ? 0 : image.meta->getPhysicalSegment(0, &contiguous, kIOMemoryMapperNone);
    if (rc || !phys || actual != phys || contiguous < bytes || phys > 0x100000000ULL - bytes) {
        mpssLog("K80 MPSS pas=%u dma=%d high=%u ramHigh=%u bytes=%llu contiguous=%llu\n",
                region.pas, rc, unsigned(phys >> 32), unsigned(uint64_t(gPhysBase) >> 32),
                (unsigned long long)bytes, (unsigned long long)contiguous);
        return rc ? rc : -7;
    }
    mpssLog("K80 MPSS pas=%u segments=%u loads=%u metadata=%llu\n",
          region.pas, mdt.count, loads, (unsigned long long)bytes);
    return 0;
}

int loadSegments(Image &image, uint64_t base, uint64_t size, const int *cancel = nullptr,
                 const char **failure = nullptr) {
    Window region = {};
#if ZORN_MPSS_HW_PATH
    const bool ipa = base == kIpaGsi.base && size == kIpaGsi.capacity;
    constexpr uint64_t split = 0x8000;
    static_assert(kIpaGsi.base+split == 0x9b098000ULL && kIpaGsi.capacity-split == 0x2000,"IPA/ZAP split");
    const bool paged = base == kModem.base && size == kModem.capacity;
    ZornMpss::CopyWindow window;
    auto write = [&](uint64_t at, const uint8_t *data, size_t bytes, bool zero) {
        if (ipa) {
            if (at > size || bytes > size-at) return -7;
            if (at < split) {
                const size_t n = bytes < split-at ? bytes : split-at;
                if (!hjfw26_write(region.va,split,at,data,n,zero)) return -7;
                at += n;
                bytes -= n;
                if (!zero) data += n;
            }
            if (bytes && !zorn26_ipa_tail_write(at-split,data,bytes,zero)) {
                if (failure) *failure = "ipa-tail";
                return -7;
            }
            return 0;
        }
        if (!paged) return hjfw26_write(region.va,size,at,data,bytes,zero) ? 0 : -7;
        return window.write(size,at,data,bytes,zero,[&](uint64_t offset, uint64_t length) {
            unmap(region);
            if (!mapWindow(region,base+offset,length,kIOMapWriteCombineCache) && failure)
                *failure = "window";
            return region.va;
        });
    };
#else
    const bool paged = false, ipa = false;
    const uint64_t split = size;
#endif
    if (!paged && !mapWindow(region,base,ipa ? split : size,kIOMapWriteCombineCache)) {
        if (failure) *failure = "map";
        unmap(region);
        return -12;
    }
    constexpr size_t kChunk = 256 * 1024;
    uint8_t *bounce = static_cast<uint8_t *>(IOMalloc(kChunk));
    if (!bounce && failure) *failure = "bounce";
    int rc = bounce ? 0 : -12;
    for (unsigned i = 0; !rc && i < image.mdt.count; ++i) {
        const QcomMdtSegment &s = image.mdt.segment[i];
        uint64_t at = 0;
        if (!s.load) continue;
        if (qcom_mdt_place(&image.mdt, i, base, size, &at)) {rc = -7; break;}
#if !ZORN_MPSS_HW_PATH
        uint8_t *to = const_cast<uint8_t *>(region.va) + at;
#endif
        for (uint64_t done = 0; !rc && done < s.file_size;) {
            const size_t n = s.file_size - done < kChunk ? (size_t)(s.file_size - done) : kChunk;
            if (cancel && (rc = __atomic_load_n(cancel, __ATOMIC_ACQUIRE))) break;
            if (houji_fw_read(image.file, s.file_offset + done, bounce, n)) {rc = -5; break;}
#if ZORN_MPSS_HW_PATH
            if ((rc = write(at+done,bounce,n,false))) break;
#else
            memcpy(to + done, bounce, n);
#endif
            done += n;
        }
#if ZORN_MPSS_HW_PATH
        for (uint64_t done = s.file_size; !rc && done < s.memory_size;) {
            if (cancel && (rc = __atomic_load_n(cancel, __ATOMIC_ACQUIRE))) break;
            const uint64_t left = s.memory_size - done;
            const size_t n = cancel && left > kChunk ? kChunk : (size_t)left;
            rc = write(at+done,nullptr,n,true);
            done += n;
        }
#else
        if (!rc && s.memory_size > s.file_size) bzero(to + s.file_size, (size_t)(s.memory_size - s.file_size));
#endif
    }
    __asm__ volatile("dsb sy" ::: "memory");
    if (bounce) IOFree(bounce, kChunk);
    unmap(region);
    return rc;
}

// ---- events ----
uint32_t gSlave;
bool gHandedOver;
void serviceSmp2p() {
    if (!gP2p.in) {
        uint32_t bytes=0;volatile uint8_t *in=item(kItemIn,&bytes);
        if (in && bytes>=QCOM_SMP2P_ITEM_BYTES) gP2p.in = reinterpret_cast<volatile uint32_t *>(in);
        else return;
    }
    uint32_t value = 0, changed = 0;
    if (qcom_smp2p_service(&gP2p, "slave-kernel", &value, &changed)) kickSmp2p();
    gSlave = value;
    native_adsp_stats[3] = (int32_t)value;
    if ((changed & value & kFatal)) readCrashReason();
    if ((value & kHandover) && !gHandedOver) {
        gHandedOver = true;
        // Defer dropping proxy votes to the main loop; never recurse into vote().
    }
}

void applyClients();
void pumpSends();
void serviceGlink() {
    if (!gGlinkStarted) return;
    if (!gGlink.rx.data) {
        uint32_t size = 0;
        if (volatile uint8_t *rx = item(kItemGlinkRx, &size)) qcom_glink_set_rx(&gGlink, rx, size);
    }
    qcom_glink_poll(&gGlink);
    pumpSends();
    uint32_t up = 0;
    for (unsigned i = 0; i < gClientCount; ++i) if (gClients[i].glink && gClients[i].glink->up) up |= 1u << i;
    native_adsp_stats[9] = (int32_t)gGlink.rx_messages;
    native_adsp_stats[10] = (int32_t)gGlink.tx_messages;
    native_adsp_stats[11] = (int32_t)(up | (uint32_t)gGlink.version_agreed << 14 | (uint32_t)gGlink.broken << 15);
    native_adsp_stats[12] = (int32_t)gGlink.unknown_opens;
    if (gGlink.unknown_opens && strncmp(native_adsp_text, "crash: ", 7)) note("open: ", gGlink.unknown_names);
    if (gGlink.version_agreed && native_adsp_stats[0] >= StReady && native_adsp_stats[0] < StGlink) stage(StGlink);
    if (up && native_adsp_stats[0] >= StGlink) stage(StChannel);
}
// Only the transport worker reads the modem edge. Probe has no outbound
// item and cannot acknowledge a restart.
QcomSmp2p gModemState;
int gModemIpa = -1;
uint32_t gModemSlave;
// pineapple_mpss_resource.crash_reason_smem. Only report a category:
// the remote string can contain device-specific information.
void modemFatalReason() {
    QcomSmemPartition global = {};
    uint32_t at = 0, size = 0;
    if (qcom_smem_partition(&gSmem, QCOM_SMEM_HOST_GLOBAL, QCOM_SMEM_HOST_GLOBAL, &global) ||
        qcom_smem_find(&gSmem, &global, 421, &at, &size) || !size || (at & 3) ||
        at >= kSmemSize || size > kSmemSize - at) {
        mpssLog("K80 MPSS fatal reason unavailable\n");
        return;
    }
    char text[256];
    unsigned n = 0;
    for (; n < size && n < sizeof(text)-1; ++n) {
        const char ch = char(rd(gSmemW, at + (n & ~3u)) >> ((n & 3u) * 8));
        if (!ch) break;
        text[n] = ch >= 'A' && ch <= 'Z' ? ch + ('a'-'A') : ch;
    }
    text[n] = 0;
    char source[40];
    ZornMpss::sourceName(text,source);
    constexpr const char *keys[] = {
        "rmtfs","rmts","efs","tftp","ssctl","sysmon","ipa","smp2p","watchdog",
        "ssm","secure","qsee","qmi","qrtr","glink","servreg","pdr","rfs","storage",
        "timeout","timed out","dog","task","init","rcinit","assert","smem",
        "dsm","smmu","clock","rpmh","aop","regulator","power","pmic","bus","rail",
        "rf","uim","sim","nv","file","fs_","memory","heap","malloc","exception",
        "signal","wait","failed","missing","not found","tms","auth","mutex","dsp",
        "remote","register","ready","connect","timer","transport","boot"
    };
    static_assert(sizeof(keys)/sizeof(keys[0]) <= 64, "fatal class mask");
    uint64_t mask = 0;
    for (unsigned i = 0; i < sizeof(keys)/sizeof(keys[0]); ++i)
        if (strnstr(text, keys[i], n)) mask |= 1ULL << i;
    if (mask & (1ULL<<6)) {
        constexpr const char *ipa[] = {
            "pipe","endpoint","ep_","gsi","aggr","event","ring","route",
            "status","filter","sram","alloc","_tx","_rx","cmd","channel",
            "resource","invalid","config","table","header","rule","_uc","qmap"
        };
        unsigned flags=0;
        for (unsigned i=0;i<sizeof(ipa)/sizeof(ipa[0]);++i)
            if (strnstr(text,ipa[i],n)) flags |= 1u<<i;
        mpssLog("K80 MPSS fatal IPA keywords=%x\n",flags);
    }
    mpssLog("K80 MPSS fatal source=%s classes=%llx empty=%u\n",
            source[0] ? source : "unknown",(unsigned long long)mask,unsigned(!n));
}

bool observeMpss() {
    HoujiSmemReader reader = {sparseWord, &gSmemW, (uint32_t)kSmemSize, 0, 8192, 0, 0};
    HoujiSmemPart part = {};
    int rc = houji_smem_partition_ro(&reader, 0, kMpssPid, &part);
    const uint16_t ids[] = {kMpssIn, kMpssOut, kItemGlinkDesc, kItemGlinkTx, kItemGlinkRx};
    uint32_t at[5] = {}, bytes[5] = {}, mask = 0;
    for (unsigned i = 0; !rc && i < 5; ++i) {
        rc = houji_smem_item_ro(&reader, &part, ids[i], &at[i], &bytes[i]);
        if (rc == HoujiSmemMissing) rc = 0;
        else if (!rc) mask |= 1u << i;
    }
    uint32_t slave = 0;
    bool valid = false;
    if (!rc && (mask & 1) && bytes[0] >= QCOM_SMP2P_ITEM_BYTES) {
        QcomSmp2p view = {};
        view.in = reinterpret_cast<volatile uint32_t *>(gSmemW.va + at[0]);
        view.remote_pid = kMpssPid;
        if (!qcom_smp2p_check_in(view.in, 0, kMpssPid)) {
            const int ipaIndex = qcom_smp2p_find_in(&view, "ipa");
            if (ipaIndex >= 0) {
                static uint32_t lastIpa;
                static bool seenIpa;
                const auto ipa = qcom_smp2p_in_value(&view, ipaIndex);
                if (!seenIpa || ipa != lastIpa)
                    mpssLog("K80 MPSS ipa smp2p=%x\n", ipa);
                if (gModemState.out && gModemIpa >= 0 &&
                    ZornMpss::answerIpaClock(ipa,qcom_smp2p_out_value(&gModemState,gModemIpa),
                        gIpaClockHeld,gCpuDdr.mode != Bandwidth::Off,gIccUncertain,
                        [](uint32_t bit) {
                            if (!qcom_smp2p_update(&gModemState,gModemIpa,bit,bit)) return false;
                            ring(kMpssClient,QCOM_IPCC_SIGNAL_SMP2P);
                            return true;
                        }))
                    mpssLog("K80 MPSS ipa clock reply=1\n");
                seenIpa = true;
                lastIpa = ipa;
            }
            int index = qcom_smp2p_find_in(&view, "slave-kernel");
            if (index >= 0) {
                slave = qcom_smp2p_in_value(&view, index);
                valid = true;
                if (gModemState.out) {
                    gModemState.in = view.in;
                    uint32_t changed = 0;
                    if (qcom_smp2p_service(&gModemState, "slave-kernel", &slave, &changed))
                        ring(kMpssClient, QCOM_IPCC_SIGNAL_SMP2P);
                    if ((slave & kFatal) && !(gModemSlave & kFatal)) modemFatalReason();
                    // Handover can pulse before READY. Preserve it for this boot.
                    gModemSlave = slave | (gModemSlave & (kFatal | kHandover));
                }
            }
        }
    }
    bool rings = !rc && (mask & 28) == 28 && bytes[2] >= 32;
    for (unsigned i = 0; rings && i < 4; ++i) {
        const uint32_t cursor = rd(gSmemW, at[2] + i * 4);
        const uint32_t size = bytes[3 + i / 2];
        rings = size >= 16 && !(size & 7) && cursor < size && !(cursor & 7);
    }
    // Suppress repeated traffic notifications when the link state is stable.
    static uint32_t lastFlags = ~0u, lastSlave;
    static int lastRc;
    const uint32_t flags = mask | (valid ? 32u : 0u) | (rings ? 64u : 0u);
    if (flags == lastFlags && slave == lastSlave && rc == lastRc) return valid;
    lastFlags = flags;
    lastSlave = slave;
    lastRc = rc;
    mpssLog("K80 MPSS smem=%d items=%x valid=%u slave=%x rings=%u tx=%u rx=%u\n",
          rc, mask, unsigned(valid), slave, unsigned(rings), bytes[3], bytes[4]);
    return valid;
}

#include "ZornMpssStorage.inc"
#include "ZornMpssQrtr.inc"

extern "C" int zorn_mpss_qrtr_bridge_server(uint32_t type, uint32_t service, uint32_t instance, uint32_t node, uint32_t port) {
    if (!ModemRouter::link || !ModemRouter::link->router.hello_received || ModemRouter::link->stopping) return -1;
    if (type != QCOM_QRTR_NEW_SERVER && type != QCOM_QRTR_DEL_SERVER) return -1;
    uint8_t pkt[52];
    const uint32_t hdr[8] = {
        1u, type, ModemRouter::link->router.local_node, QCOM_QRTR_PORT_CTRL,
        0u, 20u, ModemRouter::link->router.remote_node, QCOM_QRTR_PORT_CTRL
    };
    const uint32_t body[5] = { type, service, instance, node, port };
    for (unsigned i = 0; i < 8u; ++i) {
        pkt[i * 4u + 0u] = uint8_t(hdr[i]);
        pkt[i * 4u + 1u] = uint8_t(hdr[i] >> 8);
        pkt[i * 4u + 2u] = uint8_t(hdr[i] >> 16);
        pkt[i * 4u + 3u] = uint8_t(hdr[i] >> 24);
    }
    for (unsigned i = 0; i < 5u; ++i) {
        const unsigned o = QCOM_QRTR_HEADER + i * 4u;
        pkt[o + 0u] = uint8_t(body[i]);
        pkt[o + 1u] = uint8_t(body[i] >> 8);
        pkt[o + 2u] = uint8_t(body[i] >> 16);
        pkt[o + 3u] = uint8_t(body[i] >> 24);
    }
    return ModemRouter::queuePacket(ModemRouter::link, pkt, sizeof pkt);
}

extern "C" int zorn_mpss_qrtr_bridge_pkt(const uint8_t *pkt, uint32_t len) {
    if (!ModemRouter::link || !ModemRouter::link->router.hello_received || ModemRouter::link->stopping) return -1;
    if (!pkt || len < QCOM_QRTR_HEADER) return -1;
    if (ModemRouter::word(pkt + 24u) != ModemRouter::link->router.remote_node) return -1;
    return ModemRouter::queuePacket(ModemRouter::link, pkt, len);
}

void service(uint32_t bits) {
    if (gMpssProbe && (bits & (kEvModemState | kEvModemGlink))) observeMpss();
    if (ModemRouter::link) ModemRouter::service();
    if (bits & kEvAop) qcom_qmp_step(&gQmp);
    if (bits & (kEvSmp2p | kEvGlink)) serviceSmp2p();
    if (bits & (kEvGlink | kEvSend)) {applyClients(); serviceGlink();}
    static uint32_t lastAdspUnknown = 0u, adspUnknownLogs = 0u;
    if (gGlink.unknown_opens != lastAdspUnknown) {
        lastAdspUnknown = gGlink.unknown_opens;
        if (adspUnknownLogs < 4u) {
            ++adspUnknownLogs;
            voiceLog("K80 ADSP glink unknown=%u names=%s\n", gGlink.unknown_opens, gGlink.unknown_names);
        }
    }
    static uint32_t lastMpssUnknown = 0u, mpssUnknownLogs = 0u;
    if (ModemRouter::link && ModemRouter::link->glink.unknown_opens != lastMpssUnknown) {
        lastMpssUnknown = ModemRouter::link->glink.unknown_opens;
        if (mpssUnknownLogs < 4u) {
            ++mpssUnknownLogs;
            voiceLog("K80 QRTR mpss glink unknown=%u names=%s\n",
                     ModemRouter::link->glink.unknown_opens, ModemRouter::link->glink.unknown_names);
        }
    }
}
// Runs events until done() holds or ms pass; returns done().
template <typename F> bool waitUntil(uint32_t ms, F done) {
    uint64_t deadline;
    clock_interval_to_deadline(ms, kMillisecondScale, &deadline);
    while (!done()) {
        const uint64_t now = mach_absolute_time();
        if (now >= deadline) return done();
        uint64_t left = 0;
        absolutetime_to_nanoseconds(deadline - now, &left);
        service(waitEvents((uint32_t)(left / 1000000) + 1));
    }
    return true;
}

// ---- client glue (DSP thread side) ----
void clientState(void *context, QcomGlinkChannel *, int up) {
    HoujiAdspChannel *c = static_cast<HoujiAdspChannel *>(context);
    IOLockLock(gClientLock);c->online=up!=0;c->head=c->count=0;IOLockUnlock(gClientLock);
    if (c->client.state) c->client.state(c->context, up);
}
void clientReceive(void *context, QcomGlinkChannel *, const uint8_t *data, uint32_t length) {
    HoujiAdspChannel *c = static_cast<HoujiAdspChannel *>(context);
    if (c->client.receive) c->client.receive(c->context, data, length);
}
void applyClients() {
    if (!gGlinkStarted) return;
    const QcomGlinkClient glue = {clientState, clientReceive};
    IOLockLock(gClientLock);
    for (unsigned i = 0; i < gClientCount; ++i) {
        HoujiAdspChannel &c = gClients[i];
        if (!c.glink) c.glink = qcom_glink_channel(&gGlink, c.name, c.intent_size, c.intent_count, c.storage, &glue, &c, c.initiator);
    }
    IOLockUnlock(gClientLock);
}
void pumpSends() {
    for (unsigned i = 0; i < gClientCount; ++i) {
        HoujiAdspChannel &c = gClients[i];
        if (!c.glink || !c.glink->up) continue;
        for (;;) {
            IOLockLock(gClientLock);
            if (!c.count) {IOLockUnlock(gClientLock); break;}
            Message *m = &c.queue[c.head];
            IOLockUnlock(gClientLock);
            // Only this thread takes messages off the queue, so m stays valid while the lock is dropped for the send.
            const int rc = qcom_glink_send(&gGlink, c.glink, m->data, m->length);

            if (rc != QcomGlinkOk) break;
            IOLockLock(gClientLock);
            c.head = (c.head + 1) % kQueue;
            c.count--;
            IOLockUnlock(gClientLock);
        }
    }
}

// ---- the bring-up ----
bool gIrq;
bool attachIrqs() {
    int rc=houji_spi_attach(32+kSpiIpcc,0,ipccIrq,nullptr,nullptr,nullptr);
    if(rc){fail(StDoorbells,rc);return false;}
    // Only check TCS 1 (Wi-Fi uses TCS 0 without clearing its irq_status bit).
    if(rd(gRsc,kRscTcs+gLayout.irq_status)&rd(gRsc,kRscTcs)&(1u<<1)) {
        gRscPolling = true;
        IOLog("ZORN ADSP: TCS1 irq pending, using polled RSC TCS2\n");
    } else {
        rc=houji_spi_attach(32+kSpiRsc,0,rscIrq,nullptr,nullptr,nullptr);
        if(rc == HoujiSpiBusy) {
            gRscPolling = true;
            IOLog("ZORN ADSP: INTID 37 busy, using polled RSC TCS2\n");
        } else if(rc) {
            fail(StDoorbells,rc);return false;
        }
    }
    const uint32_t enable[]={qcom_ipcc_id(QCOM_IPCC_CLIENT_LPASS,QCOM_IPCC_SIGNAL_SMP2P),
      qcom_ipcc_id(QCOM_IPCC_CLIENT_LPASS,QCOM_IPCC_SIGNAL_GLINK_QMP),
      qcom_ipcc_id(QCOM_IPCC_CLIENT_AOP,QCOM_IPCC_SIGNAL_GLINK_QMP)};
    for(uint32_t id:enable)wr(gIpcc,QCOM_IPCC_RECV_ENABLE,id);
    if (gMpssProbe) {
        wr(gIpcc, QCOM_IPCC_RECV_ENABLE, qcom_ipcc_id(kMpssClient, QCOM_IPCC_SIGNAL_SMP2P));
        wr(gIpcc, QCOM_IPCC_RECV_ENABLE, qcom_ipcc_id(kMpssClient, QCOM_IPCC_SIGNAL_GLINK_QMP));
        observeMpss();
        previewMpssPower();
    }
    gIrq=true;return true;
}

int openFirmware(Image &dtb,Image &adsp) {
    int rc=openImage(dtb,"adsp_dtb");if(!rc)rc=openImage(adsp,"adsp");
    if(!rc && (qcom_mdt_span(&dtb.mdt)>kDtbSize || qcom_mdt_span(&adsp.mdt)>kAdspSize))rc=-7;
    return rc;
}

bool start() {
    Image &dtb=gDtbImage,&adsp=gAdspImage;
    int rc=openFirmware(dtb,adsp);
    if(rc){fail(StFirmware,rc);release(dtb);release(adsp);return false;}
    native_adsp_stats[7] = (int32_t)(adsp.size >> 10);
    stage(StFirmware);
    if (native_adsp_stats[3] > 0) {fail(StFirmware, -114); release(dtb); release(adsp); return false;}  // running already: left alone

    // Our SMP2P item, before the DSP starts (it looks for it at boot).
    if ((rc = allocItem(kItemOut, QCOM_SMP2P_ITEM_BYTES))) {fail(StSmp2p, rc); release(dtb); release(adsp); return false;}
    if((rc=allocItem(kItemGlinkDesc,32)) || (rc=allocItem(kItemGlinkTx,kGlinkFifo))){fail(StSmp2p,rc);return false;}
    qcom_smp2p_init_out(&gP2p, reinterpret_cast<volatile uint32_t *>(item(kItemOut, nullptr)), 0, kRemotePid);
    gStopEntry = qcom_smp2p_add_entry(&gP2p, "master-kernel");
    if(gStopEntry<0){fail(StSmp2p,gStopEntry);return false;}
    stage(StSmp2p);
    if (!attachIrqs()) {release(dtb); release(adsp); return false;}
    kickSmp2p();
    stage(StDoorbells);

    qcom_qmp_init(&gQmp, reinterpret_cast<volatile uint32_t *>(gAoss.va), 0x400, kickAop, nullptr);
    for (int phase = 0; phase < 4 && qcom_qmp_step(&gQmp) > 0 && gQmp.state != QcomQmpOpen; ++phase)
        waitUntil(1000, [] {return qcom_qmp_step(&gQmp) == QcomQmpOpen || gQmp.state < 0;});
    native_adsp_stats[5] = (native_adsp_stats[5] & ~0xff) | (gQmp.state & 0xff);
    if (gQmp.state != QcomQmpOpen) {fail(StLoadState, gQmp.state); release(dtb); release(adsp); return false;}
    if(qcom_qmp_send(&gQmp, "{class: image, res: load_state, name: adsp, val: on}")!=QcomQmpSending){fail(StLoadState,-16);return false;}
    if (!waitUntil(1000, [] {return qcom_qmp_step(&gQmp) == QcomQmpOpen;})) {
        // A timeout does not establish mailbox ownership: leave it intact.
        fail(StLoadState, -60); release(dtb); release(adsp); return false;
    }
    stage(StLoadState);

    uint32_t lcx=0,lmx=0;
    if(!readResources() || qcom_rpmh_level_index(&gLcx,0xffffffffu,&lcx) ||
       qcom_rpmh_level_index(&gLmx,0xffffffffu,&lmx)) {
        fail(StRails,-2);release(dtb);release(adsp);return false;
    }
    if ((rc = vote(lcx, lmx))) {fail(StRails, rc); release(dtb); release(adsp); return false;}
    stage(StRails);

    // The DSP's devicetree image first, as its own authenticated image, then the DSP image.
    if ((rc = authenticateHeader(dtb, kPasDtb, kDtbBase)) || (rc = loadSegments(dtb, kDtbBase, kDtbSize)) ||
        (rc = scmOk(scm(QCOM_SCM_PAS_AUTH_AND_RESET, qcom_scm_args(1, 0, 0, 0), kPasDtb, 0, 0)) ? 0 : -3)) {
        fail(StDtb, rc); release(dtb); release(adsp); return false;
    }
    stage(StDtb);
    if ((rc = authenticateHeader(adsp, kPasAdsp, kAdspBase)) || (rc = loadSegments(adsp, kAdspBase, kAdspSize))) {
        fail(StLoaded, rc); release(dtb); release(adsp); return false;
    }
    stage(StLoaded);
    const uint64_t began = mach_absolute_time();
    if (!scmOk(scm(QCOM_SCM_PAS_AUTH_AND_RESET, qcom_scm_args(1, 0, 0, 0), kPasAdsp, 0, 0))) {
        fail(StStarted, -3); release(dtb); release(adsp); return false;
    }
    stage(StStarted);
    const bool ready = waitUntil(5000, [] {return (gSlave & (kReady | kFatal)) != 0;});
    uint64_t ns = 0;
    absolutetime_to_nanoseconds(mach_absolute_time() - began, &ns);
    native_adsp_stats[8] = (int32_t)(ns / 1000000);
    release(dtb);
    release(adsp);  // PAS metadata remains retained until reset
    if (!ready || (gSlave & kFatal)) {
        readCrashReason();
        fail(StReady, ready ? -5 : -60);
        return false;
    }
    stage(StReady);
    return true;
}

bool startGlink() {
    int rc = 0; // Both AP-owned items were allocated before DSP startup.
    uint32_t size = 0;
    volatile uint8_t *desc = item(kItemGlinkDesc, nullptr), *txf = item(kItemGlinkTx, &size);
    if (rc || !desc || !txf || size<kGlinkFifo) {fail(StGlink, rc ? rc : -2); return false;}
    volatile uint32_t *d = reinterpret_cast<volatile uint32_t *>(desc);
    // Descriptor words: our FIFO's tail and head, then the DSP's FIFO's tail and head.
    const QcomGlinkFifo tx = {&d[1], &d[0], txf, size}, rx = {&d[3], &d[2], nullptr, 0};
    qcom_glink_init(&gGlink, tx, rx, kickGlink, nullptr);
    gGlinkStarted = true;
    applyClients();
    serviceGlink();
    return true;
}

#include "ZornMpssBoot.inc"
#ifdef ZORN_SENSORS27
#include "ZornSensorDma.inc"
#endif

void adspWorker() {
    if(!mapWindow(gSmemW,kSmem,kSmemSize) || !mapWindow(gMutex,kMutex,0x1000) ||
       !mapWindow(gIpcc,kIpcc,0x1000) || !mapWindow(gAoss,kAoss,0x1000) || !mapWindow(gRsc,kRscDrv,0x10000)) {
        fail(StMapped,-12);return;
    }
    gSmem={gSmemW.va,(uint32_t)kSmemSize};gLayout=qcom_rsc_layout(rd(gRsc,0));
    int bootModem = 0;
    const bool boot = !gMpssProbe &&
        PE_parse_boot_argn("zorn_mpss_boot", &bootModem, sizeof(bootModem)) &&
        bootModem == 1 && mpssOutsideKernelRam();
    if (boot) gMpssProbe = true;
    if (gMpssProbe) observeMpss();
#ifdef ZORN_SENSORS27
    unsigned enabled = 0;
    const bool sensors = PE_parse_boot_argn("sensors", &enabled, sizeof(enabled)) && enabled == 1;
    if (sensors) zorn_rpc_register();
    uint64_t retry = 0;
#endif
    stage(StMapped);survey();stage(StSurveyed);
    if(!(native_adsp_stats[4]&(1<<8)) || !start() || !startGlink())return;
    if (boot) bootMpss();
#ifdef ZORN_SENSORS27
    if (sensors) SensorDma::start();
#endif
    for(;;) {
#ifdef ZORN_SENSORS27
        if (sensors && mach_absolute_time() >= retry) {
            if (retry) zorn_sns_retry();
            if (__atomic_exchange_n(&SensorDma::fault, 0u, __ATOMIC_ACQ_REL))
                printf("[ZORN27] fastrpc: SMMU fault\n");
            clock_interval_to_deadline(3000, kMillisecondScale, &retry);
        }
#endif
        if((gSlave&kFatal) || gGlink.broken) {
            for(unsigned i=0;i<gClientCount;i++)clientState(&gClients[i],gClients[i].glink,0);
            fail(StChannel,-5);return;
        }
        serviceModemStop();
#ifdef ZORN_MPSS_IPA_TABLES
        if (ModemRouter::link && !ModemRouter::link->stopping && !ModemRouter::link->glink.broken &&
            !(gModemSlave & kFatal))
            IpaOwner::servicePackets(*ModemRouter::link);
        else if (ZornPdp::device) ZornPdp::stop();
#endif
        if (gAwaitModemHandover && (gModemSlave & (kHandover | kFatal)) == kHandover) {
            if (setModemBandwidth(afterHandover()) != -16 || gIccUncertain ||
                ++gHandoverAttempts >= 3) gAwaitModemHandover = false;
        }
        // Keep lcx/lmx/xo proxy votes held on K80 so LPASS/ADSP stays awake while idle.
        bool pending=false;IOLockLock(gClientLock);
        for(unsigned i=0;i<gClientCount;i++)pending|=gClients[i].count!=0;
        IOLockUnlock(gClientLock);
        unsigned waitMs=pending ? 10u : 50u;
#ifdef ZORN_MPSS_IPA_TABLES
        if (ZornPdp::device && ZornPdp::systemData) waitMs=5;
#endif
        const uint32_t ev = waitEvents(waitMs);
        service(ev ? (ev | (pending ? kEvSend : 0u)) : (kEvGlink | kEvSend));
    }
}
}  // namespace

extern "C" void zorn_mpss_preflight(void) {
    if (!mpssOutsideKernelRam()) {
        mpssLog("K80 MPSS preflight invalid RAM layout\n");
        return;
    }
    gMpssProbe = true;
    const int dsm = mpssDsm(false);
    // Validate the same simultaneous slot layout as the cold boot.
    Image *images = static_cast<Image *>(IOMalloc(3 * sizeof(Image)));
    if (!images) {
        mpssLog("K80 MPSS preflight allocation failed\n");
        return;
    }
    bzero(images, 3 * sizeof(Image));
    const int dtb = prepareMpss(images[0], kModemDtb);
    const int modem = prepareMpss(images[1], kModem);
    int low = 0;
    unsigned loads = 0;
    const bool staged = PE_parse_boot_argn("zm32", &low, sizeof(low)) && low == 1;
    const int ipa = staged ? prepareMpss(images[2], kIpaGsi) : openPilImage(images[2], kIpaGsi, loads);
    mpssLog("K80 MPSS ipa pas=%u layout=%d staged=%u span=%llu metadata=%llu\n",
            kIpaGsi.pas, ipa, unsigned(staged && !ipa),
            ipa ? 0ULL : (unsigned long long)qcom_mdt_span(&images[2].mdt),
            ipa ? 0ULL : (unsigned long long)qcom_mdt_metadata_size(&images[2].mdt));
    for (unsigned i = 0; i < 3; ++i) release(images[i]);
    IOFree(images, 3 * sizeof(Image));
    mpssLog("K80 MPSS preflight dtb=%d modem=%d dsm=%d\n", dtb, modem, dsm);
}

extern "C" HoujiAdspChannel *houji_adsp_channel(const char *name, uint32_t intent_size, uint32_t intent_count, int initiator,
                                                const HoujiAdspClient *client, void *context) {
    if (!gClientLock || !name || !client || !intent_size || intent_size>4096 || strlen(name)>=QCOM_GLINK_NAME || !intent_count || intent_count > QCOM_GLINK_MAX_LOCAL_INTENTS) return nullptr;
    uint8_t *storage = static_cast<uint8_t *>(IOMalloc((vm_size_t)intent_size * intent_count));
    Message *queue = static_cast<Message *>(IOMalloc(sizeof(Message) * kQueue));
    IOLockLock(gClientLock);
    HoujiAdspChannel *c = gClientCount < kClients && storage && queue ? &gClients[gClientCount] : nullptr;
    if (c) {
        bzero(c, sizeof *c);
        strlcpy(c->name, name, sizeof c->name);
        c->intent_size = intent_size; c->intent_count = intent_count; c->initiator = initiator;
        c->client = *client; c->context = context; c->storage = storage; c->queue = queue;
        __atomic_store_n(&gClientCount, gClientCount + 1, __ATOMIC_RELEASE);
    }
    IOLockUnlock(gClientLock);
    if (!c) {
        if (storage) IOFree(storage, (vm_size_t)intent_size * intent_count);
        if (queue) IOFree(queue, sizeof(Message) * kQueue);
        return nullptr;
    }
    wake(kEvSend);
    return c;
}

extern "C" int houji_adsp_send(HoujiAdspChannel *c, const void *data, uint32_t length) {
    if (!c || !data || !length) return -2;
    if (length > HOUJI_ADSP_MAX_MESSAGE) return -1;
    IOLockLock(gClientLock);
    if (!c->online || c->count == kQueue) {IOLockUnlock(gClientLock); return -1;}
    Message &m = c->queue[(c->head + c->count) % kQueue];
    memcpy(m.data, data, length);
    m.length = length;
    c->count++;
    IOLockUnlock(gClientLock);
    wake(kEvSend);
    return 0;
}

extern "C" void houji_adsp_kick_poll(void) {
    wake(kEvGlink | kEvSend);
}

extern "C" void houji_adsp_glink_fifo(uint32_t out[4]) {
    out[0] = (gGlinkStarted && gGlink.tx.head) ? *gGlink.tx.head : 0u;
    out[1] = (gGlinkStarted && gGlink.tx.tail) ? *gGlink.tx.tail : 0u;
    out[2] = (gGlinkStarted && gGlink.rx.head) ? *gGlink.rx.head : 0u;
    out[3] = (gGlinkStarted && gGlink.rx.tail) ? *gGlink.rx.tail : 0u;
}

extern "C" void houji_adsp_read_crash(void) {
    if (gSmemW.va) readCrashReason();
}

#ifdef ZORN_QCOM_BASEBAND
extern "C" void zorn_mpss_log_line(const char *line) {
    if (!line || !line[0]) return;
    const size_t n = strlen(line);
    const bool prio = isPriorityVoiceLine(line);
    if (n <= 130) {
        if (prio) voiceLog("%s\n", line);
        else mpssLog("%s\n", line);
    } else if (prio) {
        voiceLog("%.130s\n", line);
        voiceLog("  %s\n", line + 130);
    } else {
        mpssLog("%.130s\n", line);
        mpssLog("  %s\n", line + 130);
    }
}

extern "C" void coachz_modem_data_receiver(void (*cb)(uint32_t, const uint8_t *, uint32_t, uint32_t)) {
#ifdef ZORN_MPSS_IPA_TABLES
    IpaOwner::ccReceiver = cb;
#else
    (void)cb;
#endif
}

extern "C" int coachz_modem_data_send(uint32_t mux, const uint8_t *ip, uint32_t length) {
#ifdef ZORN_MPSS_IPA_TABLES
    return IpaOwner::ccDataSend(mux, ip, length);
#else
    (void)mux; (void)ip; (void)length;
    return -ENETDOWN;
#endif
}

extern "C" void coachz_modem_data_kick(void) {
    wake(kEvGlink | kEvSend);
}

#endif

extern "C" void houji_adsp_run(void) {
    if(native_adsp_stats[0])return;
    gClientLock=IOLockAlloc();if(!gClientLock){fail(StMapped,-12);return;}
    houji_qrtr_start();houji_battery_start();zorn_audio_register_adsp_channel();adspWorker();
    // No clients may use a failed generation. The registered IRQ contexts and
    // any PAS-referenced memory stay alive until this temporary boot resets.
    for(unsigned i=0;i<gClientCount;i++)clientState(&gClients[i],gClients[i].glink,0);
}
