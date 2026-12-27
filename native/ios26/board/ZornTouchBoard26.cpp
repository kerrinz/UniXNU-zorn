// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "ZornTouchBoard26.h"
#include "ZornFt3683GeniInventory26.h"
#include "ZornFt3683GpiRoute.h"
#include "ZornTouchPacing.h"
#include <machine/machine_routines.h>
#include <kern/sched_prim.h>

OSDefineMetaClassAndStructors(ZornTouchBoard26, OSObject);
namespace {
ZornTouchBoard26 *volatile physicalBusOwner = nullptr;
namespace Geni = ZornFt3683GeniInventory26;
namespace Gpi = ZornFt3683GpiRoute;
uint32_t staticGpii[3] = {UINT32_MAX, UINT32_MAX, UINT32_MAX};
uint32_t staticGpiiReady;
uint32_t geniInventory[Geni::Words]{};
uint32_t smmuRoundTrip363[7]{};
uint32_t smmuRoundTripReady363;

bool normal() {
    return preemption_enabled() && !ml_at_interrupt_context() && ml_get_interrupts_enabled();
}
}

extern "C" void zorn26_touch_static_gpii362(uint32_t *out)
{
    const bool ready = __atomic_load_n(&staticGpiiReady, __ATOMIC_ACQUIRE);
    for (unsigned i = 0; i < 3; ++i) out[i] = ready ? staticGpii[i] : UINT32_MAX;
}

extern "C" bool zorn26_touch_apps_smmu_ready363();
extern "C" void zorn26_touch_apps_smmu_roundtrip370(uint32_t (&)[7], bool (*)(void *), void *);
extern "C" void zorn26_touch_smmu_report363(uint32_t *out)
{
    const bool ready = __atomic_load_n(&smmuRoundTripReady363, __ATOMIC_ACQUIRE);
    for (unsigned i = 0; i < 7; ++i) out[i] = ready ? smmuRoundTrip363[i] : 0;
}

struct ZornTouchBoard26::Storage {
    static void *operator new(size_t, void *p) noexcept { return p; }
    IOService &provider;
    OSObject &exclusiveOwner;
    Status status;
    bool stopRequested = false;
    ZornTouchIdBus bus;
    ZornTouchHost26 *host = nullptr;
    // The six provider descriptors are used by both GPIO capture and the
    // transport. The existing read-only clock, engine and display inventory
    // remains separate from the six writable GPIO pages.
    struct Reader {
        static constexpr unsigned MaxPages = 4 + 9 + 7 + 2 + 2;
        IOMemoryDescriptor *gpioDescriptors[6] = {};
        IOMemoryMap *gpioMaps[6] = {};
        uint32_t pages[MaxPages] = {};
        IODeviceMemory *memory[MaxPages] = {};
        IOMemoryMap *maps[MaxPages] = {};
        unsigned count = 0;
        static bool readPage(IOMemoryMap *map,uint32_t page,uint32_t offset,uint32_t &value) {
            if(!map || map->getPhysicalAddress()!=page || map->getLength()!=4096)return false;
            const uintptr_t base=map->getVirtualAddress();
            if(!base || (base&3u) || base>UINTPTR_MAX-offset)return false;
            value=*reinterpret_cast<volatile uint32_t *>(base+offset);
            __asm__ volatile("dsb sy" ::: "memory");
            return true;
        }
        bool read(uint32_t address, uint32_t &value) {
            return ZornTouch::allowed(address) && readMapped(address, value);
        }
        bool readGeni(uint32_t address, uint32_t &value) {
            return Geni::allowed(address) && readMapped(address, value);
        }
        bool readMapped(uint32_t physical, uint32_t &value) {
            if (physical & 3) return false;
            const uint32_t page = physical & ~0xfffu;
            const uint32_t offset = physical - page;
            for(unsigned pin=0;pin<6;++pin){
                if(page!=0xf100000u+ZornTouch::pins[pin]*0x1000u)continue;
                auto *descriptor=gpioDescriptors[pin];
                if(!gpioMaps[pin])gpioMaps[pin]=descriptor->map(kIOMapInhibitCache);
                auto *map=gpioMaps[pin];
                if(!map || map->getMemoryDescriptor()!=descriptor)return false;
                return readPage(map,page,offset,value);
            }
            unsigned i = 0;
            while (i < count && pages[i] != page) ++i;
            if (i == count) {
                if (count == MaxPages) return false;
                ++count; pages[i] = page;
                memory[i] = IODeviceMemory::withRange(page, 4096);
                maps[i] = memory[i] ? memory[i]->map(kIOMapReadOnly | kIOMapInhibitCache) : nullptr;
            }
            return readPage(maps[i],page,offset,value);
        }
    } reader;
    Storage(IOService &p, OSObject &o) : provider(p), exclusiveOwner(o) {}
};

IOReturn ZornTouchBoard26::create(IOService &provider, OSObject &exclusive,
                                 IOMemoryDescriptor *const (&gpio)[6],ZornTouchBoard26 *&out) {
    if (out || !normal()) return kIOReturnBadArgument;
    for(auto *descriptor:gpio)if(!descriptor)return kIOReturnBadArgument;
    auto *owner = new ZornTouchBoard26;
    if (!owner) return kIOReturnNoMemory;
    if (!owner->init()) { owner->release(); return kIOReturnNoMemory; }
    // Partial creation survives before any real caller/resource borrow.
    owner->retain(); owner->pinned_ = true; out = owner;
    provider.retain(); exclusive.retain();
    owner->gate_ = IOLockAlloc();
    if (!owner->gate_) return kIOReturnNoMemory;
    void *memory = IOMallocZero(sizeof(Storage));
    if (!memory) return kIOReturnNoMemory;
    owner->storage_ = new(memory) Storage(provider, exclusive);
    for(unsigned i=0;i<6;++i){
        gpio[i]->retain();
        owner->storage_->reader.gpioDescriptors[i]=gpio[i];
    }
    owner->storage_->status.phase = Phase::Retained;
    return kIOReturnSuccess;
}

ZornTouchBoard26::Status ZornTouchBoard26::start(unsigned mode,uint32_t limit)
{return startMode(mode,{false,limit});}
ZornTouchBoard26::Status ZornTouchBoard26::startContinuous(unsigned mode)
{return startMode(mode,{true,0});}
ZornTouchBoard26::Status ZornTouchBoard26::startMode(unsigned mode,ZornTouchRunPolicy26 policy) {
    if (!storage_ || !gate_ || !normal()) return {};
    ZornTouchPacing::Settings pacing;
    if (!policy.valid() || !ZornTouchPacing::select(mode, pacing)) return readStatus();
    auto &s = *storage_;
    IOLockLock(gate_);
    if (s.status.attempted || s.stopRequested) {
        IOLockUnlock(gate_); return readStatus();
    }
    s.status.attempted = true;
    // This source-local claim excludes only other instances of this owner;
    // it is not a hardware lease or an external GPIO-controller reservation.
    ZornTouchBoard26 *empty = nullptr;
    if (!__atomic_compare_exchange_n(&physicalBusOwner, &empty, this, false,
                                     __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
        s.status.phase = Phase::BusRefused;
        IOLockUnlock(gate_); return readStatus();
    }
    s.status.phase = Phase::Capturing;
    IOLockUnlock(gate_);
    struct ReadGeniPort {
        Storage::Reader &reader;
        bool read(uint32_t address, uint32_t &value) { return reader.readGeni(address, value); }
    } port{s.reader};
    Geni::capture(port, geniInventory);

    // The platform stages root inputs before creating this worker. UFS
    // publishes the aperture later, after its initializer returns. Bound
    // the observation before sampling quiescence or touching GPIO.
    for (unsigned i = 0; i < 250 && !zorn26_touch_apps_smmu_ready363(); ++i) {
        IOLockLock(gate_);
        const bool stopped = s.stopRequested;
        IOLockUnlock(gate_);
        if (stopped) return readStatus();
        IOSleep(20);
    }
    ZornTouch::Snapshot capture;
    const unsigned captured = ZornTouch::capture(s.reader, capture);
    IOLockLock(gate_);
    s.status.capture = capture; s.status.captureReturned = true;
    s.status.phase = captured ? Phase::CaptureRefused : Phase::PreparingBus;
    const bool stop = s.stopRequested;
    IOLockUnlock(gate_);
    if (captured || stop) return readStatus();

    // Reuse the actual K80 preparation and its live GENI/GPI/owned-pin gates,
    // latch-before-direction/reset sequence. Do not borrow houji TouchCom.
    s.bus.cooperateEvery = pacing.cooperateBytes;
    struct StaticGpiPort {
        Storage::Reader &reader;
        uint32_t (&config)[3];
        bool read(uint32_t address, uint32_t &value)
        {
            for (unsigned i = 0; i < 3; ++i) {
                if (address != Gpi::ContextRegisters[i]) continue;
                if (!reader.readMapped(address, value)) return false;
                config[i] = value;
                return true;
            }
            return false;
        }
    } gpiPort{s.reader, staticGpii};
    const bool engineReadable = geniInventory[Geni::Status] >= Geni::BusyOrDmaMode;
    const bool staticIdle = engineReadable && Gpi::staticGpiiUnallocated(gpiPort);
    __atomic_store_n(&staticGpiiReady, 1u, __ATOMIC_RELEASE);
    bool lostQuiescence = false;
    if (staticIdle && ZornTouchIdBus::engineQuiescent(capture) && s.bus.idleGpi()) {
        struct Admission { Storage &storage; IOLock *gate; bool &lost; };
        Admission admission{s, gate_, lostQuiescence};
        zorn26_touch_apps_smmu_roundtrip370(smmuRoundTrip363, [](void *cookie) {
            auto &ctx = *static_cast<Admission *>(cookie);
            IOLockLock(ctx.gate);
            const bool stopped = ctx.storage.stopRequested;
            IOLockUnlock(ctx.gate);
            ZornTouch::Snapshot current;
            uint32_t config[3]{};
            StaticGpiPort fresh{ctx.storage.reader, config};
            const bool ready = !stopped && !ZornTouch::capture(ctx.storage.reader, current) &&
                ZornTouchIdBus::engineQuiescent(current) && Gpi::staticGpiiUnallocated(fresh) &&
                ctx.storage.bus.idleGpi();
            ctx.lost = !ready;
            return ready;
        }, &admission);
        __atomic_store_n(&smmuRoundTripReady363, 1u, __ATOMIC_RELEASE);
    }
    IOLockLock(gate_);
    const bool stopAfterSmmu = s.stopRequested;
    IOLockUnlock(gate_);
    // A retained translation or IRQ can still have a live owner. Leave the
    // GPIO and GPI masters untouched until the watchdog returns to Recovery.
    ZornTouch::Snapshot gpioCapture;
    uint32_t gpioConfig[3]{};
    StaticGpiPort gpioPort{s.reader, gpioConfig};
    const unsigned prepared = staticIdle && smmuRoundTrip363[0] != 3 && !stopAfterSmmu &&
        !lostQuiescence && !ZornTouch::capture(s.reader, gpioCapture) && Gpi::staticGpiiUnallocated(gpioPort)
        ? s.bus.prepare(gpioCapture, s.reader.gpioMaps) : 11;
    IOLockLock(gate_);
    s.status.preparationRaw = prepared; s.status.preparationReturned = true;
    s.status.phase = prepared ? Phase::BusRefused : Phase::Identifying;
    const bool stoppedAfterPrepare = s.stopRequested;
    IOLockUnlock(gate_);
    if (prepared || stoppedAfterPrepare) return readStatus();
    const uint8_t commands[3] = {0xa3, 0x9f, 0xa6};
    uint8_t values[3] = {};
    for (unsigned i = 0; i < 3; ++i) {
        IOLockLock(gate_); const bool requested = s.stopRequested; IOLockUnlock(gate_);
        if (requested) return readStatus();
        ZornFt::ReadResult actual = {};
        const unsigned raw = ZornFt::readIdentity(s.bus, commands[i], values[i], actual);
        IOLockLock(gate_);
        s.status.identity[i] = values[i]; s.status.identityResult[i] = actual;
        s.status.identityReadsReturned = i + 1;
        if (raw) s.status.phase = Phase::IdentityReadRefused;
        IOLockUnlock(gate_);
        if (raw) return readStatus();
    }
    // Exact retained K80 runtime qualification, including its original FW35.
    if (values[0] != 0x36 || values[1] != 0x83 || values[2] != 0x35) {
        IOLockLock(gate_); s.status.phase = Phase::IdentityMismatch; IOLockUnlock(gate_);
        return readStatus();
    }
    IOLockLock(gate_); s.status.phase = Phase::CreatingHost;
    const bool stoppedAfterIdentity = s.stopRequested; IOLockUnlock(gate_);
    if (stoppedAfterIdentity) return readStatus();
    ZornTouchHost26 *host = nullptr;
    const IOReturn created = ZornTouchHost26::create(s.provider, *this, s.bus, host);
    IOLockLock(gate_);
    s.host = host; s.status.hostCreateRaw = created; s.status.hostCreateReturned = true;
    s.status.phase = created ? Phase::HostRefused : Phase::StartingHost;
    const bool stoppedAfterCreate = s.stopRequested;
    IOLockUnlock(gate_);
    if (created || !host) return readStatus();
    if (stoppedAfterCreate) host->requestStop();
    const auto actual = policy.continuous ? host->startContinuous(mode) : host->start(mode,policy.limit);
    IOLockLock(gate_); s.status.host = actual;
    s.status.hostStartReturned = true; s.status.hostStatusValid = true;
    s.status.phase = Phase::HostReturned; IOLockUnlock(gate_);
    return readStatus();
}

ZornTouchBoard26::Status ZornTouchBoard26::readStatus() {
    if (!storage_ || !gate_ || !normal()) return {};
    auto &s = *storage_;
    IOLockLock(gate_); auto result = s.status; auto *host = s.host; IOLockUnlock(gate_);
    if (host) { result.host = host->readStatus(); result.hostStatusValid = true; }
    return result;
}

void ZornTouchBoard26::requestStop() {
    if (!storage_ || !gate_ || !normal()) return;
    IOLockLock(gate_); storage_->stopRequested = true;
    auto *host = storage_->host; IOLockUnlock(gate_);
    if (host) host->requestStop();
    // No implicit restore/unmap/reset: an in-flight transfer/producer may
    // still reference mappings. Status alone never claims delivery/stop.
}

void ZornTouchBoard26::free() {
    if (pinned_) return;
    OSObject::free();
}
