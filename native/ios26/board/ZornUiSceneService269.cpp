#include "ZornDpuProbe26.h"
extern "C" void zorn26_bind_probe(void (*)(void *));
// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "ZornManualWire313.h"
#include "ZornScanoutAlias345.h"
#include "ZornK80ManualLive445.h"
#include "ZornScanoutLive348.h"
#include "ZornGopLiveSession348.h"
#include "ZornK80PassiveDsi343.h"
#include "ZornScreenProbeSync401.h"
#include "ZornPresentTrace245.h"
#include "ZornVigMediaGeometry.h"
#include "ZornQseedRoundTrip.h"
#include "ZornQseedTrace477.h"
#include "ZornPostAutoRefresh479.h"
#include "ZornLogicalScanout480.h"
#include "ZornScreenProbeState448.inc"
#include <sys/proc_private.h>
#include "record-identity/ZornPlatformRecordIdentity26.h"
#include <sys/sysctl.h>
#include <sys/errno.h>
#include <IOKit/IOPlatformExpert.h>
#include <IOKit/IODeviceTreeSupport.h>
#include <IOKit/IOLib.h>
#include <IOKit/IOMemoryDescriptor.h>
#include <pexpert/pexpert.h>
#include <libkern/c++/OSData.h>
extern "C" uint64_t zorn26_platform_trial_remaining_us(void);
extern "C" bool zorn26_qseed_seed_logical_back(void *, uint8_t *);
extern "C" bool zorn26_dpu_is_slot_iova(uint32_t);
extern "C" bool zorn26_dpu_finish_scan(bool);
extern "C" void zorn26_qseed_set_logical_target(void *, uint8_t *);
#include "ZornQseedAdmission26.h"
extern "C" volatile uint32_t zorn_dpu_qseed_state = 0;
extern "C" volatile uint32_t zorn_dpu_qseed_attempt = 0;
extern "C" volatile uint32_t zorn_dpu_qseed_copy_diag = 0;
static inline uint32_t zorn26TargetAutoRefreshConfig() {
    uint32_t oneTe = 1;
    PE_parse_boot_argn("zorn_dpu_1te", &oneTe, sizeof(oneTe));
    return oneTe ? uint32_t(ZornDpuAutoRefreshTransfer340::Mode::LiveOneTe)
                 : ZornK80AutorefreshPeriod347::Comparison;
}
template<class Port>
static bool zorn26StartAutoRefreshFromManual(Port &port, uint32_t to) {
    namespace P = ZornK80AutorefreshPeriod347;
    namespace Auto = ZornDpuAutoRefreshTransfer340;
    namespace Cmd = Auto::Cmd;
    uint32_t savedVsync = 0, config = 0, dsi = 0, te = 0;
    if (!P::liveConfig(to) || !port.lease() || !port.readIntf(P::TearSyncVsync, savedVsync) ||
        !(savedVsync & P::ExternalTe) || !port.readIntf(Cmd::AutoRefreshConfig, config) ||
        config != P::Manual || !port.readTear(Auto::TearEnable, te) || (te & Auto::TearDoneMask) ||
        !port.readDsi(Cmd::DsiInterrupt, dsi) || (dsi & (Cmd::DsiDoneEnabled | Cmd::DsiError))) return false;
    auto writeVerify = [&](uint32_t off, uint32_t value) {
        uint32_t readback = 0;
        return port.lease() && port.writeIntf(off, value) && port.readIntf(off, readback) && readback == value;
    };
    const uint32_t detached = savedVsync & ~P::ExternalTe;
    if (!writeVerify(P::TearSyncVsync, detached)) return false;
    if (!writeVerify(Cmd::AutoRefreshConfig, P::Manual)) return false;
    bool previousQuiet = false;
    uint32_t lastCounter = 0;
    const uint64_t start = port.nowUs();
    uint64_t last = start;
    bool drained = false;
    for (unsigned poll = 0; poll < P::DrainPolls; ++poll) {
        port.delayMs(P::DrainPollMs);
        const uint64_t now = port.nowUs();
        uint32_t verifyTe = 0, dsiStatus = 0, busy = 0, line = 0, counter = 0;
        if (now <= last || now - start > 50000 || !port.lease() ||
            !port.readIntf(P::TearSyncVsync, verifyTe) || verifyTe != detached ||
            !port.readIntf(Cmd::AutoRefreshConfig, config) || config != P::Manual ||
            !port.readIntf(Cmd::AutoRefreshStatus, busy) ||
            !port.readIntf(Auto::WriteLine, line) ||
            !port.readIntf(Cmd::InterfaceFrames, counter) ||
            !port.readDsi(Auto::DsiStatus, dsiStatus) ||
            !port.readDsi(Cmd::DsiInterrupt, dsi) || (dsi & (Cmd::DsiDoneEnabled | Cmd::DsiError))) return false;
        last = now;
        const bool quiet = !busy && !(dsiStatus & Auto::DsiCmdMdpBusy) && (!line || line >= ZORN_SCANOUT_HEIGHT);
        if (quiet && previousQuiet && lastCounter == counter) { drained = true; break; }
        lastCounter = counter;
        previousQuiet = quiet;
    }
    if (!drained) return false;
    if (!writeVerify(P::TearSyncVsync, savedVsync)) return false;
    return writeVerify(Cmd::AutoRefreshConfig, to);
}
#include <kern/clock.h>
#include <kern/thread.h>
#include <kern/sched_prim.h>
#include <machine/machine_routines.h>
extern "C" bool zorn26_ft3683_trace313(uint32_t (&)[ZornManualWire313::TouchWords]);
extern "C" void zorn26_ui_menu_progress274(uint32_t (&)[16]);
extern "C" void zorn26_display_resources322(uint32_t *);
extern "C" void zorn26_display_lease325(uint32_t *);
extern "C" void zorn26_display_clock_state334(uint32_t *);
extern "C" void zorn26_display_held_timing335(uint32_t *);
extern "C" void zorn26_sample_apps_display_smmu336(uint32_t (&)[ZornDisplaySmmu336::Words]);
extern "C" void zorn26_display_live_trace348(uint32_t *);
extern "C" void zorn26_scanout_reservation_snapshot345(uint32_t *);
extern "C" uint64_t zorn26_watch_ordinary_copies541();
extern "C" void zorn26_stop_watching_copies541();
extern "C" void zorn26_wait_ordinary_copy541(uint64_t, uint64_t);
extern "C" bool zorn26_display_client_active533();
extern "C" void zorn26_begin_native_scan535(void *, bool (*)(void *, uint32_t &), uint32_t);
extern "C" void zorn26_end_native_scan535();
extern "C" bool zorn26_native_writer_ready527(void *);
extern "C" void zorn26_with_native_writer527(uint32_t *, bool (*)(void *, void *), void *);
extern "C" void zorn26_ordinary_writer_delay524(void *, unsigned);
extern "C" bool zorn26_with_live_gop348(ZornGopLiveSession348::Session &);
extern "C" bool zorn26_restore_optical486(uint8_t *, const uint8_t *, uint32_t);
extern "C" void zorn26_enable_gop_epoch343(bool);
extern "C" void zorn26_gop_diagnostics344(uint32_t *);
extern "C" void zorn26_visible_gop_epoch343(ZornGopWriterEpoch343::Frame &);
extern "C" void zorn26_retain_gop_on_transfer_uncertainty343();
extern "C" void zorn26_display_live_phase349(uint32_t *);

// This candidate observes physical/user input only. It creates no HID service,
// opens no touch provider and never submits a contact. GPU collectors are CPU-only.
namespace {
uint32_t scheduled269=0,done269=0,schedulingReturned269=0;
uint32_t status269[ZornManualWire313::Words]{};
uint64_t captureDeadline270=0;
void store(unsigned i,uint32_t value){__atomic_store_n(status269+i,value,__ATOMIC_RELAXED);}
void addFlags(uint32_t flags){__atomic_fetch_or(status269+2,flags,__ATOMIC_RELAXED);}
void finish(uint32_t phase){uint64_t deadline=0;clock_interval_to_deadline(5,NSEC_PER_SEC,&deadline);__atomic_store_n(&captureDeadline270,deadline,__ATOMIC_RELEASE);store(0,phase);__atomic_store_n(&done269,1u,__ATOMIC_RELEASE);}
uint32_t uptimeMs(){uint64_t ns=0;absolutetime_to_nanoseconds(mach_absolute_time(),&ns);return uint32_t(ns/1000000);}
bool normal(){return preemption_enabled() && !ml_at_interrupt_context() && ml_get_interrupts_enabled();}
bool nativeK80(IOService *platform) {
    if(!OSDynamicCast(IODTPlatformExpert,platform))return false;
    auto *root=IORegistryEntry::fromPath("/",gIODTPlane);if(!root)return false;
    auto *property=root->copyProperty("compatible");root->release();
    auto *data=OSDynamicCast(OSData,property);bool found=false,valid=data&&data->getBytesNoCopy()&&data->getLength();
    if(valid) {
        const auto *p=static_cast<const uint8_t *>(data->getBytesNoCopy());
        const size_t length=data->getLength();constexpr char expected[]="xiaomi,zorn";
        for(size_t at=0;at<length;) {
            const size_t begin=at;while(at<length && p[at])++at;
            if(at==length || at==begin){valid=false;break;}
            if(at-begin==sizeof(expected)-1 && !memcmp(p+begin,expected,sizeof(expected)-1))found=true;
            ++at;
        }
    }
    OSSafeReleaseNULL(property);return valid&&found;
}
// Access only the fixed K80 read-only windows, on the existing bounded observer thread.
class DisplayRead318 {
    static constexpr unsigned kTeWindow = 3;
    static constexpr unsigned kMdpWindow = 4;
    static constexpr unsigned kGccDisplayWindow = 5;
    static constexpr unsigned kDsiWindow = 6;
    static constexpr unsigned kTearIrqWindow = 7;
    static constexpr unsigned kVigSourcePage = 8;
    static constexpr unsigned kCtlFlushPage = 9;
    static constexpr unsigned kIntfCadenceWindow = 10;
    static constexpr unsigned kManualIrqPage = 11;
    IOMemoryMap *maps[12]{};
    bool writable_, bufferSwitch_, manual_;

public:
    explicit DisplayRead318(bool writable = false, bool bufferSwitch = false, bool manual = false)
        : writable_(writable), bufferSwitch_(bufferSwitch), manual_(manual) {}
    bool writeIntfForCadence(uint32_t offset, uint32_t value)
    {
        namespace P = ZornK80AutorefreshPeriod347;
        if (!bufferSwitch_ || (offset != P::TearSyncVsync && offset != P::Cmd::AutoRefreshConfig)) return false;
        uint32_t previous = 0;
        using namespace ZornDisplayTiming318;
        if (!read(kIntfCadenceWindow, Windows[unsigned(Window::Interface)], offset, previous)) return false;
        if (offset == P::TearSyncVsync) {
            if ((previous ^ value) != P::ExternalTe) return false;
        } else if (!P::cadenceWriteValue(value)) {
            return false;
        }
        return storeWord(kIntfCadenceWindow, offset, value);
    }

    bool writeDpuForFlip(uint32_t offset, uint32_t value)
    {
        using namespace ZornDpuCommandTransfer339;
        const bool source = (offset == Vig0Source || offset == Vig1Source) &&
            (value == ZORN_SCANOUT_FRONT || value == ZORN_SCANOUT_BACK);
        const bool start = manual_ && offset == CtlStart && value == 1;
        const bool ack = manual_ && offset == Interrupt2Clear && value == CtlDone;
        if (!bufferSwitch_ || !(source || (offset == CtlFlush && value == VigFlush) || start || ack)) return false;
        constexpr uint32_t pageBytes = 16384;
        const unsigned index = source ? kVigSourcePage : ack ? kManualIrqPage : kCtlFlushPage;
        const uint32_t base = offset & ~(pageBytes - 1);
        const uint32_t at = offset - base;
        uint32_t observed = 0;
        return read(index, {ZornDpuHandoff321::Mdp + base, pageBytes}, at, observed) &&
            storeWord(index, at, value);
    }
    bool writeDpuForScale(uint32_t offset, uint32_t value)
    {
        constexpr uint32_t pageBase = 0x4000, pageBytes = 0x4000;
        const uint32_t withinPipe = offset & 0x1fff;
        if (!bufferSwitch_ || !manual_ || offset < 0x5000 || offset >= 0x8000 ||
            !(offset & 0x1000)) return false;
        switch (withinPipe - 0x1000) {
        case 0x00: case 0x08:
        case 0x100: case 0x104: case 0x108:
        case 0x110: case 0x114: case 0x118:
        case 0x120: case 0x124: case 0x128:
        case 0xa04: case 0xa10: case 0xa14: case 0xa18: case 0xa1c: case 0xa20:
        case 0xa40: case 0xa44: case 0xa48: case 0xa90: case 0xa94: case 0xa98: case 0xa9c:
            break;
        default: return false;
        }
        uint32_t observed = 0;
        const auto at = offset - pageBase;
        return read(kVigSourcePage, {ZornDpuHandoff321::Mdp + pageBase, pageBytes}, at, observed) &&
            storeWord(kVigSourcePage, at, value);
    }

    bool readDsi(uint32_t offset, uint32_t &value)
    {
        return read(kDsiWindow, {0x0ae94000, 0x1000}, offset, value);
    }

    bool readTear(uint32_t offset, uint32_t &value)
    {
        namespace T = ZornDpuAutoRefreshTransfer340;
        if (offset != T::TearEnable && offset != T::TearStatus) return false;
        return read(kTearIrqWindow, {ZornDpuHandoff321::Mdp + T::TearIrqBase, T::TearBytes}, offset, value);
    }

    bool writeTear(uint32_t offset, uint32_t value)
    {
        namespace T = ZornDpuAutoRefreshTransfer340;
        return offset == T::TearClear && value && !(value & ~T::TearDoneMask) &&
            storeWord(kTearIrqWindow, offset, value);
    }

    bool writeDsi(uint32_t offset, uint32_t value)
    {
        using namespace ZornDpuCommandTransfer339;
        if (offset != DsiInterrupt || !(value & DsiDone) || (value & DsiDoneEnabled) ||
            (value & ~(DsiEnableMask | DsiDone))) return false;
        return storeWord(kDsiWindow, offset, value);
    }

    void retainControllerMappings()
    {
        const unsigned windows[] = {kMdpWindow, kDsiWindow, kTearIrqWindow, kVigSourcePage, kCtlFlushPage, kIntfCadenceWindow, kManualIrqPage};
        for (unsigned index : windows) {
            if (maps[index]) maps[index]->retain();
        }
    }
    ~DisplayRead318()
    {
        for (auto *mapping : maps) {
            if (mapping) mapping->release();
        }
    }

    bool operator()(ZornDisplayTiming318::Window window, uint32_t offset, uint32_t &value)
    {
        const unsigned index = unsigned(window);
        if (index >= kTeWindow) return false;
        return read(index, ZornDisplayTiming318::Windows[index], offset, value);
    }

    bool readGccDisplay(uint32_t offset, uint32_t &value)
    {
        return read(kGccDisplayWindow, {0x00127000, 0x10}, offset, value);
    }

    bool readTe(uint32_t offset, uint32_t &value)
    {
        return read(kTeWindow, {ZornPanelTe320::Address, ZornPanelTe320::RegisterBytes}, offset, value);
    }

    bool readDpu(uint32_t offset, uint32_t &value)
    {
        return read(kMdpWindow, {ZornDpuHandoff321::Mdp, ZornDpuHandoff321::ReadExtent}, offset, value);
    }

private:
    bool storeWord(unsigned index, uint32_t offset, uint32_t value)
    {
        auto *map = maps[index];
        if (!writable_ || !map || (offset & 3u) || offset + sizeof(uint32_t) > map->getLength()) return false;
        auto *regs = reinterpret_cast<volatile uint32_t *>(map->getVirtualAddress());
        regs[offset / sizeof(uint32_t)] = value;
        __asm__ volatile("dsb oshst" ::: "memory");
        return true;
    }

    bool read(unsigned index, const ZornDisplayTiming318::Range &range, uint32_t offset, uint32_t &value)
    {
        if ((offset & 3) || offset > range.bytes - sizeof(uint32_t)) return false;
        if (!maps[index]) {
            IODeviceMemory *memory = IODeviceMemory::withRange(range.address, range.bytes);
            if (!memory) return false;
            const bool writes = writable_ && (index == kDsiWindow || index == kTearIrqWindow ||
                                                (bufferSwitch_ && (index == kVigSourcePage || index == kCtlFlushPage || index == kIntfCadenceWindow)) ||
                                                (manual_ && index == kManualIrqPage));
            auto *map = memory->map(kIOMapAnywhere | kIOMapInhibitCache | (writes ? 0 : kIOMapReadOnly));
            memory->release();
            if (!map) return false;
            if (!map->getVirtualAddress() || (map->getVirtualAddress() & 3) ||
                map->getLength() < range.bytes || map->getPhysicalAddress() != range.address) {
                map->release();
                return false;
            }
            maps[index] = map;
        }
        const auto *regs = reinterpret_cast<const volatile uint32_t *>(maps[index]->getVirtualAddress());
        value = regs[offset / sizeof(uint32_t)];
        __asm__ volatile("dmb oshld" ::: "memory");
        return true;
    }
};

bool inheritedGop318(PE_Video &boot)
{
    constexpr uint64_t first = 0xfc400000;
    constexpr uint64_t end = first + 0x02b00000;
    if (PE_current_console(&boot) || boot.v_width != 1440 || boot.v_height != 3200 ||
        boot.v_depth != 32 || boot.v_offset || boot.v_rotate || boot.v_rowBytes < 1440 * 4 ||
        (boot.v_rowBytes & 3) || boot.v_baseAddr < first || boot.v_baseAddr >= end) {
        return false;
    }
    const uint64_t bytes = end - boot.v_baseAddr;
    return boot.v_rowBytes <= bytes / boot.v_height;
}

bool inheritedGop318()
{
    PE_Video boot{};
    return inheritedGop318(boot);
}

void worker(void *context,wait_result_t) {
    auto *platform=static_cast<IOService *>(context);
    IOSleep(90000);
    if(!__atomic_load_n(&schedulingReturned269,__ATOMIC_ACQUIRE)){
        finish(7);
    }else if(!normal() || !nativeK80(platform)){
        finish(7);
    }else{
        addFlags(4|8|16);store(0,2);store(4,10000);
        uint32_t phase=6;
        // Nine actual snapshots;flat/missing fences and missing readiness remain
        // observations,never converted into a successful hardware/UI verdict.
        for(unsigned n=0;n<ZornManualWire313::Samples;++n){
            if(!normal() || !nativeK80(platform)){phase=7;break;}
            uint32_t values[16]{};zorn26_ui_menu_progress274(values);
            const uint32_t stamp=uptimeMs();
            if(n==0)store(5,stamp);
            const unsigned at=7+17*n;store(at,stamp);
            for(unsigned i=0;i<16;++i)store(at+1+i,values[i]);
            uint32_t touch[ZornManualWire313::TouchWords]{};
            const unsigned begin=ZornManualWire313::PresentWords+n*(1+ZornManualWire313::TouchWords);
            store(begin,zorn26_ft3683_trace313(touch));
            for(unsigned i=0;i<ZornManualWire313::TouchWords;++i)store(begin+1+i,touch[i]);

            store(3,n+1);
            if(n+1<ZornManualWire313::Samples)IOSleep(10000);
        }
        store(6,uptimeMs());
        if(phase==6)addFlags(32);
        finish(phase);
    }
    platform->release();
    (void)thread_terminate(current_thread());panic("K80 manual observation worker termination returned");
}
}
extern "C" bool zorn26_read_display_gcc325(IOService *platform, uint32_t &value)
{
    if (!normal() || !nativeK80(platform)) return false;
    DisplayRead318 window;
    return window(ZornDisplayTiming318::Window::Gcc, 0, value);
}

namespace {
uint32_t vigGeometry475[ZornVigMediaGeometry::Words]{};
uint32_t vigGeometryPublished475 = 0;
}

namespace {
uint32_t qseedRoundTrip476[ZornQseedRoundTrip::Words]{};
uint32_t qseedRoundTripPublished476 = 0;
uint32_t qseedTrace477[ZornQseedTrace477::Words]{};
uint32_t postRefresh479[ZornPostAutoRefresh479::Words]{};
uint32_t postRefreshPublished479 = 0;
// One ordinary display worker publishes immutable slots for the bounded boot.
uint32_t cadenceSamples570[300][ZornPostAutoRefresh479::Words]{};
unsigned cadenceCount570 = 0;
void recordCadence570(const uint32_t (&sample)[ZornPostAutoRefresh479::Words])
{
    const unsigned count = __atomic_load_n(&cadenceCount570, __ATOMIC_RELAXED);
    if (count >= 300) return;
    memcpy(cadenceSamples570[count], sample, sizeof(sample));
    __atomic_store_n(&cadenceCount570, count + 1, __ATOMIC_RELEASE);
}
uint32_t autoCadence508[12]{};
uint32_t autoCadencePublished508 = 0;
uint32_t twoTeLive510[8]{};
uint32_t twoTeFault512[10]{};
uint32_t twoTeLivePublished510 = 0;

}

extern "C" bool zorn26_cadence_sample570(unsigned index, uint32_t (&sample)[ZornPostAutoRefresh479::Words])
{
    if (index >= __atomic_load_n(&cadenceCount570, __ATOMIC_ACQUIRE)) return false;
    memcpy(sample, cadenceSamples570[index], sizeof(sample));
    return true;
}

extern "C" bool zorn26_auto_cadence_snapshot524(uint32_t (&out)[12])
{
    if (!__atomic_load_n(&autoCadencePublished508, __ATOMIC_ACQUIRE)) return false;
    memcpy(out, autoCadence508, sizeof(out));
    return true;
}

extern "C" bool zorn26_two_te_live_snapshot510(uint32_t (&out)[8])
{
    if (!__atomic_load_n(&twoTeLivePublished510, __ATOMIC_ACQUIRE)) return false;
    memcpy(out, twoTeLive510, sizeof(out));
    return true;
}

extern "C" bool zorn26_two_te_fault_snapshot512(uint32_t (&out)[10])
{
    if (!__atomic_load_n(&twoTeLivePublished510, __ATOMIC_ACQUIRE) || !twoTeFault512[0]) return false;
    memcpy(out, twoTeFault512, sizeof(out));
    return true;
}

extern "C" bool zorn26_post_refresh_snapshot479(uint32_t (&out)[ZornPostAutoRefresh479::Words])
{
    if (!__atomic_load_n(&postRefreshPublished479, __ATOMIC_ACQUIRE)) return false;
    memcpy(out, postRefresh479, sizeof(out));
    return true;
}

extern "C" bool zorn26_qseed_trace477(uint32_t (&out)[ZornQseedTrace477::Words])
{
    if (!__atomic_load_n(&qseedRoundTripPublished476, __ATOMIC_ACQUIRE)) return false;
    memcpy(out, qseedTrace477, sizeof(out));
    return true;
}

extern "C" bool zorn26_qseed_snapshot476(uint32_t (&out)[ZornQseedRoundTrip::Words])
{
    if (!__atomic_load_n(&qseedRoundTripPublished476, __ATOMIC_ACQUIRE)) return false;
    memcpy(out, qseedRoundTrip476, sizeof(out));
    return true;
}

extern "C" bool zorn26_vig_geometry_snapshot475(uint32_t (&out)[ZornVigMediaGeometry::Words])
{
    if (!__atomic_load_n(&vigGeometryPublished475, __ATOMIC_ACQUIRE)) return false;
    memcpy(out, vigGeometry475, sizeof(out));
    return true;
}

extern "C" void zorn26_capture_held_dpu335(
    IOService *platform, uint32_t (&out)[ZornDisplayHeldTiming335::Words])
{
    PE_Video video{};
    if (!normal() || !nativeK80(platform) || !inheritedGop318(video) ||
        video.v_baseAddr > UINT32_MAX || video.v_rowBytes > UINT32_MAX) return;

    using ZornDisplayClockRead334::Bank;
    DisplayRead318 mmio;
    auto clock = [&](Bank bank, uint32_t offset, uint32_t &value) {
        return bank == Bank::Gcc ? mmio.readGccDisplay(offset, value) :
            mmio(ZornDisplayTiming318::Window::DisplayClock, offset, value);
    };
    auto intf = [&](uint32_t offset, uint32_t &value) {
        return mmio(ZornDisplayTiming318::Window::Interface, offset, value);
    };
    auto mdp = [&](uint32_t offset, uint32_t &value) { return mmio.readDpu(offset, value); };
    ZornDisplayHeldTiming335::observe(clock, intf, mdp, uptimeMs,
        [](uint32_t ms) { IOSleep(ms); }, uint32_t(video.v_baseAddr), uint32_t(video.v_rowBytes), out);
    using namespace ZornDisplayHeldTiming335;
    namespace Smmu = ZornDisplaySmmu336;
    const auto observed = uint32_t(ZornDisplayTiming318::Result::Observed);
    if (out[RouteStatus] != observed || !out[ActiveCtl] || !out[ActiveFetch]) return;
    uint32_t smmu[Smmu::Words]{};
    uint32_t lease[ZornDisplayClockRead334::Words]{};
    if (checkedClock(clock, lease) != Result::Observed) return;
    zorn26_sample_apps_display_smmu336(smmu);
    if (checkedClock(clock, lease) != Result::Observed) {
        out[Used] = Smmu::Changed;
        return;
    }
    for (unsigned i = 0; i < Smmu::Words; ++i) out[Used + i] = smmu[i];
    if (out[ActiveCtl] == 1 && out[ActiveFetch] == 0x30000) {
        vigGeometry475[0] = ZornVigMediaGeometry::sample(
            [&] { return checkedClock(clock, lease) == Result::Observed; }, mdp, vigGeometry475);
        __atomic_store_n(&vigGeometryPublished475, 1u, __ATOMIC_RELEASE);
    }
}

extern "C" void zorn26_observe_scanout_alias345(IOService *platform, uint32_t (&out)[ZornScanoutAlias345::Words])
{
    PE_Video video{};
    if (!normal() || !nativeK80(platform) || !inheritedGop318(video)) return;
    if (video.v_baseAddr != ZORN_SCANOUT_FRONT || video.v_rowBytes != ZORN_SCANOUT_STRIDE) {
        out[ZornScanoutAlias345::Status] = ZornScanoutKernelGeometryMismatch;
        return;
    }
    ZornScanoutAlias345::observe(out);
}

#ifndef ZORN_SCANOUT_TEST_TE
#define ZORN_SCANOUT_TEST_TE 0
#endif
static_assert(ZORN_SCANOUT_TEST_TE == 0, "manual CTL_START requires explicit no-autorefresh mode");

namespace {
namespace Sync401 = ZornScreenProbeSync401;
Sync401::Plan scanoutPlan401{};
uint32_t scanoutPlanPublished401 = 0;
uint32_t scanoutLoss431[7]{};
uint32_t scanoutLossPublished431 = 0;

// The one display worker writes the payload before publishing its restored session.
struct DsiBusyTiming498 {
    uint32_t count = 0, observed = 0, readFailures = 0, toBusyUs = 0, busyToDoneUs = 0;

    uint32_t tearPhases[5]{};
    void note(uint32_t busyPlusOne, uint32_t readFailed, uint32_t donePlusOne, uint32_t phase)
    {
        constexpr auto maxAttempts = ZornSustainedScanout400::MaxAttempts;
        constexpr auto maxUs = ZornDpuCommandTransfer339::DeadlineUs;
        static_assert(uint64_t(maxAttempts) * maxUs <= UINT32_MAX);
        ++count;
        if (readFailed) {
            ++readFailures;
        } else if (busyPlusOne && busyPlusOne <= donePlusOne && donePlusOne <= maxUs) {
            ++observed;
            ++tearPhases[phase < 5 ? phase : 0];
            toBusyUs += busyPlusOne - 1;
            busyToDoneUs += donePlusOne - busyPlusOne;
        }
    }
};
uint32_t dsiBusyPublished498 = 0;
uint32_t dsiBusyOutput498[11]{};


// The ordinary compositor publishes this coherent record after drawing and
// releasing the source lease. This checks readiness, not panel completion.
uint32_t ordinaryCopy474(const uint32_t (&record)[16])
{
    const auto producer = record[2];
    const auto tail = record[4];
    const auto copied = record[12];
    if (record[0] != 2 || !record[1] || !producer || record[3] != 2 || !tail ||
        record[5] != tail || producer > tail || !record[6] || !record[7] ||
        record[8] != 1 || record[9] != 1 || record[10] != 1 || !copied ||
        copied - 1 != record[11] || record[13] != 1125 || record[14] != 2436 ||
        record[15] < producer || record[15] > tail) return 0;
    return copied;
}

// Zero means no safe window. When the optional ScreenProbe lead does
// not fit, an ordinary presentation session may start immediately.
uint64_t ordinaryStart504(uint64_t now, uint64_t deadline, uint64_t reserve)
{
    if (!now || now >= deadline || deadline - now < reserve) return 0;
    return deadline - now - reserve >= Sync401::LeadUs ? now + Sync401::LeadUs : now;
}

// Ordinary presentation may run between ownership checks. The
// original front buffer remains selected. All cadence writes and their
// drain polls run with the writer locked and the display lease held.
template<class Port, class Wait, class Copy, class OwnsFront>
bool compareOrdinaryCadence524(Port &port, uint64_t deadline, Wait wait, Copy copy,
                               OwnsFront ownsFront, uint32_t (&out)[12], bool freshNative = false,
                               void (*activated)(uint64_t, unsigned) = nullptr,
                               bool (*clientActive)() = nullptr, bool admitOnCopy = false, bool alreadyArmed = false)
{
    namespace P = ZornK80AutorefreshPeriod347;
    namespace S = ZornPostAutoRefresh479;
    struct OrdinaryPort {
        Port &port;
        Wait &wait;
        OwnsFront &ownsFront;
        bool valid = true;
        bool lease() { return valid && port.lease(); }
        bool readIntf(uint32_t reg, uint32_t &value) { return port.readIntf(reg, value); }
        uint64_t nowUs() { return port.nowUs(); }
        void delayMs(unsigned ms) {
            const uint64_t stop = port.nowUs() + uint64_t(ms) * 1000;
            for (;;) {
                const auto before = port.nowUs();
                if (before >= stop) break;
                const auto left = (stop - before + 999) / 1000;
                wait(unsigned(left < 1000 ? left : 1000));
                if (!ownsFront() || port.nowUs() <= before) {
                    valid = false;
                    break;
                }
                if (port.nowUs() >= stop) break;
            }
        }
    } ordinary{port, wait, ownsFront};
    uint32_t baseline[S::Words]{}, fast[S::Words]{};
    // The admitted native client already delivered two ordinary copies.
    // Its first frame need not wait for a diagnostic inherited-period sample.
    bool sampled = true;
    if (!admitOnCopy) {
        bool lateBaseline = false;
        sampled = S::sample(ordinary, baseline, copy, P::Inherited, S::SampleMs, &lateBaseline);
        while (lateBaseline && freshNative && clientActive && clientActive() && ordinary.valid && ownsFront()) {
            const auto stamp = port.nowUs();
            // Reserve the full new sample and the unchanged arm/restore budget.
            if (stamp >= deadline || deadline - stamp < 5500000) break;
            sampled = S::sample(ordinary, baseline, copy, P::Inherited, S::SampleMs, &lateBaseline);
        }
    }
    if (!ordinary.valid || !ownsFront()) return freshNative; // No period change has been attempted.
    const auto now = port.nowUs();
    if ((clientActive && !clientActive()) || !sampled || now >= deadline || deadline - now < 4500000) return true;
    const uint32_t targetConfig = zorn26TargetAutoRefreshConfig();
    if (!alreadyArmed) {
        const auto entered = P::change(port, P::Inherited, targetConfig);
        if (entered.state != P::State::Applied) return !entered.keepResources;
    }
    const uint64_t armed = port.nowUs();
    const uint64_t budgetMs = armed < deadline && deadline - armed >= 3500000
        ? (deadline - armed - 3500000) / 1000 : 0;
    const unsigned holdMs = unsigned(budgetMs < 120000 ? budgetMs : 120000);
    if (activated) activated(armed, holdMs);
    bool observed = false;
    if (clientActive) {
        while (clientActive()) {
            const uint64_t stamp = port.nowUs();
            if (stamp >= deadline || deadline - stamp < 4500000) break;
            if (stamp >= 290000000ULL) {
                ordinary.delayMs(1000);
                if (!ordinary.valid || !ownsFront()) break;
                continue;
            }
            uint32_t interval[S::Words]{};
            bool lateWindow = false;
            if (!S::sample(ordinary, interval, copy, targetConfig, S::SampleMs, &lateWindow)) {
                if (lateWindow) continue;
                break;
            }
            recordCadence570(interval);
            for (unsigned i = 0; i < S::Words; ++i) fast[i] = interval[i];
            observed = true;
        }
    } else {
        observed = holdMs >= S::SampleMs &&
            S::sample(ordinary, fast, copy, targetConfig, holdMs);
    }
    if (alreadyArmed || !ordinary.valid || !ownsFront() || P::change(port, targetConfig, P::Inherited).state != P::State::Applied)
        return false;
    if (observed) {
        const uint32_t pair[] = {
            baseline[S::BeginUs], baseline[S::EndUs], baseline[S::InterfaceFrames], baseline[S::MdpFrames],
            fast[S::BeginUs], fast[S::EndUs], fast[S::InterfaceFrames], fast[S::MdpFrames],
            baseline[S::CopiedBefore], baseline[S::CopiedAfter], fast[S::CopiedBefore], fast[S::CopiedAfter]
        };
        for (unsigned i = 0; i < 12; ++i) out[i] = pair[i];
        if (admitOnCopy) {
            out[1] = uint32_t(now);
            out[2] = uint32_t(armed);
        }
    }
    return true;
}

struct TwoTeLive510 {
    ZornDpuAutoRefreshTransfer340::TearArmWindow arm{};
    uint32_t entry = 0, exit = 0, attempts = 0, completed = 0, refused = 0;
    uint32_t firstUs = 0, lastUs = 0;
    uint32_t fault[10]{};
    bool tried = false, active = false;

    // Only the GOP writer can change cadence after a fully retired transfer.
    template<class Port>
    bool bothPipesOwned(Port &port, const ZornScanoutFlipOwnership348::Ownership &buffers) const
    {
        namespace C = ZornDpuCommandTransfer339;
        const uint32_t shown = buffers.shown().to;
        uint32_t first = 0, second = 0;
        return shown && buffers.writableAddress() && port.lease() &&
               port.readMdp(C::Vig0Source, first) && port.readMdp(C::Vig1Source, second) &&
               first == shown && second == shown;
    }

    template<class Port>
    bool stop(Port &port, const ZornScanoutFlipOwnership348::Ownership &buffers)
    {
        namespace P = ZornK80AutorefreshPeriod347;
        if (!active) return true;
        if (!bothPipesOwned(port, buffers)) return false;
        exit = uint32_t(P::change(port, P::Comparison, P::Manual, true).state);
        active = exit != uint32_t(P::State::Applied);
        return !active;
    }

    template<class Port>
    bool start(Port &port, const ZornScanoutFlipOwnership348::Ownership &buffers, uint64_t stopUs)
    {
        namespace P = ZornK80AutorefreshPeriod347;
        namespace A = ZornDpuAutoRefreshTransfer340;
        tried = true;
        const auto now = port.nowUs();
        uint32_t initialLine = 0;
        // Calibrate on the inherited TE source before changing QSEED/cadence;
        // require the same initial line with both scanout slots immutable.
        if (!arm.safeLines || now >= stopUs || stopUs - now < 120000 ||
            !port.readIntf(A::TearCounterInit, initialLine) || initialLine != arm.initialLine) {
            arm = {};
            return true;
        }
        if (!bothPipesOwned(port, buffers)) {
            arm = {};
            return false;
        }
        const auto entered = P::change(port, P::Manual, P::Comparison, true);
        entry = uint32_t(entered.state);
        active = entered.state == P::State::Applied;
        if (!active) arm = {};
        return active || !entered.keepResources;
    }

    void note(uint32_t completionUs, bool uncertain)
    {
        ++attempts;
        if (completionUs) {
            if (!completed) firstUs = completionUs;
            lastUs = completionUs;
            ++completed;
        } else if (!uncertain) {
            ++refused;
        }
    }
};

bool ordinaryWindow474(uint32_t publication, uint64_t now, uint64_t deadline,
                       uint64_t reserve)
{
    return publication == 1 && now < deadline && reserve <= deadline - now;
}

uint32_t ordinaryCopySnapshot474()
{
    uint32_t record[16]{};
    for (unsigned attempt = 0; attempt < 32u; ++attempt) {
        if (zorn26_present_snapshot245(record)) {
            const auto copy = ordinaryCopy474(record);
            if (copy) return copy;
            __atomic_fetch_or(&zorn_dpu_qseed_copy_diag, 16u, __ATOMIC_RELAXED);
        } else {
            __atomic_fetch_or(&zorn_dpu_qseed_copy_diag, 8u, __ATOMIC_RELAXED);
        }
        IODelay(100);
    }
    return 0;
}

bool buildQseedK80478(const uint32_t (&geometry)[ZornVigMediaGeometry::Words],
                       uint64_t bytes, ZornQseedScanout::Configuration &output)
{
    namespace Q = ZornQseedScanout;
    Q::Configuration plan{};
    // build() restricts this path to both K80 VIGs with scaler version 0x3003.
    if (!Q::build(geometry, bytes, plan)) return false;
    for (unsigned pipe = 0; pipe != 2; ++pipe) {
        const auto opMode = ZornDpuHandoff321::PipeOffsets[pipe] + ZornVigMediaGeometry::Qseed + 0x04;
        auto &operation = plan.pipes[pipe][Q::PipeRegisters - 1];
        if (operation.offset != opMode || operation.value != 0xa0034401u) return false;
        // MiCode programs one bit from blend_cfg at bit 31. The K80 v477
        // first-fault readback cleared that bit with all other bits intact.
        operation.value &= ~(1u << 31);
    }
    output = plan;
    return true;
}
template<class Port>
bool switchQseed480(Port &port, ZornGopLiveSession348::Session &session, uint64_t sequence,
                    uint32_t swap, uint32_t target, uint64_t queued, uint64_t ready, uint64_t deadline,
                    const ZornQseedScanout::Configuration &from, const ZornQseedScanout::Configuration &to,
                    uint32_t (&result)[ZornDpuCommandTransfer339::Words],
                    ZornDpuCommandTransfer339::Notice notice, void *noticeContext)
{
    namespace Q = ZornQseedRoundTrip;
    ZornQseedTrace477::Trace<Port> trace(port, qseedTrace477);
    trace.begin(target);
    struct Transition {
        ZornQseedTrace477::Trace<Port> &trace;
        const ZornQseedScanout::Configuration &from, &to;
    } transition{trace, from, to};
    port.qseedTrace = &trace;
    port.scaleContext = &transition;
    port.programScale = [](void *context) {
        auto &state = *static_cast<Transition *>(context);
        if (!Q::matches(state.trace, state.from)) return false;
        qseedRoundTrip476[Q::Retain] = 1;
        for (const auto &pipe : state.to.pipes)
            for (const auto &reg : pipe)
                if (!state.trace.writeScale(reg.offset, reg.value)) return false;
        return Q::matches(state.trace, state.to);
    };
    const bool complete = ZornK80ManualLive445::present(port, session.buffers, sequence, swap, target,
        queued, ready, deadline, result, notice, noticeContext);
    port.programScale = nullptr;
    port.scaleContext = nullptr;
    port.qseedTrace = nullptr;
    if (!complete) return false;
    if (Q::matches(trace, to)) return true;
    session.buffers.markUncertain();
    return false;
}

}

extern "C" int zorn26_screen_probe_window450 SYSCTL_HANDLER_ARGS
{
    (void)oidp;
    (void)arg1;
    (void)arg2;
    if (req->newptr) return EPERM;
    const uint64_t unique = req->oldptr && req->p ? proc_uniqueid(req->p) : 0;
    if (!__atomic_load_n(&scanoutPlanPublished401, __ATOMIC_ACQUIRE)) {
        if (unique) planEvent448(unique, ZornScreenPlanWaiting448);
        return ENOENT;
    }
    const int result = SYSCTL_OUT(req, &scanoutPlan401, sizeof(scanoutPlan401));
    if (unique) planEvent448(unique, result ? ZornScreenPlanCopyFailed448 : ZornScreenPlanDelivered448);
    return result;
}

extern "C" bool zorn26_scanout_loss_snapshot431(uint32_t (&out)[7])
{
    if (!__atomic_load_n(&scanoutLossPublished431, __ATOMIC_ACQUIRE)) return false;
    memcpy(out, scanoutLoss431, sizeof(out));
    return true;
}

extern "C" bool zorn26_dsi_busy_snapshot498(uint32_t (&out)[11])
{
    if (!__atomic_load_n(&dsiBusyPublished498, __ATOMIC_ACQUIRE)) return false;
    memcpy(out, dsiBusyOutput498, sizeof(out));
    return true;
}

extern "C" uint32_t zorn26_live_scanout_period381()
{
    return ZORN_SCANOUT_TEST_TE;
}

extern "C" void zorn26_run_live_scanout348(
    IOService *platform, const uint32_t (&held)[ZornDisplayHeldTiming335::Words],
    uint32_t (&out)[ZornScanoutTrace348::Words], uint64_t deadline, bool clientMayOwn, const uint32_t &publication, uint32_t (&phase)[ZornScanoutPhase349::Words])
{
    namespace H = ZornDisplayHeldTiming335;
    namespace S = ZornDisplaySmmu336;
    namespace T = ZornK80PassiveDsi343;
    namespace R = ZornScanoutTrace348;
    const auto *smmu = held + H::Used;
    __atomic_store_n(&zorn_dpu_qseed_state, 20u, __ATOMIC_RELAXED);
    out[R::Status] = R::RouteUnavailable;
    const uint32_t address = held[H::GopAddress], stride = held[H::GopStride];
    if (!normal() || !nativeK80(platform) || held[H::ActiveCtl] != 1 || held[H::ActiveFetch] != 0x30000 ||
        smmu[S::State] != S::Observed || address != 0xfc400000 || stride != 5760) return;
    for (unsigned i = 0; i < 2; ++i) {
        const auto *route = smmu + S::Streams + i * S::EntryWords;
        if (route[S::Route] != S::ContextBypass || route[S::Smr] != 0x80021c00 ||
            route[S::S2cr] != 3 || route[S::Slot] != 3) return;
    }

    // Reserve the existing rollback budget against both the owning thread
    // and the declared boot observation limit.
    uint64_t bootLimit = 0;
    nanoseconds_to_absolutetime(Sync401::BootLimitUs * 1000, &bootLimit);
    const uint64_t boardDeadline = deadline;
    // Leave time for native handoff and serial readback within the fixed boot.
    uint64_t reportingLimit = 0;
    nanoseconds_to_absolutetime(245000000ull * 1000, &reportingLimit);
    if (deadline > bootLimit) deadline = bootLimit;
    if (deadline > reportingLimit) deadline = reportingLimit;
    static_assert(ZornSustainedScanout400::WatchReserveUs >= 7000000);
    uint32_t autonomousTrial = 0;
    const bool autonomous = PE_parse_boot_argn("zorn26_autonomous_scanout_trial", &autonomousTrial,
                                              sizeof(autonomousTrial)) && autonomousTrial == 1;
    if (!autonomous) {
        // In the one-shot boot leave 15 s for serial completion and recovery.
        // The actual board lease remains an independent upper bound.
        uint64_t recoveryLimit = 0;
        nanoseconds_to_absolutetime((Sync401::BootLimitUs - 15000000) * 1000, &recoveryLimit);
        deadline = boardDeadline < recoveryLimit ? boardDeadline : recoveryLimit;
        const uint64_t remAdmUs = zorn26_platform_trial_remaining_us();
        if (remAdmUs > 15000000) {
            uint64_t extDeadline = 0;
            clock_interval_to_deadline((remAdmUs - 8000000) / 1000, NSEC_PER_MSEC, &extDeadline);
            if (extDeadline > deadline) deadline = extDeadline;
        }
    }
    // The autonomous diagnostic keeps its full manual transfer budget.
    // Admit a late producer only when the actual session can still fit.
    const uint64_t operationUs = autonomous ? ZornSustainedScanout400::WatchReserveUs +
        ZornSustainedScanout400::DurationUs : 5500000;
    uint64_t reserve = 0;
    nanoseconds_to_absolutetime((operationUs + 2000000) * 1000, &reserve);
    out[R::Status] = R::ProducerDeadline;
    uint32_t firstCopy = 0, readyCopy = 0;
    // A single board worker admits the ordinary writer. Keep the original
    // wall-time budget even if new copies wake it between polling deadlines.
    uint64_t admissionLimit = 0;
    clock_interval_to_deadline(350 * 250, NSEC_PER_MSEC, &admissionLimit);
    while ((!autonomous || out[R::ReadyChecks] < 350) && mach_absolute_time() < admissionLimit) {
        const auto now = mach_absolute_time();
        if (now >= deadline) break;
        const auto ready = __atomic_load_n(&publication, __ATOMIC_ACQUIRE);
        if (ready == 2) {
            out[R::Status] = R::PublicationClosed;
            return;
        }
        ++out[R::ReadyChecks];
        if (ready == 1) {
            const uint64_t epoch = autonomous ? 0 : zorn26_watch_ordinary_copies541();
            const auto copy = ordinaryCopySnapshot474();
            if (!copy) { __atomic_store_n(&zorn_dpu_qseed_state, 21u, __ATOMIC_RELAXED); __atomic_fetch_or(&zorn_dpu_qseed_copy_diag, 1u, __ATOMIC_RELAXED); }
            else if (firstCopy && copy == firstCopy) { __atomic_store_n(&zorn_dpu_qseed_state, 22u, __ATOMIC_RELAXED); __atomic_fetch_or(&zorn_dpu_qseed_copy_diag, 2u, __ATOMIC_RELAXED); }
            if (firstCopy && copy > firstCopy) {
                if (!autonomous) zorn26_stop_watching_copies541();
                readyCopy = copy;
                break;
            }
            if (copy) firstCopy = copy;
            if (!autonomous) {
                uint64_t wake = 0;
                clock_interval_to_deadline(250, NSEC_PER_MSEC, &wake);
                if (wake > admissionLimit) wake = admissionLimit;
                if (wake > deadline) wake = deadline;
                zorn26_wait_ordinary_copy541(epoch, wake);
                zorn26_stop_watching_copies541();
                continue;
            }
        }
        IOSleep(250);
    }
    if (!readyCopy) {
        // A late first frame is not a route failure. Re-open only the ordinary
        // copy observation window. Ownership and display registers remain
        // untouched until two increasing snapshots are observed.
        if (autonomous) return;
        __atomic_store_n(&zorn_dpu_qseed_state, 23u, __ATOMIC_RELAXED);
        if (__atomic_load_n(&publication, __ATOMIC_ACQUIRE) != 1) __atomic_fetch_or(&zorn_dpu_qseed_copy_diag, 4u, __ATOMIC_RELAXED);
        if (deadline > reserve && admissionLimit < deadline - reserve) admissionLimit = deadline - reserve;
        while (!readyCopy && mach_absolute_time() < admissionLimit) {
            if (__atomic_load_n(&publication, __ATOMIC_ACQUIRE) == 2) return;
            const auto now = mach_absolute_time();
            if (now >= deadline || deadline - now <= reserve) break;
            IOSleep(125);
            const auto copy = ordinaryCopySnapshot474();
            if (firstCopy && copy > firstCopy) readyCopy = copy;
            else if (!copy) __atomic_fetch_or(&zorn_dpu_qseed_copy_diag, 1u, __ATOMIC_RELAXED);
            else if (firstCopy && copy == firstCopy) __atomic_fetch_or(&zorn_dpu_qseed_copy_diag, 2u, __ATOMIC_RELAXED);
            else if (copy) firstCopy = copy;
        }
        if (!readyCopy) return;
    }

    struct Port {
        DisplayRead318 mmio{true, true, true};
        bool lease() {
            using ZornDisplayClockRead334::Bank;
            using ZornDisplayTiming318::Window;
            auto read = [&](Bank bank, uint32_t off, uint32_t &value) {
                return bank == Bank::Gcc ? mmio.readGccDisplay(off, value) : mmio(Window::DisplayClock, off, value);
            };
            uint32_t raw[ZornDisplayClockRead334::Words]{};
            if (H::checkedClock(read, raw) != H::Result::Observed) return false;
            const uint32_t offsets[] = {0x04, 0x28, 0x2c, 0x38};
            bool ready = true;
            for (unsigned i = 0; i < 4; ++i) {
                uint32_t value = 0;
                if (!mmio(Window::DisplayClock, offsets[i], value)) return false;
                ready &= ZornDisplayTiming318::clockRunning(value);
            }
            return ready;
        }
        bool readMdp(uint32_t off, uint32_t &value) { return mmio.readDpu(off, value); }
        bool (*programScale)(void *) = nullptr;
        void *scaleContext = nullptr;
        ZornQseedTrace477::Trace<Port> *qseedTrace = nullptr;
        bool writeScale(uint32_t off, uint32_t value) { return lease() && mmio.writeDpuForScale(off, value); }
        bool writeMdp(uint32_t off, uint32_t value) {
            if (!lease()) return false;
            if (off == ZornDpuCommandTransfer339::Vig0Source && programScale && !programScale(scaleContext))
                return false;
            const bool stored = mmio.writeDpuForFlip(off, value);
            if (qseedTrace) qseedTrace->controller(off, value, stored);
            return stored;
        }
        bool readIntf(uint32_t off, uint32_t &value) {
            return mmio(ZornDisplayTiming318::Window::Interface, off, value);
        }
        bool writeIntf(uint32_t off, uint32_t value) {
            return lease() && mmio.writeIntfForCadence(off, value);
        }
        bool readTear(uint32_t off, uint32_t &value) { return mmio.readTear(off, value); }
        bool writeTear(uint32_t off, uint32_t value) { return lease() && mmio.writeTear(off, value); }
        bool readDsi(uint32_t off, uint32_t &value) { return mmio.readDsi(off, value); }
        bool writeDsi(uint32_t off, uint32_t value) { return lease() && mmio.writeDsi(off, value); }
        uint64_t nowUs() {
            uint64_t ns = 0;
            absolutetime_to_nanoseconds(mach_absolute_time(), &ns);
            return ns / 1000;
        }
        void delayMs(unsigned ms) { IOSleep(ms); }
    } port{};
    namespace QA = ZornQseedAdmission26;
    namespace D = ZornDpuAutoRefreshTransfer340;
    namespace P = ZornK80AutorefreshPeriod347;
    auto window = [&] {
        return ordinaryWindow474(__atomic_load_n(&publication, __ATOMIC_ACQUIRE),
                                 mach_absolute_time(), deadline, reserve);
    };
    auto copyReady = [&] {
        uint32_t record[16]{};
        const bool valid = zorn26_present_snapshot245(record);
        const uint32_t copied = valid ? ordinaryCopy474(record) : 0;
        if (copied >= readyCopy) return true;
        const uint32_t reason = valid ? QA::copyFailure(record, copied, readyCopy) : 1u;
        __atomic_fetch_or(&zorn_dpu_qseed_copy_diag, reason, __ATOMIC_RELAXED);
        return false;
    };
    unsigned pendingCopies = 0;
    auto waitForCopy = [&](bool pending = false) {
        if (!window()) return;
        uint64_t wake = 0;
        const auto budget = QA::copyBudget(true, pending ? ++pendingCopies : 0);
        clock_interval_to_deadline(budget.ms, NSEC_PER_MSEC, &wake);
        if (budget.ms > 500 && wake > admissionLimit) wake = admissionLimit;
        if (wake > deadline - reserve) wake = deadline - reserve;
        QA::awaitCopy([&]{ return window() && mach_absolute_time() < wake; },
            zorn26_watch_ordinary_copies541, copyReady,
            [&](uint64_t epoch){ zorn26_wait_ordinary_copy541(epoch, wake); },
            zorn26_stop_watching_copies541, budget.observations);
    };
    // Retry only a missing producer snapshot. After sleeping, re-read the
    // complete route, SMMU and external TE before accepting any new copy.
    for (unsigned pass = 0;; ++pass) {
    {
        using namespace T::Cmd;
        out[R::Status] = R::RouteUnavailable;
        uint32_t ctl = 0, active = 0, fetch = 0, addr0 = 0, addr1 = 0, stride0 = 0, stride1 = 0;
        uint32_t dpu = 0, dsi = 0, dsiControl = 0, dsiLaneStatus = 0;
        bool dsiStopOk = false;
        for (unsigned laneTry = 0; laneTry < 25; ++laneTry) {
            if (port.readDsi(0xa8, dsiLaneStatus) && (dsiLaneStatus & 0x1f1f) == 0x1f1f) {
                dsiStopOk = true;
                break;
            }
            port.delayMs(1);
        }
        if (!port.lease() || !port.readMdp(0, dpu) || dpu != 0xa0000000 ||
            !port.readDsi(0, dsi) || dsi != 0x20080000 ||
            !port.readDsi(4, dsiControl) || dsiControl != 0x1f5 ||
            !dsiStopOk ||
            !port.readMdp(CtlTop, ctl) || !(ctl & (1u << 17)) ||
            !port.readMdp(CtlIntfActive, active) || active != 2 ||
            !port.readMdp(CtlFetchActive, fetch) || fetch != 0x30000 ||
            !port.readMdp(Vig0Source, addr0) || addr0 != address ||
            !port.readMdp(Vig1Source, addr1) || addr1 != address ||
            !port.readMdp(Vig0Stride, stride0) || (stride0 & 0xffff) != stride ||
            !port.readMdp(Vig1Stride, stride1) || (stride1 & 0xffff) != stride) { __atomic_store_n(&zorn_dpu_qseed_state, 24u, __ATOMIC_RELAXED); return; }
        uint32_t current[S::Words]{};
        zorn26_sample_apps_display_smmu336(current);
        if (current[S::State] != S::Observed) return;
        for (unsigned i = 0; i < 2; ++i) {
            const auto *route = current + S::Streams + i * S::EntryWords;
            if (route[S::Route] != S::ContextBypass || route[S::Smr] != 0x80021c00 ||
                route[S::S2cr] != 3 || route[S::Slot] != 3) return;
        }
    }
    uint32_t vsync = 0;
    if (!port.lease() || !port.readIntf(P::TearSyncVsync, vsync) || !(vsync & P::ExternalTe)) { __atomic_store_n(&zorn_dpu_qseed_state, 26u, __ATOMIC_RELAXED); return; }
    out[R::Status] = R::ProducerDeadline;
    const bool copied = ordinaryCopySnapshot474() >= readyCopy;
    const auto verdict = QA::preflight(window(), copied, autonomous, pass);
    if (verdict == QA::Preflight::Accept) break;
    if (verdict == QA::Preflight::Missing) {
        __atomic_store_n(&zorn_dpu_qseed_state, 27u, __ATOMIC_RELAXED);
        return;
    }
    if (verdict == QA::Preflight::Retry) {
        __atomic_fetch_or(&zorn_dpu_qseed_copy_diag, QA::EarlyCopyRetry, __ATOMIC_RELAXED);
        waitForCopy();
        if (window()) continue;
    }
    __atomic_store_n(&zorn_dpu_qseed_state, uint32_t(QA::Closed), __ATOMIC_RELAXED);
    return;
    }
    if (!autonomous) {
        // Both VIGs already scan the GOP. Change only the refresh period.
        uint64_t deadlineNs = 0;
        absolutetime_to_nanoseconds(deadline, &deadlineNs);
        // Admission still uses the board probe deadline. Only an admitted
        // native writer may continue holding the existing board resources.
        // Reserve eight seconds beyond the owner deadline for Recovery. The
        // owner separately reserves drain and post-restore sampling time.
        uint64_t activeDeadlineUs = clientMayOwn ?
            Sync401::BootLimitUs - 8000000 : deadlineNs / 1000;
        if (clientMayOwn) {
            const uint64_t remUs = zorn26_platform_trial_remaining_us();
            if (remUs > 6000000) {
                const uint64_t trialDeadlineUs = port.nowUs() + remUs;
                if (trialDeadlineUs > activeDeadlineUs)
                    activeDeadlineUs = trialDeadlineUs;
            }
        }
        namespace Phase = ZornScanoutPhase349;
        static_assert(QA::WriterBase + Phase::RequestPending == QA::WriterPending);
        static_assert(QA::WriterBase + Phase::Deadline == QA::WriterTimeout);
        uint32_t admission = QA::Waiting;
        auto native = [&](void *writer) {
            namespace G = ZornVigMediaGeometry;
            uint32_t original[G::Words]{};
            auto readGeometry = [&](uint32_t (&record)[G::Words]) {
                return QA::geometry(port, record) == QA::Ready;
            };
            if (!window()) { admission = QA::Closed; return false; }
            if (!copyReady()) { admission = QA::CopyPending; return false; }
            admission = QA::geometry(port, original);
            if (admission != QA::Ready) return false;
            if (!window()) { admission = QA::Closed; return false; }
            bool qseedActive = false;
            ZornQseedScanout::Configuration scaledQseed{}, origQseed{};
            IOMemoryMap *qseedBackMap = nullptr;
            uint32_t wantQseed = 1;
            PE_parse_boot_argn("zorn_dpu_qseed", &wantQseed, sizeof(wantQseed));
            if (!wantQseed || !clientMayOwn)
                __atomic_store_n(&zorn_dpu_qseed_state, clientMayOwn ? QA::Disabled : QA::NoOwner, __ATOMIC_RELAXED);
            if (wantQseed && clientMayOwn) {
                namespace Q = ZornQseedRoundTrip;
                namespace C = ZornDpuCommandTransfer339;
                __atomic_store_n(&zorn_dpu_qseed_state, 1u, __ATOMIC_RELAXED);
                uint32_t mapWords[ZornScanoutAlias345::Words]{};
                uint32_t backCacheOpt = 0;
                ZornScanoutAlias345::observe(mapWords, &qseedBackMap, &backCacheOpt);
                if (!qseedBackMap || !qseedBackMap->getVirtualAddress() ||
                    backCacheOpt != kIOMapWriteCombineCache) {
                    __atomic_store_n(&zorn_dpu_qseed_state, 12u, __ATOMIC_RELAXED);
                    if (qseedBackMap) { qseedBackMap->release(); qseedBackMap = nullptr; }
                } else if (!buildQseedK80478(original, qseedBackMap->getLength(), scaledQseed) ||
                           !Q::snapshot(port, scaledQseed, origQseed) ||
                           !Q::matches(port, origQseed)) {
                    __atomic_store_n(&zorn_dpu_qseed_state, 11u, __ATOMIC_RELAXED);
                    qseedBackMap->release(); qseedBackMap = nullptr;
                } else if (!zorn26_qseed_seed_logical_back(writer,
                               reinterpret_cast<uint8_t *>(qseedBackMap->getVirtualAddress()))) {
                    __atomic_store_n(&zorn_dpu_qseed_state, 13u, __ATOMIC_RELAXED);
                    qseedBackMap->release(); qseedBackMap = nullptr;
                } else {
                    __atomic_store_n(&zorn_dpu_qseed_state, 4u, __ATOMIC_RELAXED);
                    const auto toManual = P::change(port, P::Inherited, P::Manual, true);
                    if (toManual.state != P::State::Applied) {
                        __atomic_store_n(&zorn_dpu_qseed_state, 14u, __ATOMIC_RELAXED);
                        qseedBackMap->release(); qseedBackMap = nullptr;
                        if (toManual.keepResources) {
                            out[R::Retain] = 1; port.mmio.retainControllerMappings(); return true;
                        }
                    } else {
                        struct QTransition { Port &p; const ZornQseedScanout::Configuration &from, &to; } tr{port, origQseed, scaledQseed};
                        port.scaleContext = &tr;
                        port.programScale = [](void *ctx) {
                            auto &st = *static_cast<QTransition *>(ctx);
                            if (!Q::matches(st.p, st.from)) return false;
                            for (const auto &pipe : st.to.pipes)
                                for (const auto &reg : pipe)
                                    if (!st.p.writeScale(reg.offset, reg.value)) return false;
                            return Q::matches(st.p, st.to);
                        };
                        uint32_t xfer[C::Words]{};
                        C::Timing timing{};
                        C::run(port, ZORN_SCANOUT_FRONT, ZORN_SCANOUT_STRIDE, xfer,
                               {ZORN_SCANOUT_BACK, P::Manual, 0, &timing, nullptr, nullptr});
                        port.programScale = nullptr;
                        port.scaleContext = nullptr;
                        if (xfer[C::Status] != C::TransferObserved || xfer[C::Retain] || !Q::matches(port, scaledQseed)) {
                            __atomic_store_n(&zorn_dpu_qseed_state, 100u + xfer[C::Status], __ATOMIC_RELAXED);
                            if (!xfer[C::Retain] && Q::matches(port, origQseed) &&
                                P::change(port, P::Manual, P::Inherited, true).state == P::State::Applied) {
                                qseedBackMap->release(); qseedBackMap = nullptr;
                            } else {
                                out[R::Retain] = 1; port.mmio.retainControllerMappings(); return true;
                            }
                        } else if (!zorn26StartAutoRefreshFromManual(port, zorn26TargetAutoRefreshConfig())) {
                            __atomic_store_n(&zorn_dpu_qseed_state, 16u, __ATOMIC_RELAXED);
                            out[R::Retain] = 1; port.mmio.retainControllerMappings(); return true;
                        } else {
                            zorn26_qseed_set_logical_target(writer,
                                reinterpret_cast<uint8_t *>(qseedBackMap->getVirtualAddress()));
                            qseedActive = true;
                            __atomic_store_n(&zorn_dpu_qseed_state, 7u, __ATOMIC_RELAXED);
                        }
                    }
                }
            }
            auto ownsFront = [&] {
                if (!zorn26_native_writer_ready527(writer) ||
                    __atomic_load_n(&publication, __ATOMIC_ACQUIRE) != 1) return false;
                if (qseedActive) {
                    uint32_t a0 = 0, a1 = 0;
                    return port.lease() && port.readMdp(T::Cmd::Vig0Source, a0) &&
                        port.readMdp(T::Cmd::Vig1Source, a1) && a0 == a1 &&
                        (a0 == ZORN_SCANOUT_BACK || zorn26_dpu_is_slot_iova(a0)) &&
                        ZornQseedRoundTrip::matches(port, scaledQseed);
                }
                uint32_t current[G::Words]{};
                return readGeometry(current) && !memcmp(current, original, sizeof(current));
            };
            auto readScan = [](void *cookie, uint32_t &frames) {
                auto &p = *static_cast<Port *>(cookie);
                uint32_t config = 0;
                return p.lease() && p.readIntf(ZornDpuCommandTransfer339::AutoRefreshConfig, config) &&
                    P::liveConfig(config) && p.readIntf(ZornDpuCommandTransfer339::InterfaceFrames, frames);
            };
            zorn26_begin_native_scan535(&port, readScan, uint32_t(port.nowUs()));
            zorn26_bind_probe([](void *cookie) {
                ZornSurfaceAudit26::probe(ZornSurfaceAudit26::counters, *static_cast<Port *>(cookie),
                    [](uint32_t config) { return P::liveConfig(config); },
                    ZORN_SCANOUT_BACK, ZORN_SCANOUT_STRIDE);
            });
            const bool safe = compareOrdinaryCadence524(port, activeDeadlineUs,
                [&](unsigned ms){ zorn26_ordinary_writer_delay524(writer, ms); },
                ordinaryCopySnapshot474, ownsFront, autoCadence508, true,
                [](uint64_t armed, unsigned holdMs) {
                    // v454 ScreenProbeWindow: 2 s warmup, 10 s measurement, 2 s exit.
                    // Schedule the app inside the verified native interval without
                    // delaying ordinary swaps or extending the display lease.
                    constexpr uint64_t windowUs = 14000000;
                    if (uint64_t(holdMs)*1000 < Sync401::LeadUs + windowUs ||
                        __atomic_load_n(&scanoutPlanPublished401, __ATOMIC_ACQUIRE)) return;
                    scanoutPlan401.plannedUs = armed + Sync401::LeadUs;
                    for (unsigned i = 0; i < sizeof(scanoutPlan401.bootTag); ++i)
                        scanoutPlan401.bootTag[i] = kZornPlatformRecordTrial[i];
                    __atomic_store_n(&scanoutPlanPublished401, 1u, __ATOMIC_RELEASE);
                    screenDisplayStage449(ZornScreenDisplayPlanPublished449);
                }, zorn26_display_client_active533, clientMayOwn, qseedActive);
            const bool restoredZc = zorn26_dpu_finish_scan(safe);
            zorn26_bind_probe(nullptr);
            zorn26_end_native_scan535();
            if (!safe || !restoredZc) {
                out[R::Retain] = 1;
                port.mmio.retainControllerMappings();
                return true;
            }
            if (!autoCadence508[4]) return false;
            __atomic_store_n(&autoCadencePublished508, 1u, __ATOMIC_RELEASE);
            out[R::FinalConfig] = P::Inherited;
            out[R::Status] = R::Restored;
            return false;
        };
        out[R::Status] = R::WriterUnavailable;
        const auto result = QA::run(window, [&](uint32_t attempt, uint32_t first) -> uint32_t {
            admission = QA::Waiting;
            __atomic_store_n(&zorn_dpu_qseed_state, admission, __ATOMIC_RELAXED);
            __atomic_store_n(&zorn_dpu_qseed_attempt, (first << 8) | attempt, __ATOMIC_RELAXED);
            phase[Phase::LockAttempts] = phase[Phase::LockWaitUs] = 0;
            zorn26_with_native_writer527(phase, [](void *cookie, void *writer) {
                return (*static_cast<decltype(native) *>(cookie))(writer);
            }, &native);
            return admission == QA::Waiting ? QA::WriterBase + phase[Phase::AdmitStatus] : admission;
        }, [&](uint32_t why) {
            if (why != QA::CopyPending) { port.delayMs(2); return; }
            waitForCopy(true);
        });
        if (result != QA::Ready) __atomic_store_n(&zorn_dpu_qseed_state, result, __ATOMIC_RELAXED);
        const auto now = port.nowUs();
        if (out[R::Status] == R::Restored && now < activeDeadlineUs && activeDeadlineUs-now >= 2000000 &&
            ZornPostAutoRefresh479::sample(port, postRefresh479, ordinaryCopySnapshot474)) {
            recordCadence570(postRefresh479);
            __atomic_store_n(&postRefreshPublished479, 1u, __ATOMIC_RELEASE);
        }
        return;
    }
    // The retained ScreenProbe opener expects a one-shot read-only plan.
    // Publish only after the ordinary producer and native route pass admission.
    screenDisplayStage449(ZornScreenDisplayPlanEligible449);
    uint64_t deadlineNs = 0;
    absolutetime_to_nanoseconds(deadline, &deadlineNs);
    const uint64_t deadlineUs = deadlineNs / 1000;
    D::TearArmWindow measuredArm{};
    uint32_t calibrationMode = 0;
    // Ordinary presentation owns each command START. Autonomous 2-TE
    // can advance while a completed flip is being attributed to its buffer.
    if (autonomous &&
        port.readIntf(P::Cmd::AutoRefreshConfig, calibrationMode) && calibrationMode == P::Inherited) {
        measuredArm = D::measureTearArmWindow(port, deadlineUs);
        if (!port.readIntf(P::Cmd::AutoRefreshConfig, calibrationMode) || calibrationMode != P::Inherited)
            measuredArm = {};
    }
    const uint64_t scheduleReserveUs = operationUs + 2000000;
    const uint64_t nowUs = port.nowUs();
    if (__atomic_load_n(&scanoutPlanPublished401, __ATOMIC_RELAXED)) return;
    constexpr uint64_t fullReserveUs = ZornSustainedScanout400::DurationUs +
        ZornSustainedScanout400::WatchReserveUs + 2000000;
    const uint64_t fullPlan = ordinaryStart504(nowUs, deadlineUs, fullReserveUs);
    const uint64_t plannedUs = fullPlan ? fullPlan :
        (nowUs < deadlineUs && scheduleReserveUs <= deadlineUs - nowUs ? nowUs : 0);
    if (!plannedUs) return;
    if (plannedUs != nowUs) {
        scanoutPlan401.plannedUs = plannedUs;
        for (unsigned i = 0; i < sizeof(scanoutPlan401.bootTag); ++i)
            scanoutPlan401.bootTag[i] = kZornPlatformRecordTrial[i];
        __atomic_store_n(&scanoutPlanPublished401, 1u, __ATOMIC_RELEASE);
        screenDisplayStage449(ZornScreenDisplayPlanPublished449);

        constexpr unsigned pollMs = 250;
        constexpr unsigned maxPolls = unsigned(Sync401::LeadUs / (pollMs * 1000)) + 1;
        uint64_t windowUs = port.nowUs();
        for (unsigned poll = 0; windowUs < plannedUs && poll < maxPolls; ++poll) {
            if (__atomic_load_n(&publication, __ATOMIC_ACQUIRE) != 1) return;
            const auto remainingMs = unsigned((plannedUs - windowUs + 999) / 1000);
            port.delayMs(remainingMs < pollMs ? remainingMs : pollMs);
            windowUs = port.nowUs();
        }
        if (!Sync401::boardMayStart(windowUs, plannedUs, deadlineUs, scheduleReserveUs)) return;
        screenDisplayStage449(ZornScreenDisplayWindowTimely449);
    }
    if (ordinaryCopySnapshot474() < readyCopy ||
        !ordinaryWindow474(__atomic_load_n(&publication, __ATOMIC_ACQUIRE),
                           mach_absolute_time(), deadline, reserve)) return;
    screenDisplayStage449(ZornScreenDisplayPublicationLive449);

    namespace Live = ZornGopLiveSession348;
    namespace Manual = ZornK80ManualLive445;
    namespace C = Manual::Cmd;
    static constexpr uint32_t liveConfig = P::Manual;
    struct Context {
        Port &port;
        const uint32_t &publication;
        uint64_t ownerDeadline, reserve;
        uint32_t readyCopy;
        IOMemoryMap *mapping = nullptr;
        ZornQseedScanout::Configuration original{}, scaled{};
        DsiBusyTiming498 busy{};
        TwoTeLive510 twoTe{};
    } context{port, publication, deadline, reserve, readyCopy};
    context.twoTe.arm = measuredArm;

    out[R::Status] = R::WriterUnavailable;
    Live::Session session{
        out, phase, &context,
        [](Live::Session &s) {
            auto &c = *static_cast<Context *>(s.context);
            auto &p = c.port;
            namespace A = ZornScanoutPhase349;
            s.phase[A::AdmitStatus] = A::PortUnreadable;
            auto &a = s.phase[A::Vig0Source];
            auto &b = s.phase[A::Vig1Source];
            if (!p.lease() || !p.readMdp(D::Cmd::Vig0Source, a) || !p.readMdp(D::Cmd::Vig1Source, b))
                return false;
            s.phase[A::AdmitStatus] = A::SourceMismatch;
            if (a != ZORN_SCANOUT_FRONT || b != ZORN_SCANOUT_FRONT) return false;
            s.phase[A::AdmitStatus] = A::Admitted;
            s.out[R::Status] = R::MappingUnavailable;
            uint32_t map[ZornScanoutAlias345::Words]{};
            ZornScanoutAlias345::observe(map, &c.mapping, &s.phase[A::SecondBufferCacheOption]);
            if (!c.mapping) return false;
            // The GOP lock and second-buffer mapping may consume the reserve.
            if (ordinaryCopySnapshot474() < c.readyCopy ||
                !ordinaryWindow474(__atomic_load_n(&c.publication, __ATOMIC_ACQUIRE),
                                   mach_absolute_time(), c.ownerDeadline, c.reserve)) {
                s.out[R::Status] = R::ProducerDeadline;
                return false;
            }
            namespace Q = ZornQseedRoundTrip;
            uint32_t geometry[ZornVigMediaGeometry::Words]{};
            geometry[0] = ZornVigMediaGeometry::sample([&] { return p.lease(); },
                [&](uint32_t offset, uint32_t &value) { return p.readMdp(offset, value); }, geometry);
            if (!buildQseedK80478(geometry, c.mapping->getLength(), c.scaled) ||
                !Q::snapshot(p, c.scaled, c.original) || !Q::matches(p, c.original)) {
                qseedRoundTrip476[Q::Status] = Q::SnapshotUnavailable;
                return false;
            }
            screenDisplayStage449(ZornScreenDisplayWindowAdmitted449);
            const auto entry = P::change(p, P::Inherited, liveConfig, true);
            s.out[R::EntryPhase] = uint32_t(entry.state);
            if (entry.state != P::State::Applied) {
                s.out[R::Status] = entry.keepResources ? R::EntryUncertain : R::EntryRefused;
                s.out[R::Retain] = entry.keepResources;
                return false;
            }
            // Carry the latest allowed manual flip into the GOP writer in
            // absolute ticks. Autonomous calibration retains its original window.
            uint64_t rollbackTicks = 0;
            nanoseconds_to_absolutetime((ZornSustainedScanout400::WatchReserveUs + 2000000ull) * 1000,
                                       &rollbackTicks);
            if (!c.twoTe.arm.safeLines && c.ownerDeadline > rollbackTicks) {
                uint64_t handoff = 0;
                clock_interval_to_deadline(65, NSEC_PER_SEC, &handoff);
                const uint64_t latest = c.ownerDeadline - rollbackTicks;
                s.deadline = handoff < latest ? handoff : latest;
            }
            s.back = reinterpret_cast<uint8_t *>(c.mapping->getVirtualAddress());
            qseedRoundTrip476[Q::Status] = Q::Ready;
            return true;
        },
        [](Live::Session &s, uint32_t swap, uint32_t target, uint64_t queued, uint64_t ready,
           uint32_t &guard, D::PendingFlushNotice notice, void *noticeContext) {
            auto &c = *static_cast<Context *>(s.context);
            auto &p = c.port;
            namespace Q = ZornQseedRoundTrip;
            const uint32_t seq = ++s.sustained.attempts;
            if (s.sampleAttempt) ++s.out[R::Attempts];
            uint32_t result[C::Words]{};
            guard = 0;
            const bool first = !s.logicalPresented;
            const bool usingTwoTe = c.twoTe.active;
            bool transferred = false;
            if (usingTwoTe) {
                namespace A = ZornDpuAutoRefreshTransfer340;
                uint32_t refresh[A::Words]{};
                A::TransferFailure fault{};
                transferred = ZornScanoutLive348::present(p, s.buffers, seq, swap, target, queued, ready,
                    refresh, s.deadlineUs, &guard, nullptr, A::Mode::Live, notice, noticeContext,
                    [](uint32_t us) { IODelay(us); }, &fault, &c.twoTe.arm);
                if (!transferred && s.buffers.uncertain()) {
                    const uint32_t words[] = {seq, refresh[A::Status], uint32_t(fault), refresh[A::Evidence],
                        refresh[A::LastDsi], refresh[A::LastTear], refresh[A::LastWriteLine],
                        refresh[A::FrameDelta], refresh[A::MaxGapUs], refresh[A::Polls]};
                    memcpy(c.twoTe.fault, words, sizeof(words));
                }
                result[C::Status] = refresh[A::Status];
                result[C::LatchUs] = refresh[A::LatchUs];
                result[C::CtlUs] = refresh[A::KickoffUs];
                result[C::DsiUs] = refresh[A::DsiUs];
                c.twoTe.note(transferred ? uint32_t(s.buffers.shown().completed) : 0, s.buffers.uncertain());
            } else if (first) {
                transferred = switchQseed480(p, s, seq, swap, target, queued, ready, s.deadlineUs,
                    c.original, c.scaled, result, notice, noticeContext);
            } else {
                transferred = Manual::present(p, s.buffers, seq, swap, target, queued, ready, s.deadlineUs,
                    result, notice, noticeContext);
            }
            if (first) {
                qseedRoundTrip476[Q::Forward] = result[C::Status];
                if (result[C::Status] == C::TransferObserved)
                    qseedRoundTrip476[Q::ForwardUs] = result[C::DsiUs];
                if (transferred) {
                    s.logicalPresented = true;
                    if (c.twoTe.arm.safeLines && !c.twoTe.start(p, s.buffers, s.deadlineUs))
                        s.buffers.markUncertain();
                }
            }
            s.sustained.lastTransfer = result[C::Status];
            if (s.sampleAttempt) s.out[R::LastTransfer] = result[C::Status];
            if (transferred) {
                const auto &shown = s.buffers.shown();
                s.sustained.link.note(shown.programmed, shown.completed, result[C::LatchUs],
                                      result[C::CtlUs], result[C::DsiUs]);
                if (!usingTwoTe)
                    c.busy.note(result[C::BusyUs], result[C::BusyReadFailed], result[C::DsiUs], result[C::TearPhase499]);
                s.sustained.noteCompletion(uint32_t(shown.completed));
                if (s.sampleAttempt) Live::record(s.out, s.buffers.shown());
            } else if (!s.buffers.uncertain()) {
                ++s.sustained.refused;
                if (s.sampleAttempt) ++s.out[R::Refused];
            }
            return transferred;
        },
        [](Live::Session &s, uint8_t *original, void *writer) {
            auto &c = *static_cast<Context *>(s.context);
            auto &p = c.port;
            namespace Q = ZornQseedRoundTrip;
            s.out[R::Status] = R::RestoreUncertain;
            s.out[R::Retain] = 1;
            if (!c.twoTe.stop(p, s.buffers)) return;
            if (s.logicalPresented) {
                const uint32_t target = s.buffers.writableAddress();
                if (!target) return;
                if (!zorn26_restore_optical486(s.writable(original, target), s.visible(original),
                                               s.buffers.shown().to)) return;
                __asm__ volatile("dsb sy" ::: "memory");
                uint32_t transfer[C::Words]{};
                auto ready = p.nowUs();
                const auto seq = uint64_t(s.sustained.attempts) + 1;
                const bool returned = switchQseed480(p, s, seq, 0, target, ready, ready, 0,
                    c.scaled, c.original, transfer, nullptr, nullptr);
                qseedRoundTrip476[Q::Reverse] = transfer[C::Status];
                if (transfer[C::Status] == C::TransferObserved)
                    qseedRoundTrip476[Q::ReverseUs] = transfer[C::DsiUs];
                if (!returned) return;
                s.out[R::RestoreTransfer] = transfer[C::Status];
                s.out[R::RestoreDsiUs] = transfer[C::DsiUs];
                if (target == ZORN_SCANOUT_BACK) {
                    if (s.buffers.writableAddress() != ZORN_SCANOUT_FRONT) return;
                    Live::seed(original, s.back);
                    __asm__ volatile("dsb sy" ::: "memory");
                    uint32_t copied[C::Words]{};
                    ready = p.nowUs();
                    if (!Manual::present(p, s.buffers, seq + 1, 0, ZORN_SCANOUT_FRONT, ready, ready, 0, copied))
                        return;
                }
                if (!s.buffers.originalRestored()) return;
            }
            const auto restored = P::change(p, liveConfig, P::Inherited, true);
            s.out[R::RestorePhase] = uint32_t(restored.state);
            if (restored.state != P::State::Applied) return;
            uint64_t comparisonBudget = 0;
            nanoseconds_to_absolutetime(4000000000ull, &comparisonBudget);
            const auto now = mach_absolute_time();
            if (s.logicalPresented && s.buffers.originalRestored() && now < c.ownerDeadline &&
                c.ownerDeadline - now >= comparisonBudget && Q::matches(p, c.original)) {
                uint32_t primary = 0, secondary = 0;
                if (p.readMdp(C::Vig0Source, primary) && p.readMdp(C::Vig1Source, secondary) &&
                    primary == ZORN_SCANOUT_FRONT && secondary == primary) {
                    uint64_t deadlineNs = 0;
                    absolutetime_to_nanoseconds(c.ownerDeadline, &deadlineNs);
                    auto ownsFront = [&] {
                        return p.lease() && Q::matches(p, c.original) &&
                            p.readMdp(C::Vig0Source, primary) && primary == ZORN_SCANOUT_FRONT &&
                            p.readMdp(C::Vig1Source, secondary) && secondary == primary;
                    };
                    if (!compareOrdinaryCadence524(p, deadlineNs / 1000,
                        [&](unsigned ms) { zorn26_ordinary_writer_delay524(writer, ms); },
                        ordinaryCopySnapshot474, ownsFront, autoCadence508)) return;
                    if (autoCadence508[4]) __atomic_store_n(&autoCadencePublished508, 1u, __ATOMIC_RELEASE);
                }
            }
            s.out[R::FinalConfig] = P::Inherited;
            s.out[R::Retain] = 0;
            s.out[R::Status] = R::Restored;
        }
    };
    session.logical = true;
    (void)zorn26_with_live_gop348(session);
    const auto &twoTe = context.twoTe;
    if (twoTe.tried) {
        const uint32_t report[] = {twoTe.entry, twoTe.exit, twoTe.arm.safeLines, twoTe.attempts,
                                   twoTe.completed, twoTe.refused, twoTe.firstUs, twoTe.lastUs};
        memcpy(twoTeLive510, report, sizeof(report));
        memcpy(twoTeFault512, twoTe.fault, sizeof(twoTeFault512));
        __atomic_store_n(&twoTeLivePublished510, 1u, __ATOMIC_RELEASE);
    }
    const auto &busy = context.busy;
    if (out[R::Status] == R::Restored && !out[R::Retain] && busy.count &&
        busy.count == session.sustained.completed) {
        const uint32_t report[] = {session.sustained.startUs, busy.count, busy.observed,
                                   busy.readFailures, busy.toBusyUs, busy.busyToDoneUs,
                                   busy.tearPhases[0], busy.tearPhases[1], busy.tearPhases[2],
                                   busy.tearPhases[3], busy.tearPhases[4]};
        memcpy(dsiBusyOutput498, report, sizeof(report));
        __atomic_store_n(&dsiBusyPublished498, 1u, __ATOMIC_RELEASE);
    }
    using Q = ZornQseedRoundTrip::Field;
    if (out[R::Retain] && qseedRoundTrip476[Q::Retain])
        qseedRoundTrip476[Q::Status] = ZornQseedRoundTrip::TransferUncertain;
    else if (session.logicalPresented && out[R::Status] == R::Restored) {
        qseedRoundTrip476[Q::Status] = ZornQseedRoundTrip::Restored;
        qseedRoundTrip476[Q::Retain] = 0;
    }
    if (qseedRoundTrip476[Q::Status])
        __atomic_store_n(&qseedRoundTripPublished476, 1u, __ATOMIC_RELEASE);
    if (out[R::Retain]) {
        port.mmio.retainControllerMappings(); // The writable alias remains referenced too.
    } else if (context.mapping) {
        context.mapping->release();
        uint64_t reservePost = 0;
        nanoseconds_to_absolutetime(2000000000ull, &reservePost);
        const auto now = mach_absolute_time();
        if (out[R::Status] == R::Restored && now < deadline && deadline - now >= reservePost &&
            ZornPostAutoRefresh479::sample(port, postRefresh479, ordinaryCopySnapshot474)) {
            __atomic_store_n(&postRefreshPublished479, 1u, __ATOMIC_RELEASE);
        }
    }
}

extern "C" void zorn26_capture_display_clocks334(
    IOService *platform, uint32_t (&out)[ZornDisplayClockRead334::Words])
{
    if (!normal() || !nativeK80(platform) || !inheritedGop318()) return;
    using namespace ZornDisplayClockRead334;
    DisplayRead318 mmio;
    auto read = [&](Bank bank, uint32_t offset, uint32_t &value) {
        return bank == Bank::Gcc ? mmio.readGccDisplay(offset, value) :
            mmio(ZornDisplayTiming318::Window::DisplayClock, offset, value);
    };
    sampleUnderLease(read, out);
}

extern "C" bool zorn26_ui_menu_done313() {return __atomic_load_n(&done269,__ATOMIC_ACQUIRE)!=0;}
extern "C" bool zorn26_ui_menu_capture_ready313(){return zorn26_ui_menu_done313() && mach_absolute_time()>=__atomic_load_n(&captureDeadline270,__ATOMIC_ACQUIRE);}
extern "C" void zorn26_touch_static_gpii362(uint32_t *);
extern "C" void zorn26_touch_smmu_report363(uint32_t *);
extern "C" void zorn26_sample_apps_touch_smmu362(uint32_t *);
extern "C" bool zorn26_ui_menu_snapshot313(uint32_t (&out)[ZornManualWire313::Words]) {
    if(!zorn26_ui_menu_done313())return false;
    for(unsigned i=0;i<ZornManualWire313::Words;++i)out[i]=__atomic_load_n(status269+i,__ATOMIC_RELAXED);
    zorn26_display_live_trace348(out + ZornManualWire313::LiveTraceStart);
    zorn26_touch_smmu_report363(out + ZornManualWire313::TouchRoundTripStart);
    zorn26_touch_static_gpii362(out + ZornManualWire313::TouchGpiStart);
    zorn26_sample_apps_touch_smmu362(out + ZornManualWire313::TouchSmmuStart);
    zorn26_display_live_phase349(out + ZornManualWire313::TouchEnd);
    zorn26_scanout_reservation_snapshot345(out + ZornManualWire313::ScanoutStart);
    zorn26_display_held_timing335(out + ZornManualWire313::HeldTimingStart);
    zorn26_display_resources322(out + ZornManualWire313::ResourcesStart);
    zorn26_display_lease325(out + ZornManualWire313::LeaseStart);
    zorn26_display_clock_state334(out + ZornManualWire313::ClockStart);
    return true;
}
extern "C" void zorn26_ui_menu_schedule313(IOService *platform) {
    if(!normal() || !nativeK80(platform))return;
    uint32_t zero=0;
    if(!__atomic_compare_exchange_n(&scheduled269,&zero,1u,false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE))return;
    store(0,1);addFlags(1);platform->retain();thread_t thread=THREAD_NULL;
    const auto raw=kernel_thread_start(worker,platform,&thread);
    store(1,uint32_t(raw));
    if(raw==KERN_SUCCESS && thread!=THREAD_NULL){thread_deallocate(thread);addFlags(2);}
    else if(raw!=KERN_SUCCESS){platform->release();store(7,uint32_t(raw));finish(7);}
    // Success without a handle does not authorize release/retry;the real worker
    // may still use the retained platform. A missing final packet is incomplete.
    __atomic_store_n(&schedulingReturned269,1u,__ATOMIC_RELEASE);
}
