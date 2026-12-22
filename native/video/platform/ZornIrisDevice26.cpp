/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/* Redmi K80 (zorn, SM8650-AB) VPU33 platform owner for QcomIris + VideoToolbox paravirtualization.
 * Adapts UniXNU-sheng VideoProbe.cpp / VideoToolboxProbe.cpp to SM8650 (VPU33, 8 MiB 0x9bb00000 carveout,
 * VIDEOCC PLL0 + MVS0/MVS0C, APPS SMMU 0x15000000, GICv3 SPI 174 = intid 206, PAS 9, NativeAdreno WC metadata). */
#include <IOKit/IOLib.h>
#include <IOKit/IODeviceMemory.h>
#include <IOKit/IOBufferMemoryDescriptor.h>
#include <kern/thread.h>
#include <kern/clock.h>
#include <mach/task.h>
#include <pexpert/pexpert.h>
#include <stdarg.h>
#include <sys/errno.h>
#include "NativeAdrenoMemory.h"
#include "QcomIrisDevice.h"
#include "ZornGicSpiObservation26.h"
extern "C" {
#include "QcomMdt.h"
#include "QcomRpmh.h"
#include "QcomScm.h"
#include "Sm8650AppsSmmu.h"
#include "Sm8650VideoCc.h"
#include "ArmSmmu4KLive.h"
#include "QcomIrisMmu.h"

kern_return_t gic_v3_spi_attach_masked(uint32_t intid, bool edge, void (*handler)(void *, uint32_t), void *context);
kern_return_t gic_v3_spi_set_enabled_checked(uint32_t intid, void *context, bool enabled);
processor_t thread_bind(processor_t);
processor_t cpu_to_processor(int cpu);
int ml_get_boot_cpu_number(void);
int vt_paravirt_attach(void);
bool zorn_apps_config_begin(void) __attribute__((weak_import));
void zorn_apps_config_end(void) __attribute__((weak_import));
bool zorn_tcs2_acquire(void) __attribute__((weak_import));
void zorn_tcs2_release(bool idle) __attribute__((weak_import));
void zorn_wifi_log_push(const char *line) __attribute__((weak_import));

extern const uint8_t zorn_iris_fw_start[];
extern const uint8_t zorn_iris_fw_end[];

/* [0] stage (1=Mapped..6=Ready, negative=failed step), [1] err, [2] bank|asid<<8|bits<<24, [3] irqs, [4] irqPasses,
 * [5] core.state, [6] core.last_error, [7] recoveries, [8] suspends, [9] resumes, [10] fw_rc, [11] videocc step|val<<8,
 * [12] scm x0, [13] scm x1, [14] rpmh mask (0=mmcx,1=mxc,2=MM1), [15] mmu status, [16] iova 4K pages, [17] live bufs,
 * [18] self-init rc (1=ok, <0 fail), [19] vpu ctrl status. */
volatile int32_t zorn_iris_stats[24];
char zorn_iris_fw_version[128];
volatile uint32_t zorn_vtpv_stats[4];
}
#include "../../../drivers/ZornAudio/ZornTcs2.h"


namespace {
constexpr uint64_t kVpu = QCOM_IRIS_BASE;
constexpr uint64_t kVpuSize = QCOM_IRIS_SIZE;
constexpr uint64_t kRsc = 0x17a20000ULL;
constexpr uint64_t kCmdDb = 0x81c60000ULL;
constexpr uint64_t kCmdDbSize = 0x20000ULL;
constexpr uint64_t kCarveout = 0x9bb00000ULL;
constexpr uint64_t kCarveoutSize = 0x800000ULL;   /* SM8650: 8 MiB reserved video firmware window */
constexpr uint32_t kIntid = 32u + QCOM_IRIS_SPI;  /* SPI 174 -> GIC intid 206 */
constexpr uint32_t kMvs0Hz = 1440000000u;         /* SM8650 VDD_NOMINAL MVS0 PLL0 frequency */
constexpr uint32_t kRscTcs = 0xd00u;
constexpr uint32_t kLevelNominal = 256u;          /* RPMH_REGULATOR_LEVEL_NOM */
constexpr uint16_t kSids[2] = {0x1940u, 0x1947u};
constexpr unsigned kPollBudget = 1000u;
constexpr uint32_t kSvcBoot = 0x01u, kBootSetRemoteState = 0x0au, kSvcMp = 0x0cu, kMpVideoVar = 0x08u;

enum Stage { StMapped = 1, StDomain, StQueues, StInterrupt, StThreads, StReady };

void dlog(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
void dlog(const char *fmt, ...)
{
    if (!zorn_wifi_log_push) return;
    char buf[156];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    zorn_wifi_log_push(buf);
}

struct Window {
    IOMemoryMap *map;
    volatile uint8_t *va;
    uint64_t size;
};

bool mapWindow(Window &w, uint64_t base, uint64_t size, IOOptionBits cache = kIOMapInhibitCache)
{
    IODeviceMemory *memory = IODeviceMemory::withRange(base, size);
    w.map = memory ? memory->map(kIOMapAnywhere | cache) : nullptr;
    if (memory) memory->release();
    w.va = w.map ? reinterpret_cast<volatile uint8_t *>(w.map->getVirtualAddress()) : nullptr;
    w.size = size;
    return w.va != nullptr;
}

void unmapWindow(Window &w)
{
    if (w.map) {
        w.map->unmap();
        w.map->release();
    }
    w = {};
}

void barrier() { __asm__ volatile("dsb sy" ::: "memory"); }
uint32_t rd(const Window &w, uint64_t at) { return *reinterpret_cast<volatile uint32_t *>(w.va + at); }
void wr(const Window &w, uint64_t at, uint32_t value)
{
    *reinterpret_cast<volatile uint32_t *>(w.va + at) = value;
    barrier();
}

uint64_t nowMs()
{
    uint64_t ns = 0;
    absolutetime_to_nanoseconds(mach_absolute_time(), &ns);
    return ns / 1000000ULL;
}

void cleanToPoc(const volatile void *start, size_t length)
{
    uint64_t ctr = 0;
    __asm__ volatile("mrs %0, ctr_el0" : "=r"(ctr));
    const uintptr_t line = static_cast<uintptr_t>(4) << ((ctr >> 16) & 15u);
    const uintptr_t begin = reinterpret_cast<uintptr_t>(start) & ~(line - 1u);
    const uintptr_t end = reinterpret_cast<uintptr_t>(start) + length;
    for (uintptr_t a = begin; a < end; a += line)
        __asm__ volatile("dc civac, %0" :: "r"(a) : "memory");
    barrier();
}

void failStage(int step, int error)
{
    zorn_iris_stats[1] = error;
    zorn_iris_stats[0] = -step;
    dlog("IRISDBG fail step=%d err=%d", step, error);
}

struct TablePages {
    struct Page {
        uint64_t physical;
        volatile uint64_t *mapping;
        IOBufferMemoryDescriptor *memory;
    };
    Page *pages = nullptr;
    size_t count = 0, capacity = 0;
    uint64_t limit = 0;
    ArmSmmu4KTablePages provider = {};

    size_t lowerBound(uint64_t physical) const
    {
        size_t low = 0, high = count;
        while (low < high) {
            const size_t mid = low + (high - low) / 2;
            if (pages[mid].physical < physical) low = mid + 1;
            else high = mid;
        }
        return low;
    }

    static int allocate(void *cookie, uint64_t *physical, volatile uint64_t **mapping)
    {
        auto *self = static_cast<TablePages *>(cookie);
        if (self->count == self->capacity) {
            const size_t size = self->capacity ? self->capacity * 2 : 64;
            Page *made = IONewData(Page, size);
            if (!made) return 1;
            if (self->count) memcpy(made, self->pages, sizeof(Page) * self->count);
            if (self->pages) IODeleteData(self->pages, Page, self->capacity);
            self->pages = made;
            self->capacity = size;
        }
        const uint64_t allocBytes = page_size > 4096 ? page_size : 4096;
        IOBufferMemoryDescriptor *page = IOBufferMemoryDescriptor::inTaskWithPhysicalMask(
            kernel_task, (IOOptionBits)kIODirectionInOut | (IOOptionBits)kIOMemoryPhysicallyContiguous,
            allocBytes, (self->limit - 1) & ~UINT64_C(4095));
        if (!page) return 1;
        if (page->prepare() != kIOReturnSuccess) { page->release(); return 1; }
        IOByteCount length = 0;
        const addr64_t at = page->getPhysicalSegment(0, &length, kIOMemoryMapperNone);
        void *virt = page->getBytesNoCopy();
        if (!at || (at & 4095) || at >= self->limit || length < 4096 || !virt) {
            page->complete();
            page->release();
            return 1;
        }
        memset(virt, 0, allocBytes);
        cleanToPoc(virt, allocBytes);
        const size_t i = self->lowerBound(at);
        memmove(self->pages + i + 1, self->pages + i, sizeof(Page) * (self->count - i));
        self->pages[i] = {at, static_cast<volatile uint64_t *>(virt), page};
        ++self->count;
        *physical = at;
        *mapping = static_cast<volatile uint64_t *>(virt);
        return 0;
    }

    static volatile uint64_t *find(void *cookie, uint64_t physical)
    {
        auto *self = static_cast<TablePages *>(cookie);
        const size_t i = self->lowerBound(physical);
        return i < self->count && self->pages[i].physical == physical ? self->pages[i].mapping : nullptr;
    }

    static int overlaps(void *cookie, uint64_t physical, uint64_t bytes)
    {
        auto *self = static_cast<TablePages *>(cookie);
        if (!bytes || !self->count) return 0;
        const uint64_t pageSpan = page_size > 4096 ? page_size : 4096;
        const size_t i = self->lowerBound(physical > (pageSpan - 1) ? physical - (pageSpan - 1) : 0);
        return i < self->count && self->pages[i].physical < physical + bytes;
    }
};

int publishTable(void *, volatile uint64_t *page, size_t bytes)
{
    cleanToPoc(page, bytes);
    return 0;
}

struct Video {
    Window vpu, gcc, videocc, smmu, rsc;
    IOLock *lock;
    struct qcom_iris_core core;
    struct qcom_iris_vpu_io vpuIo;
    struct sm8650_video_cc_io ccIo;
    struct sm8650_video_cc_state cc;
    struct sm8650_apps_smmu_domain domain;
    struct qcom_iris_mmu mmu;
    TablePages tables;
    QcomIrisBuffer uc;
    bool voted, ready, initSignalled;
    IOSimpleLock *irqLock;
    unsigned irqDepth;
    volatile uint32_t irqPending;
    uint64_t suspendAt, recoveryAt;
    uint32_t workPending;
} v;

uint32_t vpuRead(void *, uint32_t offset) { return rd(v.vpu, offset); }
void vpuWrite(void *, uint32_t offset, uint32_t value) { wr(v.vpu, offset, value); }
void delayUs(void *, unsigned us) { IODelay(us); }
uint32_t ccRead(void *, enum sm8650_video_cc_window w, uint32_t offset) { return rd(w == Sm8650VideoGcc ? v.gcc : v.videocc, offset); }
void ccWrite(void *, enum sm8650_video_cc_window w, uint32_t offset, uint32_t value) { wr(w == Sm8650VideoGcc ? v.gcc : v.videocc, offset, value); }
uint32_t smmuRead(void *, uint32_t offset) { return rd(v.smmu, offset); }
void smmuWrite(void *, uint32_t offset, uint32_t value) { wr(v.smmu, offset, value); }

int kitRead32(void *, size_t at, uint32_t *value) { if (at + 4 > v.smmu.size) return 1; *value = rd(v.smmu, at); return 0; }
int kitRead64(void *, size_t at, uint64_t *value)
{
    if (at + 8 > v.smmu.size || (at & 7)) return 1;
    *value = *reinterpret_cast<volatile uint64_t *>(v.smmu.va + at);
    return 0;
}
int kitWrite32(void *, size_t at, uint32_t value) { if (at + 4 > v.smmu.size) return 1; wr(v.smmu, at, value); return 0; }
int kitWrite64(void *, size_t at, uint64_t value)
{
    if (at + 8 > v.smmu.size || (at & 7)) return 1;
    *reinterpret_cast<volatile uint64_t *>(v.smmu.va + at) = value;
    barrier();
    return 0;
}
int kitBarrier(void *) { barrier(); return 0; }

struct ScmResult { int64_t x0; uint64_t x1; };
ScmResult scm(uint32_t svc, uint32_t command, unsigned count, uint64_t a, uint64_t b, uint64_t c, uint64_t d, unsigned rwSecond = 0)
{
    ScmResult result = {-1, 0};
    const uint32_t arginfo = qcom_scm_args(count, 0, rwSecond ? QCOM_SCM_RW : 0, 0, 0);
    for (unsigned busy = 0; busy < 20; ++busy) {
        uint64_t function = qcom_scm_fn(svc, command), session = 0;
        for (unsigned resumes = 0;;) {
            register uint64_t x0 __asm__("x0") = function, x1 __asm__("x1") = arginfo, x2 __asm__("x2") = a, x3 __asm__("x3") = b,
                              x4 __asm__("x4") = c, x5 __asm__("x5") = d, x6 __asm__("x6") = session, x7 __asm__("x7") = 0;
            __asm__ volatile("smc #0" : "+r"(x0), "+r"(x1), "+r"(x2), "+r"(x3), "+r"(x4), "+r"(x5), "+r"(x6), "+r"(x7)
                             :: "x8", "x9", "x10", "x11", "x12", "x13", "x14", "x15", "x16", "x17", "memory");
            result = {static_cast<int64_t>(x0), x1};
            if (static_cast<int64_t>(x0) != QCOM_SCM_INTERRUPTED || ++resumes > 100000) break;
            function = QCOM_SCM_INTERRUPTED;
            session = x6;
        }
        if (result.x0 != QCOM_SCM_V2_EBUSY) break;
        IOSleep(30);
    }
    if (result.x0 || result.x1) {
        zorn_iris_stats[12] = static_cast<int32_t>(result.x0);
        zorn_iris_stats[13] = static_cast<int32_t>(result.x1);
    }
    return result;
}
bool scmOk(const ScmResult &r) { return r.x0 == 0 && r.x1 == 0; }

bool voteRpmh()
{
    if (v.voted) return true;
    uint8_t *db = static_cast<uint8_t *>(IOMallocData(kCmdDbSize));
    Window dbw = {};
    bool ok = db && mapWindow(dbw, kCmdDb, kCmdDbSize) && (v.rsc.va || mapWindow(v.rsc, kRsc, 0x10000));
    if (ok) {
        for (uint32_t i = 0; i < kCmdDbSize; i += 4) {
            const uint32_t w = rd(dbw, i);
            memcpy(db + i, &w, 4);
        }
        const QcomRscLayout layout = qcom_rsc_layout(rd(v.rsc, 0));
        zorn_iris_stats[14] = 0;
        QcomRpmhResource mmcx{}, mxc{}, mm1{};
        uint32_t mmcxLevel = 0, mxcLevel = 0;
        if (!qcom_cmd_db_find(db, kCmdDbSize, "mmcx.lvl", &mmcx) && !qcom_rpmh_level_index(&mmcx, kLevelNominal, &mmcxLevel))
            zorn_iris_stats[14] |= 1;
        if (!qcom_cmd_db_find(db, kCmdDbSize, "mxc.lvl", &mxc) && !qcom_rpmh_level_index(&mxc, kLevelNominal, &mxcLevel))
            zorn_iris_stats[14] |= 2;
        if (!qcom_cmd_db_find(db, kCmdDbSize, "MM1", &mm1))
            zorn_iris_stats[14] |= 4;
        ok = (zorn_iris_stats[14] & 3) == 3;
        const bool shared = zorn_tcs2_acquire && zorn_tcs2_release;
        if (ok && shared && !zorn_tcs2_acquire()) {
            dlog("IRISDBG TCS2 unavailable");
            unmapWindow(dbw);
            IOFreeData(db, kCmdDbSize);
            return false;
        }
        if (ok) {
            auto send = [&](uint32_t address, uint32_t value) {
                return zornPollTcs2(layout, &address, &value, 1,
                    [&](unsigned off) { return rd(v.rsc, kRscTcs + off); },
                    [&](unsigned off, uint32_t data) {
                        wr(v.rsc, kRscTcs + off, data);
                        __asm__ volatile("dsb sy" ::: "memory");
                    }, [] { IOSleep(2); });
            };
            int rc = send(mxc.address, mxcLevel);
            if (!rc) rc = send(mmcx.address, mmcxLevel);
            if (!rc && mm1.address) rc = send(mm1.address, (1u << 30) | (1u << 29) | 1u);
            if (shared) zorn_tcs2_release(rc != -60);
            ok = rc == 0;
            if (rc) dlog("IRISDBG TCS2 vote failed rc=%d", rc);
            else dlog("IRISDBG rpmh voted mask=%d mxc=%x(%u) mmcx=%x(%u) mm1=%x",
                 zorn_iris_stats[14], mxc.address, mxcLevel, mmcx.address, mmcxLevel, mm1.address);
        } else {
            dlog("IRISDBG rpmh missing mask=%d", zorn_iris_stats[14]);
        }
    }
    unmapWindow(dbw);
    if (db) IOFreeData(db, kCmdDbSize);
    v.voted = ok;
    return ok;
}

int powerOnController(void *)
{
    if (!voteRpmh()) return -EIO;
    if (!sm8650_video_cc_configure(&v.ccIo, &v.cc, kMvs0Hz) || !sm8650_video_cc_controller_on(&v.ccIo, &v.cc)) {
        zorn_iris_stats[11] = static_cast<int32_t>(v.cc.failed_step | (v.cc.failed_value << 8));
        dlog("IRISDBG ctrl_on fail step=%u val=%x", v.cc.failed_step, v.cc.failed_value);
        return -EIO;
    }
    return 0;
}

int powerOnHardware(void *)
{
    if (sm8650_video_cc_hardware_on(&v.ccIo, &v.cc)) return 0;
    zorn_iris_stats[11] = static_cast<int32_t>(v.cc.failed_step | (v.cc.failed_value << 8));
    dlog("IRISDBG hw_on fail step=%u val=%x", v.cc.failed_step, v.cc.failed_value);
    return -EIO;
}

int setHwmode(void *) { return sm8650_video_cc_hardware_mode(&v.ccIo, &v.cc, true) ? 0 : -EIO; }
void powerOffHardware(void *)
{
    (void)sm8650_video_cc_hardware_mode(&v.ccIo, &v.cc, false);
    sm8650_video_cc_hardware_off(&v.ccIo, &v.cc);
}
void powerOffController(void *)
{
    sm8650_video_cc_controller_off(&v.ccIo, &v.cc);
    if (v.core.debug_level) dlog("IRISDBG ctrl_off");
}
void resetClocks(void *) { sm8650_video_cc_reset_clocks(&v.ccIo); }
void assertXoReset(void *, bool asserted) { sm8650_video_cc_assert_xo_reset(&v.ccIo, asserted); }

struct EmbeddedFw {
    const uint8_t *data;
    uint64_t size;
};

int embeddedRead(void *context, uint64_t offset, void *to, size_t length)
{
    const auto *fw = static_cast<const EmbeddedFw *>(context);
    if (!fw || offset > fw->size || length > fw->size - offset) return -EIO;
    if (length) memcpy(to, fw->data + offset, length);
    return 0;
}

void wcZero(volatile uint8_t *dst, size_t n)
{
    while (n && (reinterpret_cast<uintptr_t>(dst) & 7u)) {
        *dst++ = 0;
        --n;
    }
    while (n >= 8u) {
        *reinterpret_cast<volatile uint64_t *>(dst) = 0;
        dst += 8u;
        n -= 8u;
    }
    while (n--) *dst++ = 0;
}

void wcCopy(volatile uint8_t *dst, const uint8_t *src, size_t n)
{
    while (n && (reinterpret_cast<uintptr_t>(dst) & 7u)) {
        *dst++ = *src++;
        --n;
    }
    while (n >= 8u) {
        uint64_t w = 0;
        memcpy(&w, src, 8u);
        *reinterpret_cast<volatile uint64_t *>(dst) = w;
        dst += 8u;
        src += 8u;
        n -= 8u;
    }
    while (n--) *dst++ = *src++;
}

int loadFirmwareImage()
{
    if (zorn_iris_fw_end <= zorn_iris_fw_start) return -ENOENT;
    EmbeddedFw fw{zorn_iris_fw_start, static_cast<uint64_t>(zorn_iris_fw_end - zorn_iris_fw_start)};
    QcomMdtImage *image = IOMallocType(QcomMdtImage);
    if (!image) return -ENOMEM;

    IOBufferMemoryDescriptor *meta = nullptr;
    uint64_t metaAligned = 0;
    NativeAdrenoPhysicalSpan metaSpan{};
    bool metaWc = false;
    Window region = {};
    int rc = qcom_mdt_parse(image, fw.size, embeddedRead, &fw) ? -EINVAL : 0;
    if (!rc && qcom_mdt_span(image) > kCarveoutSize) rc = -EINVAL;
    const uint64_t metaBytes = rc ? 0 : qcom_mdt_metadata_size(image);
    if (!rc) {
        const uint64_t pageAlign = page_size > 4096 ? page_size : 4096;
        metaAligned = (metaBytes + pageAlign - 1) & ~(pageAlign - 1);
        meta = IOBufferMemoryDescriptor::inTaskWithPhysicalMask(
            kernel_task, (IOOptionBits)kIODirectionInOut | (IOOptionBits)kIOMemoryPhysicallyContiguous,
            metaAligned, 0xfffffffffffff000ULL);
        if (!meta || meta->prepare() != kIOReturnSuccess) rc = -ENOMEM;
    }
    addr64_t metaPa = 0;
    if (!rc) {
        void *va = meta->getBytesNoCopy();
        IOByteCount segLen = 0;
        metaPa = meta->getPhysicalSegment(0, &segLen, kIOMemoryMapperNone);
        if (!va || !metaPa || segLen < metaAligned) rc = -ENOMEM;
        else {
            bzero(va, metaAligned);
            if (qcom_mdt_metadata(image, embeddedRead, &fw, static_cast<uint8_t *>(va), metaBytes)) rc = -EIO;
            else {
                metaSpan = {0, metaPa, metaAligned};
                if (NativeAdrenoMaintainOwnedPages(va, metaAligned, NativeAdrenoCleanInvalidate) != kIOReturnSuccess ||
                    NativeAdrenoSetPagesCacheMode(&metaSpan, 1, true) != kIOReturnSuccess) {
                    cleanToPoc(va, metaAligned);
                } else {
                    metaWc = true;
                }
            }
        }
    }
    bool metadataSubmitted = false;
    bool initialized = false;
    if (!rc) {
        metadataSubmitted = true;
        if (!scmOk(scm(QCOM_SCM_SVC_PIL, QCOM_SCM_PAS_INIT_IMAGE, 2, QCOM_IRIS_PAS_ID, metaPa, 0, 0, 1))) {
            dlog("IRISDBG PAS_INIT_IMAGE fail x0=%d x1=%d", zorn_iris_stats[12], zorn_iris_stats[13]);
            rc = -EIO;
        } else {
            initialized = true;
        }
    }
    if (!rc && image->relocatable &&
        !scmOk(scm(QCOM_SCM_SVC_PIL, QCOM_SCM_PAS_MEM_SETUP, 3, QCOM_IRIS_PAS_ID, kCarveout, qcom_mdt_span(image), 0))) {
        dlog("IRISDBG PAS_MEM_SETUP fail x0=%d x1=%d", zorn_iris_stats[12], zorn_iris_stats[13]);
        rc = -EIO;
    }
    if (!rc && !mapWindow(region, kCarveout, kCarveoutSize, kIOMapWriteCombineCache)) rc = -ENOMEM;
    for (unsigned i = 0; !rc && i < image->count; ++i) {
        const QcomMdtSegment &s = image->segment[i];
        if (!s.load) continue;
        uint64_t at = 0;
        if (qcom_mdt_place(image, i, kCarveout, kCarveoutSize, &at)) { rc = -EINVAL; break; }
        volatile uint8_t *to = region.va + at;
        if (s.file_size) {
            if (s.file_offset > fw.size || s.file_size > fw.size - s.file_offset) { rc = -EIO; break; }
            wcCopy(to, fw.data + s.file_offset, static_cast<size_t>(s.file_size));
        }
        if (s.memory_size > s.file_size) wcZero(to + s.file_size, static_cast<size_t>(s.memory_size - s.file_size));
    }
    barrier();
    unmapWindow(region);
    bool authenticated = false;
    if (!rc) {
        if (!scmOk(scm(QCOM_SCM_SVC_PIL, QCOM_SCM_PAS_AUTH_AND_RESET, 1, QCOM_IRIS_PAS_ID, 0, 0, 0))) {
            dlog("IRISDBG PAS_AUTH fail x0=%d x1=%d", zorn_iris_stats[12], zorn_iris_stats[13]);
            rc = -EIO;
        } else {
            authenticated = true;
        }
    }
    if (!rc && !scmOk(scm(kSvcMp, kMpVideoVar, 4, 0, 0x25800000ULL, 0x01000000ULL, 0x24800000ULL))) {
        dlog("IRISDBG MP_VIDEO_VAR fail x0=%d x1=%d", zorn_iris_stats[12], zorn_iris_stats[13]);
        scm(QCOM_SCM_SVC_PIL, QCOM_SCM_PAS_SHUTDOWN, 1, QCOM_IRIS_PAS_ID, 0, 0, 0);
        rc = -EIO;
    } else if (rc && initialized) {
        scm(QCOM_SCM_SVC_PIL, QCOM_SCM_PAS_SHUTDOWN, 1, QCOM_IRIS_PAS_ID, 0, 0, 0);
    }
    if (meta && (!metadataSubmitted || authenticated)) {
        if (metaWc) (void)NativeAdrenoSetPagesCacheMode(&metaSpan, 1, false);
        meta->complete();
        meta->release();
    }
    IOFreeType(image, QcomMdtImage);
    return rc;
}

int loadFirmware(void *)
{
    const int rc = loadFirmwareImage();
    zorn_iris_stats[10] = rc;
    dlog("IRISDBG loadFirmware rc=%d", rc);
    return rc;
}

void unloadFirmware(void *) { (void)scm(QCOM_SCM_SVC_PIL, QCOM_SCM_PAS_SHUTDOWN, 1, QCOM_IRIS_PAS_ID, 0, 0, 0); }
int setRemoteState(void *, bool resume)
{
    const bool ok = scmOk(scm(kSvcBoot, kBootSetRemoteState, 2, resume ? 1u : 0u, 0, 0, 0));
    if (!ok || v.core.debug_level)
        dlog("IRISDBG remote=%d rc=%d x0=%d x1=%d", resume ? 1 : 0, ok ? 0 : -EIO, zorn_iris_stats[12], zorn_iris_stats[13]);
    if (resume && ok) zorn_iris_stats[9] = zorn_iris_stats[9] + 1;
    return ok ? 0 : -EIO;
}

void irqDepth(int change)
{
    const IOInterruptState state = IOSimpleLockLockDisableInterrupt(v.irqLock);
    const unsigned before = v.irqDepth;
    v.irqDepth = change > 0 ? before + 1 : before ? before - 1 : 0;
    if (!before && v.irqDepth) (void)gic_v3_spi_set_enabled_checked(kIntid, &v, false);
    else if (before && !v.irqDepth) (void)gic_v3_spi_set_enabled_checked(kIntid, &v, true);
    IOSimpleLockUnlockEnableInterrupt(v.irqLock, state);
}

void enableIrq(void *) { irqDepth(-1); }
void disableIrq(void *) { irqDepth(1); }

void primaryIrq(void *context, uint32_t intid)
{
    if (context != &v || intid != kIntid) return;
    irqDepth(1);
    zorn_iris_stats[3] = zorn_iris_stats[3] + 1;
    __atomic_store_n(&v.irqPending, 1u, __ATOMIC_RELEASE);
    thread_wakeup(const_cast<uint32_t *>(&v.irqPending));
}

bool waitInit(void *, unsigned ms)
{
    uint64_t deadline = 0;
    clock_interval_to_deadline(ms, kMillisecondScale, &deadline);
    while (!v.initSignalled && mach_absolute_time() < deadline)
        IOLockSleepDeadline(v.lock, &v.initSignalled, deadline, THREAD_UNINT);
    const bool signalled = v.initSignalled;
    v.initSignalled = false;
    return signalled;
}

void signalInit(void *)
{
    v.initSignalled = true;
    IOLockWakeup(v.lock, &v.initSignalled, false);
}

void scheduleWork(uint64_t *slot, unsigned ms)
{
    *slot = nowMs() + ms;
    if (!*slot) *slot = 1;
    __atomic_store_n(&v.workPending, 1u, __ATOMIC_RELEASE);
    thread_wakeup(reinterpret_cast<event_t>(&v.workPending));
}

void scheduleRecovery(void *, unsigned ms) { scheduleWork(&v.recoveryAt, ms); }
void scheduleSuspend(void *, unsigned ms) { scheduleWork(&v.suspendAt, ms); }
uint64_t nowOp(void *) { return nowMs(); }

bool hasText(const char *haystack, const char *needle)
{
    const size_t n = strlen(needle);
    for (const char *p = haystack; *p; ++p)
        if (!strncmp(p, needle, n)) return true;
    return false;
}

void logText(void *, const char *text)
{
    if (!text) return;
    if (hasText(text, "video-firmware") || !strncmp(text, "vfw", 3)) {
        strlcpy(zorn_iris_fw_version, text, sizeof zorn_iris_fw_version);
    }
    if (v.core.debug_level) dlog("IRISFW %s", text);
}

const struct qcom_iris_core_ops kOps = {
    nullptr, powerOnController, powerOnHardware, setHwmode, powerOffHardware, powerOffController,
    loadFirmware, unloadFirmware, setRemoteState, enableIrq, disableIrq, waitInit, signalInit,
    scheduleRecovery, scheduleSuspend, nowOp, logText, resetClocks, assertXoReset
};

void noteState()
{
    zorn_iris_stats[5] = static_cast<int32_t>(v.core.state);
    zorn_iris_stats[6] = static_cast<int32_t>(v.core.last_error);
    zorn_iris_stats[7] = static_cast<int32_t>(v.core.recoveries);
    zorn_iris_stats[15] = static_cast<int32_t>(v.mmu.last_status);
    zorn_iris_stats[16] = static_cast<int32_t>(v.mmu.iova.allocated / 4096u);
}

void irqThread(void *, wait_result_t)
{
    thread_set_thread_name(current_thread(), "zorn-iris-irq");
    for (;;) {
        assert_wait(const_cast<uint32_t *>(&v.irqPending), THREAD_UNINT);
        if (__atomic_exchange_n(&v.irqPending, 0u, __ATOMIC_ACQ_REL))
            clear_wait(current_thread(), THREAD_AWAKENED);
        else {
            thread_block(THREAD_CONTINUE_NULL);
            __atomic_store_n(&v.irqPending, 0u, __ATOMIC_RELEASE);
        }
        IOLockLock(v.lock);
        const bool enable = qcom_iris_core_thread(&v.core);
        zorn_iris_stats[4] = zorn_iris_stats[4] + 1;
        noteState();
        IOLockUnlock(v.lock);
        if (enable) irqDepth(-1);
    }
}

void workThread(void *, wait_result_t)
{
    thread_set_thread_name(current_thread(), "zorn-iris-work");
    for (;;) {
        IOLockLock(v.lock);
        const uint64_t now = nowMs();
        if (v.recoveryAt && now >= v.recoveryAt) {
            v.recoveryAt = 0;
            qcom_iris_core_recover(&v.core);
        }
        if (v.suspendAt && nowMs() >= v.suspendAt) {
            v.suspendAt = 0;
            const bool was = v.core.suspended;
            qcom_iris_core_autosuspend(&v.core);
            if (!was && v.core.suspended) {
                zorn_iris_stats[8] = zorn_iris_stats[8] + 1;
                if (v.core.debug_level) dlog("IRISDBG autosuspend ok n=%d", zorn_iris_stats[8]);
            }
        }
        noteState();
        uint64_t next = UINT64_MAX;
        if (v.recoveryAt && v.recoveryAt < next) next = v.recoveryAt;
        if (v.suspendAt && v.suspendAt < next) next = v.suspendAt;
        IOLockUnlock(v.lock);
        if (next == UINT64_MAX) assert_wait(reinterpret_cast<event_t>(&v.workPending), THREAD_UNINT);
        else {
            const uint64_t t = nowMs();
            uint64_t deadline = 0;
            clock_interval_to_deadline(next > t ? static_cast<uint32_t>(next - t) : 0u, kMillisecondScale, &deadline);
            assert_wait_deadline(reinterpret_cast<event_t>(&v.workPending), THREAD_UNINT, deadline);
        }
        if (__atomic_exchange_n(&v.workPending, 0u, __ATOMIC_ACQ_REL))
            clear_wait(current_thread(), THREAD_AWAKENED);
        else {
            thread_block(THREAD_CONTINUE_NULL);
            __atomic_store_n(&v.workPending, 0u, __ATOMIC_RELEASE);
        }
    }
}

void *hostAllocate(void *, size_t bytes) { return IOMallocData(bytes); }
void hostRelease(void *, void *memory, size_t bytes) { IOFreeData(memory, bytes); }

int mapPrepared(IOMemoryDescriptor *memory, uint64_t first, uint64_t end, uint32_t align, uint32_t *iova)
{
    size_t count = 0;
    for (uint64_t at = first; at < end;) {
        IOByteCount length = 0;
        const addr64_t pa = memory->getPhysicalSegment(at, &length, kIOMemoryMapperNone);
        if (!pa || (pa & 4095) || !length) return -EFAULT;
        if (pa + length > (UINT64_C(1) << v.mmu.arena.config.output_bits)) return -EFAULT;
        at += length > end - at ? end - at : length;
        ++count;
    }
    struct qcom_iris_segment *segments = IONewData(struct qcom_iris_segment, count);
    if (!segments) return -ENOMEM;
    size_t n = 0;
    for (uint64_t at = first; at < end; ++n) {
        IOByteCount length = 0;
        const addr64_t pa = memory->getPhysicalSegment(at, &length, kIOMemoryMapperNone);
        const uint64_t take = length > end - at ? end - at : length;
        segments[n] = {pa, (take + 4095) & ~UINT64_C(4095)};
        at += take;
    }
    const int rc = qcom_iris_mmu_map(&v.mmu, segments, count, align, iova);
    IODeleteData(segments, struct qcom_iris_segment, count);
    return rc;
}

bool startPlatform()
{
    if (!mapWindow(v.vpu, kVpu, kVpuSize) || !mapWindow(v.gcc, SM8650_GCC_BASE, SM8650_GCC_SIZE) ||
        !mapWindow(v.videocc, SM8650_VIDEO_CC_BASE, SM8650_VIDEO_CC_SIZE) ||
        !mapWindow(v.smmu, SM8650_APPS_SMMU_BASE, SM8650_APPS_SMMU_SIZE)) {
        failStage(StMapped, -ENOMEM);
        return false;
    }
    v.lock = IOLockAlloc();
    v.irqLock = IOSimpleLockAlloc();
    if (!v.lock || !v.irqLock) { failStage(StMapped, -ENOMEM); return false; }
    v.vpuIo = {nullptr, vpuRead, vpuWrite, delayUs};
    v.ccIo = {nullptr, ccRead, ccWrite, delayUs};
    zorn_iris_stats[0] = StMapped;

    {
        struct ConfigLease {
            bool shared;
            ~ConfigLease() { if (shared) zorn_apps_config_end(); }
        } lease = {false};
        if (zorn_apps_config_begin && zorn_apps_config_end) {
            lease.shared = zorn_apps_config_begin();
            if (!lease.shared) { failStage(StDomain, -EBUSY); return false; }
        }
        const struct sm8650_apps_smmu_io io = {nullptr, smmuRead, smmuWrite};
        int rc = sm8650_apps_smmu_pick(&io, kSids, 2, &v.domain);
        if (rc) { failStage(StDomain, rc); return false; }
        static const uint8_t oas[6] = {32, 36, 40, 42, 44, 48};
        const unsigned code = (v.domain.id2 >> 4) & 15u;
        const unsigned output = code < 6 ? oas[code] : 0;
        if (!output) { failStage(StDomain, -ENOTSUP); return false; }
        v.tables.limit = UINT64_C(1) << output;
        v.tables.provider = {&v.tables, TablePages::allocate, TablePages::find, TablePages::overlaps};
        const struct qcom_iris_mmu_memory memory = {nullptr, hostAllocate, hostRelease};
        const ArmSmmu4KLiveVisibility visibility = {nullptr, publishTable};
        rc = qcom_iris_mmu_prepare(&v.mmu, &memory, &v.tables.provider, &visibility, output);
        const ArmSmmu4KIo kit = {nullptr, static_cast<size_t>(SM8650_APPS_SMMU_SIZE), kitRead32, kitRead64, kitWrite32, kitWrite64, kitBarrier};
        const int prepRc = rc;
        if (!rc) rc = qcom_iris_mmu_program(&v.mmu, &kit, v.domain.bank, v.domain.asid, kPollBudget);
        const int progRc = rc;
        if (!rc) rc = sm8650_apps_smmu_route(&io, &v.domain);
        zorn_iris_stats[2] = static_cast<int32_t>(v.domain.bank | (v.domain.asid << 8) | (output << 24));
        zorn_iris_stats[15] = static_cast<int32_t>(v.mmu.last_status);
        if (rc) {
            dlog("IRISDBG smmu fail prep=%d prog=%d route=%d st=%d id=%x/%x/%x bank=%u",
                 prepRc, progRc, rc, zorn_iris_stats[15],
                 smmuRead(nullptr, 0x20u), smmuRead(nullptr, 0x24u), smmuRead(nullptr, 0x28u),
                 v.domain.bank);
            failStage(StDomain, rc);
            return false;
        }
        dlog("IRISDBG smmu bank=%u asid=%u slots=%u,%u out=%u",
             v.domain.bank, v.domain.asid, v.domain.slot[0], v.domain.slot[1], output);
    }
    zorn_iris_stats[0] = StDomain;

    const uint32_t region = qcom_iris_uc_region_size();
    {
        IOBufferMemoryDescriptor *memory = IOBufferMemoryDescriptor::inTaskWithPhysicalMask(
            kernel_task, (IOOptionBits)kIODirectionInOut,
            region, ((UINT64_C(1) << v.mmu.arena.config.output_bits) - 1) & ~UINT64_C(4095));
        if (!memory || memory->prepare() != kIOReturnSuccess) {
            if (memory) memory->release();
            failStage(StQueues, -ENOMEM);
            return false;
        }
        bzero(memory->getBytesNoCopy(), region);
        uint32_t iova = 0;
        const int rc = mapPrepared(memory, 0, region, 1u << 20, &iova);
        if (rc) { memory->complete(); memory->release(); failStage(StQueues, rc); return false; }
        v.uc = {memory, iova, 0, region, memory->getBytesNoCopy(), nullptr};
    }
    uint8_t *base = static_cast<uint8_t *>(v.uc.cpu);
    const struct qcom_iris_queues queues = {base, v.uc.iova};
    qcom_iris_core_setup(&v.core, &kOps, &v.vpuIo, &queues,
                         reinterpret_cast<volatile uint32_t *>(base + QCOM_IRIS_QUEUE_BYTES),
                         v.uc.iova + static_cast<uint32_t>(QCOM_IRIS_QUEUE_BYTES), 4);
    v.core.vpu33 = true;
    uint32_t logging = 0;
    if (PE_parse_boot_argn("log-video", &logging, sizeof logging) && logging)
        v.core.debug_level = 1u | 2u | 8u;
    zorn_iris_stats[0] = StQueues;

    v.irqDepth = 1;
    processor_t bootProc = cpu_to_processor(ml_get_boot_cpu_number());
    processor_t prevBind = bootProc ? thread_bind(bootProc) : nullptr;
    if (bootProc) thread_block(THREAD_CONTINUE_NULL);
    ZornGicSpiObservation26 obs{};
    const kern_return_t irqKr = gic_v3_spi_attach_masked_observed(kIntid, false, primaryIrq, &v, &obs);
    if (bootProc) thread_bind(prevBind);
    if (irqKr != KERN_SUCCESS) {
        dlog("IRISDBG irq fail kr=%d m=%x ctl=%x cfg=%u en=%u g=%u mod=%u pri=%x rrt=%llx rt=%llx",
             static_cast<int>(irqKr), obs.readMask, obs.control, obs.configuration, obs.enabled,
             obs.group, obs.modifier, obs.priority, obs.requestedRoute, obs.route);
        failStage(StInterrupt, -static_cast<int>(irqKr));
        return false;
    }
    zorn_iris_stats[0] = StInterrupt;

    thread_t thread = nullptr;
    if (kernel_thread_start(irqThread, nullptr, &thread) != KERN_SUCCESS) { failStage(StThreads, -ENOMEM); return false; }
    thread_deallocate(thread);
    if (kernel_thread_start(workThread, nullptr, &thread) != KERN_SUCCESS) { failStage(StThreads, -ENOMEM); return false; }
    thread_deallocate(thread);
    __atomic_store_n(&v.ready, true, __ATOMIC_RELEASE);
    zorn_iris_stats[0] = StReady;
    return true;
}

void irisBootThread(void *, wait_result_t)
{
    thread_set_thread_name(current_thread(), "zorn-iris26");
    /* Wait past early Wi-Fi TCS 0 RPMh rail votes so TCS access never contends. */
    IOSleep(5000);
    if (!startPlatform()) return;

    zorn_vtpv_stats[0] = vt_paravirt_attach() ? -1u : 1u;
    dlog("IRISDBG vtpv=%u", zorn_vtpv_stats[0]);

    /* Stage 1 self-init: prove controller/hardware clocks, PAS 9 auth, and HFI SYS_INIT at boot. */
    IOLockLock(v.lock);
    int rc = qcom_iris_core_get(&v.core);
    if (!rc) {
        rc = qcom_iris_core_init(&v.core);
        qcom_iris_core_put(&v.core);
    }
    zorn_iris_stats[19] = static_cast<int32_t>(rd(v.vpu, 0xa004cu));
    noteState();
    zorn_iris_stats[18] = rc ? rc : 1;
    IOLockUnlock(v.lock);
    dlog("IRISDBG self_init=%d core=%d ctrl=%x ver=%s",
         zorn_iris_stats[18], zorn_iris_stats[5], zorn_iris_stats[19],
         zorn_iris_fw_version[0] ? zorn_iris_fw_version : "none");

    if (!rc) {
        IOSleep(1000);
        IOLockLock(v.lock);
        v.core.last_busy_ms = 0;
        const bool was = v.core.suspended;
        qcom_iris_core_autosuspend(&v.core);
        if (!was && v.core.suspended) zorn_iris_stats[8] = zorn_iris_stats[8] + 1;
        const bool suspended = v.core.suspended;
        IOLockUnlock(v.lock);
        dlog("IRISDBG self_suspend=%d", suspended ? 1 : 0);
        if (suspended) {
            dlog("IRISDBG self_resume_begin");
            IOSleep(300);
            IOLockLock(v.lock);
            const int rrc = qcom_iris_core_get(&v.core);
            if (!rrc) qcom_iris_core_put(&v.core);
            zorn_iris_stats[19] = static_cast<int32_t>(rd(v.vpu, 0xa004cu));
            noteState();
            IOLockUnlock(v.lock);
            dlog("IRISDBG self_resume=%d ctrl=%x", rrc ? rrc : 1, zorn_iris_stats[19]);
        }
    }
}
}  // namespace

extern "C" void zorn26_iris_schedule(void)
{
    static volatile uint32_t started;
    if (__atomic_exchange_n(&started, 1u, __ATOMIC_ACQ_REL)) return;
    uint32_t enabled = 1;
    PE_parse_boot_argn("zorn-iris", &enabled, sizeof enabled);
    if (!enabled) return;
    thread_t t = nullptr;
    if (kernel_thread_start(irisBootThread, nullptr, &t) == KERN_SUCCESS && t)
        thread_deallocate(t);
}

bool QcomIrisDeviceReady(void) { return __atomic_load_n(&v.ready, __ATOMIC_ACQUIRE); }
IOLock *QcomIrisDeviceLock(void) { return v.lock; }
struct qcom_iris_core *QcomIrisDeviceCore(void) { return QcomIrisDeviceReady() ? &v.core : nullptr; }

int QcomIrisDeviceAllocate(uint64_t bytes, QcomIrisBuffer *b)
{
    *b = {};
    const uint64_t vpuBytes = (bytes + 4095) & ~UINT64_C(4095);
    const uint64_t pageMask = page_size > 4096 ? (page_size - 1) : 4095;
    const uint64_t allocBytes = (vpuBytes + pageMask) & ~pageMask;
    const uint64_t limit = UINT64_C(1) << v.mmu.arena.config.output_bits;
    IOBufferMemoryDescriptor *memory = limit >= (UINT64_C(1) << 36)
        ? IOBufferMemoryDescriptor::inTaskWithOptions(kernel_task, (IOOptionBits)kIODirectionInOut | (IOOptionBits)kIOMemoryPageable, allocBytes, page_size)
        : IOBufferMemoryDescriptor::inTaskWithPhysicalMask(kernel_task, (IOOptionBits)kIODirectionInOut, allocBytes, (limit - 1) & ~UINT64_C(4095));
    if (!memory) return -ENOMEM;
    if (memory->prepare() != kIOReturnSuccess) { memory->release(); return -ENOMEM; }
    bzero(memory->getBytesNoCopy(), static_cast<size_t>(allocBytes));
    uint32_t iova = 0;
    const int rc = mapPrepared(memory, 0, allocBytes, 4096, &iova);
    if (rc) { memory->complete(); memory->release(); return rc; }
    *b = {memory, iova, 0, allocBytes, memory->getBytesNoCopy(), nullptr};
    zorn_iris_stats[17] = zorn_iris_stats[17] + 1;
    return 0;
}

int QcomIrisDeviceMap(IOMemoryDescriptor *memory, uint64_t offset, uint64_t length, QcomIrisBuffer *b)
{
    *b = {};
    if (!memory || !length || offset + length > memory->getLength() || offset + length < offset) return -EINVAL;
    const uint64_t first = offset & ~UINT64_C(4095);
    const uint64_t end = (offset + length + 4095) & ~UINT64_C(4095);
    if (memory->prepare(kIODirectionInOut) != kIOReturnSuccess) return -ENOMEM;
    memory->retain();
    uint32_t iova = 0;
    const uint64_t limitEnd = end > memory->getLength() ? memory->getLength() : end;
    const int rc = mapPrepared(memory, first, limitEnd, 4096, &iova);
    if (rc) { memory->complete(kIODirectionInOut); memory->release(); return rc; }
    *b = {memory, iova, first, end - first, nullptr, nullptr};
    zorn_iris_stats[17] = zorn_iris_stats[17] + 1;
    return 0;
}

void QcomIrisDeviceRelease(QcomIrisBuffer *b)
{
    if (!b->memory) return;
    if (qcom_iris_mmu_unmap(&v.mmu, b->iova, (b->bytes + 4095) & ~UINT64_C(4095))) { *b = {}; return; }
    b->memory->complete(kIODirectionInOut);
    b->memory->release();
    zorn_iris_stats[17] = zorn_iris_stats[17] - 1;
    *b = {};
}

int QcomIrisDeviceSend(const void *message, uint32_t size) { return qcom_iris_core_send(&v.core, message, size); }

bool QcomIrisDeviceWait(struct qcom_iris_session *s, unsigned ms)
{
    uint64_t deadline = 0;
    clock_interval_to_deadline(ms, kMillisecondScale, &deadline);
    while (!s->responded && s->state != QcomIrisError && mach_absolute_time() < deadline)
        IOLockSleepDeadline(v.lock, s, deadline, THREAD_UNINT);
    return s->responded;
}

void QcomIrisDeviceSignal(struct qcom_iris_session *s) { IOLockWakeup(v.lock, s, false); }

int QcomIrisDeviceAllocateInternal(uint32_t bytes, uint64_t *device_addr, void **handle)
{
    QcomIrisBuffer *b = IOMallocType(QcomIrisBuffer);
    if (!b) return -ENOMEM;
    const int rc = QcomIrisDeviceAllocate(bytes, b);
    if (rc) { IOFreeType(b, QcomIrisBuffer); return rc; }
    *device_addr = b->iova;
    *handle = b;
    return 0;
}

void QcomIrisDeviceReleaseInternal(void *handle)
{
    auto *b = static_cast<QcomIrisBuffer *>(handle);
    if (!b) return;
    QcomIrisDeviceRelease(b);
    IOFreeType(b, QcomIrisBuffer);
}
