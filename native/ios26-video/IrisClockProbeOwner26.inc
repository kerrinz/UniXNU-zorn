/* SPDX-License-Identifier: GPL-2.0-only */
class ZornGen7IccInputs26;
IOReturn irisVideoBandwidth26(ZornGen7IccInputs26 &, bool);

IOReturn ZornGen7DarwinBoardOwner::initializeIrisClockParents26(int32_t &sourceError)
{
    using namespace ZornGen7Clock;using P=IrisClockProbeStorage26;using I=IrisInterfaceStorage26;
    sourceError=INT32_MIN;if(!callable())return kIOReturnNotReady;
    auto &s=*storage_;IORecursiveLockLock(s.gates.startup);
    auto &p=s.iris_clock_probe;auto &clocks=s.iris_pll_clocks;auto &resources=s.iris_resources;
    auto reject=[&](IOReturn r){IORecursiveLockUnlock(s.gates.startup);return r;};
    if(s.stage!=Stage::CpuReady || p.phase!=P::Empty || !s.clocks || !s.gates.clock_prepare ||
       !s.owned_native_graph.cpu_graph_complete || !clocks.ready || clocks.retained ||
       !clocks.pll[0] || !clocks.pll[1] || !resources.borrowed || resources.retained ||
       !resources.map || !resources.providers[0] || s.iris_interface.phase!=I::Prepared ||
       !s.iris_supplies.ready || s.iris_supplies.retained)return reject(kIOReturnNotReady);
    auto &device=*resources.providers[0];
    OSSharedPtr<OSObject> raw(device.copyProperty("compatible"),OSNoRetain);
    auto *compatible=OSDynamicCast(OSData,raw.get());
    constexpr char expected[]="qcom,pineapple-videocc-v2\0syscon";
    if(device.pm_vars || !compatible ||
       compatible->getLength()!=sizeof(expected) || !compatible->getBytesNoCopy())return reject(kIOReturnUnsupported);
    const auto *bytes=static_cast<const char *>(compatible->getBytesNoCopy());
    for(size_t i=0;i<sizeof(expected);++i)if(bytes[i]!=expected[i])return reject(kIOReturnUnsupported);
    p.phase=P::Transition;IORecursiveLockUnlock(s.gates.startup);
    // Real runtime floor with the GCC AHB interface already established, outside startup.
    IOReturn status=enableIrisInterface26(sourceError);
    IORecursiveLockLock(s.gates.startup);
    auto retain=[&](IOReturn r){p.phase=P::Retained;s.iris_interface.phase=I::Retained;return reject(r);};
    if(status!=kIOReturnSuccess)return retain(status);
    if(s.stage!=Stage::CpuReady || s.iris_interface.phase!=I::Enabled || s.iris_supplies.retained)
        return retain(kIOReturnNotReady);
    IORecursiveLockLock(s.gates.clock_prepare);
    auto stop=[&]{IORecursiveLockUnlock(s.gates.clock_prepare);return retain(kIOReturnNotReady);};
    // Stack wrappers own no escaping requests; the board phase prevents replay.
    IrisPllConfiguration26 pll0(*resources.map,*s.gates.clock_prepare,0),
        pll1(*resources.map,*s.gates.clock_prepare,1);
    for(unsigned i=0;i<2;++i) {
        sourceError=INT32_MIN;
        p.configuration[i]=(i?pll1:pll0).configure();
        const auto &r=p.configuration[i];
        if(r.source_return_available)sourceError=r.source_return;
        // MiCode probe deliberately accepts the source already-running1.
        if(!r.source_return_available || (r.source_return!=0 && r.source_return!=1))return stop();
    }
    sourceError=INT32_MIN;p.keep_clocks=pll0.keepControllerClocksEnabled();
    if(p.keep_clocks.source_return_available)sourceError=p.keep_clocks.source_return;
    if(!p.keep_clocks.source_return_available || p.keep_clocks.source_return)return stop();
    // The same GCC map supplies VIDC AXI0; the other three resets use VIDEOCC.
    // Register the board-owned reset lines before publishing the clock cores.
    sourceError=INT32_MIN;
    if (!s.gates.clock_enable || !p.resets.bind(s.owned_gcc.mapped,s.owned_gcc.bytes,
        s.owned_gcc.source_word_origin,*resources.map,*s.gates.startup,*s.gates.clock_prepare,*s.gates.clock_enable))
        return stop();
    const char *names[]={"video_cc_pll0","video_cc_pll1"};
    const NativeRateOps ops[]={NativeRateOps::MiCodeVideoPll0LucidOle,NativeRateOps::MiCodeVideoPll1LucidOle};
    for(unsigned i=0;i<2;++i) {
        sourceError=INT32_MIN;p.cores[i]=s.clocks->registerActual(clocks.pll[i]->hardware_,*this);
        const auto &r=p.cores[i];if(r.source_return_available)sourceError=r.source_return;
        if(!r.core_initialized || !r.source_return_available || r.source_return ||
           !s.clocks->actualCoreReady(clocks.pll[i]->hardware_,names[i],sizeof("video_cc_pll0"),ops[i]))return stop();
    }
    // No full provider is published and no sync/unregister/runtime-put is
    // claimed here. Child clock registration still uses this held power lease.
    p.phase=P::ParentsRegistered;IORecursiveLockUnlock(s.gates.clock_prepare);
    return reject(kIOReturnSuccess);
}

IOReturn ZornGen7DarwinBoardOwner::powerIrisControllerBeforeClocks26()
{
    using Phase = IrisClockProbeStorage26::ControllerPhase;
    using Line = IrisVidcReset26::Line;
    auto &s = *storage_;
    if (!IORecursiveLockHaveLock(s.gates.startup)) return kIOReturnNotReady;
    auto &probe = s.iris_clock_probe;
    auto &supply = s.iris_supplies;
    auto &resources = s.iris_resources;
    if (s.stage != Stage::CpuReady || probe.controllerPhase != Phase::Idle ||
        probe.phase != IrisClockProbeStorage26::ParentsRegistered ||
        s.iris_branch_clocks.phase != IrisBranchClocksStorage26::Published ||
        s.iris_interface.phase != IrisInterfaceStorage26::Enabled ||
        !resources.borrowed || resources.retained || !resources.map ||
        !s.gpu_icc_inputs_ready || !s.gpu_icc_qos_ready || !s.gpu_icc_inputs ||
        !supply.ready || supply.busy || supply.retained || supply.controllerOwnsParent)
        return kIOReturnNotReady;
    for (const auto &rail : supply.rails)
        if (rail.state != IrisSupplyStorage26::Enabled) return kIOReturnNotReady;

    auto &resets = probe.resets;
    IORecursiveLockLock(s.gates.clock_prepare);
    const bool acquired = resets.acquireXo(*this);
    IORecursiveLockUnlock(s.gates.clock_prepare);
    if (!acquired) return kIOReturnBusy;

    // Startup retains the reset owner. Keep clock_prepare outside ICC/RPMh.
    const IOReturn bandwidth = irisVideoBandwidth26(*s.gpu_icc_inputs, true);
    IORecursiveLockLock(s.gates.clock_prepare);
    if (bandwidth != kIOReturnSuccess) {
        resets.releaseXo(*this);
        IORecursiveLockUnlock(s.gates.clock_prepare);
        probe.controllerPhase = Phase::Uncertain;
        return bandwidth;
    }
    const bool first = !probe.controllerDomain;
    if (first) {
        void *memory = allocate(sizeof(IrisGdsc26), alignof(IrisGdsc26));
        if (!memory) {
            resets.releaseXo(*this);
            IORecursiveLockUnlock(s.gates.clock_prepare);
            const auto released = irisVideoBandwidth26(*s.gpu_icc_inputs, false);
            if (released != kIOReturnSuccess) probe.controllerPhase = Phase::Uncertain;
            return released == kIOReturnSuccess ? kIOReturnNoMemory : released;
        }
        probe.controllerDomain = ::new(memory) IrisGdsc26(*resources.map, *s.gates.clock_prepare,
                                                         IrisGdsc26::Controller);
    }
    supply.controllerOwnsParent = true;
    auto &domain = *probe.controllerDomain;
    IOReturn status = first ? domain.initialize() : kIOReturnSuccess;
    if (status == kIOReturnSuccess) status = domain.enable();
    if (status == kIOReturnSuccess && !domain.logicalEnabled()) status = kIOReturnNotReady;
    if (status == kIOReturnSuccess && !resets.releaseXo(*this)) status = kIOReturnNotReady;
    if (status == kIOReturnSuccess) {
        // Pineapple __power_on_iris33_controller holds both lines together.
        // The generic qcom reset pulse is a distinct operation.
        if (resets.set(Line::Axi, true) && resets.set(Line::Mvs0c, true)) {
            IOSleep(1);
            if (!resets.set(Line::Axi, false) || !resets.set(Line::Mvs0c, false))
                status = kIOReturnNotReady;
        } else {
            status = kIOReturnNotReady;
        }
    }
    probe.controllerPhase = status == kIOReturnSuccess ? Phase::BeforeClocks : Phase::Uncertain;
    IORecursiveLockUnlock(s.gates.clock_prepare);
    return status;
}

IOReturn ZornGen7DarwinBoardOwner::unwindIrisControllerBeforeClocks26()
{
    using Phase = IrisClockProbeStorage26::ControllerPhase;
    auto &s = *storage_;
    if (!IORecursiveLockHaveLock(s.gates.startup)) return kIOReturnNotReady;
    auto &probe = s.iris_clock_probe;
    if (probe.controllerPhase != Phase::BeforeClocks || !s.iris_supplies.controllerOwnsParent) {
        return kIOReturnNotReady;
    }
    IORecursiveLockLock(s.gates.clock_prepare);
    if (!probe.resets.acquireXo(*this)) {
        IORecursiveLockUnlock(s.gates.clock_prepare);
        return kIOReturnBusy;
    }
    IOReturn status = probe.controllerDomain->disableAfterQuiescence();
    if (status == kIOReturnSuccess && !probe.resets.releaseXo(*this)) status = kIOReturnNotReady;
    IORecursiveLockUnlock(s.gates.clock_prepare);
    if (status == kIOReturnSuccess) status = irisVideoBandwidth26(*s.gpu_icc_inputs, false);
    if (status == kIOReturnSuccess) {
        s.iris_supplies.controllerOwnsParent = false;
        probe.controllerPhase = Phase::Idle;
    } else {
        probe.controllerPhase = Phase::Uncertain;
    }
    return status;
}

// The CCF may raise or lower shared ARC rails. Their native supply code
// requires startup unlocked. Publish a transition first so peer calls cannot
// switch either domain or release its references during the operation.
template<class Fn>
IOReturn ZornGen7DarwinBoardOwner::runIrisClockOperation26(Fn operation)
{
    using Phase = IrisClockProbeStorage26::ControllerPhase;
    auto &s=*storage_;
    auto &phase=s.iris_clock_probe.controllerPhase;
    const auto previous=phase;
    phase=Phase::ClockTransition;
    IORecursiveLockUnlock(s.gates.startup);
    const auto status=operation();
    const bool healthy=callable();
    IORecursiveLockLock(s.gates.startup);
    if (!healthy || phase!=Phase::ClockTransition || s.stage!=Stage::CpuReady) {
        phase=Phase::Uncertain;
        return kIOReturnNotReady;
    }
    phase=previous;
    return status;
}

IOReturn ZornGen7DarwinBoardOwner::powerIrisControllerLocked26(int32_t &sourceError)
{
    using Phase = IrisClockProbeStorage26::ControllerPhase;
    sourceError=INT32_MIN;
    auto &s=*storage_;
    if (!IORecursiveLockHaveLock(s.gates.startup)) return kIOReturnNotReady;
    const bool bound=s.stage==Stage::CpuReady && s.clocks && s.iris_clock_probe.controllerPhase==Phase::Idle &&
        s.iris_branch_clocks.phase==IrisBranchClocksStorage26::Published && s.owned_native_clock_graph &&
        s.owned_native_clock_graph->graph.gcc.node &&
        s.clocks->bindIrisControllerClocks26(*s.owned_native_clock_graph->graph.gcc.node,
            s.iris_pll_clocks.node,s.gates.startup,*this);
    if (!bound) return kIOReturnNotReady;
    IOReturn status=powerIrisControllerBeforeClocks26();
    if (status) return status;
    auto &phase=s.iris_clock_probe.controllerPhase;
    bool cleanFailure=false;
    status=runIrisClockOperation26([&]{
        return s.clocks->enableIrisControllerClocks26(s.gates.startup,cleanFailure,sourceError);
    });
    if (phase==Phase::Uncertain) return status;
    if (!status) phase=Phase::ClocksEnabled;
    else if (cleanFailure) {
        const auto unwind=unwindIrisControllerBeforeClocks26();
        if (unwind) status=unwind;
    } else phase=Phase::Uncertain;
    return status;
}

IOReturn ZornGen7DarwinBoardOwner::unwindIrisControllerLocked26()
{
    using Phase = IrisClockProbeStorage26::ControllerPhase;
    auto &s=*storage_;
    if (!IORecursiveLockHaveLock(s.gates.startup)) return kIOReturnNotReady;
    auto &phase=s.iris_clock_probe.controllerPhase;
    if (phase==Phase::ClocksEnabled && s.iris_supplies.controllerOwnsParent) {
        const auto status=runIrisClockOperation26([&]()->IOReturn {
            return s.clocks->releaseIrisControllerClocks26(s.gates.startup) ? kIOReturnSuccess : kIOReturnNotReady;
        });
        phase=status ? Phase::Uncertain : Phase::BeforeClocks;
    }
    return phase==Phase::BeforeClocks ? unwindIrisControllerBeforeClocks26() : kIOReturnNotReady;
}

IOReturn ZornGen7DarwinBoardOwner::switchIrisHardwareDomain26(bool enable)
{
    using Phase = IrisClockProbeStorage26::ControllerPhase;
    auto &s = *storage_;
    auto &probe = s.iris_clock_probe;
    if (!IORecursiveLockHaveLock(s.gates.startup) ||
        probe.controllerPhase != (enable ? Phase::ClocksEnabled : Phase::HardwareDomainEnabled))
        return kIOReturnNotReady;

    IORecursiveLockLock(s.gates.clock_prepare);
    auto finish = [&](IOReturn status) { IORecursiveLockUnlock(s.gates.clock_prepare); return status; };
    if (!probe.resets.acquireXo(*this)) return finish(kIOReturnBusy);
    auto *&domain = probe.hardwareDomain;
    IOReturn status = kIOReturnSuccess;
    if (!domain) {
        void *memory = allocate(sizeof(IrisGdsc26), alignof(IrisGdsc26));
        if (!memory) {
            if (!probe.resets.releaseXo(*this)) probe.controllerPhase = Phase::Uncertain;
            return finish(kIOReturnNoMemory);
        }
        domain = ::new(memory) IrisGdsc26(*s.iris_resources.map, *s.gates.clock_prepare, IrisGdsc26::Hardware);
        status = domain->initialize();
    }
    // Before firmware handoff MVS0 is software-controlled; XO ownership
    // brackets the GDSC operation, not the following clock operation.
    if (!status) status = enable ? domain->enable() : domain->disableAfterQuiescence();
    if (!status && domain->logicalEnabled() != enable) status = kIOReturnNotReady;
    if (!status && !probe.resets.releaseXo(*this)) status = kIOReturnNotReady;
    if (status) probe.controllerPhase = Phase::Uncertain;
    else probe.controllerPhase = enable ? Phase::HardwareDomainEnabled : Phase::ClocksEnabled;
    return finish(status);
}

#include "../video/board/ZornIrisResources.h"
#include "../video/board/ZornIrisRegisters.h"

#include "IrisInterruptOwner26.inc"

IOReturn ZornGen7DarwinBoardOwner::configureIrisBeforeIrq26()
{
    using Phase = IrisClockProbeStorage26::ControllerPhase;
    auto &s = *storage_;
    auto &probe = s.iris_clock_probe;
    auto *map = s.iris_resources.vidcMap;
    if (!IORecursiveLockHaveLock(s.gates.startup) || probe.controllerPhase != Phase::HardwareClockEnabled ||
        !probe.startupCcfRate || !s.iris_resources.borrowed || s.iris_resources.retained || !map ||
        map->getLength() != ZORN_IRIS_REG_BYTES || map->getPhysicalAddress() != ZORN_IRIS_REG_BASE ||
        (map->getMapOptions() & kIOMapCacheMask) != kIOMapInhibitCache) return kIOReturnNotReady;
    const auto va = map->getVirtualAddress();
    if (!va || (va & 3u) || va > UINTPTR_MAX - (ZORN_IRIS_REG_BYTES - 1)) return kIOReturnNotReady;

    IORecursiveLockLock(s.gates.clock_prepare);
    if (!probe.resets.acquireXo(*this)) {
        IORecursiveLockUnlock(s.gates.clock_prepare);
        return kIOReturnBusy;
    }
    struct Bus {
        volatile void *base;
        uint32_t read(uint32_t offset) {
            const auto value = OSReadLittleInt32(base, offset);
            OSSynchronizeIO();
            return value;
        }
        void write(uint32_t offset, uint32_t value) {
            OSWriteLittleInt32(base, offset, value);
            OSSynchronizeIO();
        }
    } bus{reinterpret_cast<volatile void *>(va)};
    ZornIris::configureBeforeIrq(bus);
    const bool released = probe.resets.releaseXo(*this);
    IORecursiveLockUnlock(s.gates.clock_prepare);
    probe.controllerPhase = released ? Phase::RegistersConfigured : Phase::Uncertain;
    return released ? installIrisInterruptLocked26() : kIOReturnNotReady;
}

IOReturn ZornGen7DarwinBoardOwner::powerIrisHardware26(int32_t &sourceError)
{
    using Phase = IrisClockProbeStorage26::ControllerPhase;
    sourceError = INT32_MIN;
    if (!callable()) return kIOReturnNotReady;
    auto &s = *storage_;
    IORecursiveLockLock(s.gates.startup);
    auto finish = [&](IOReturn status) { IORecursiveLockUnlock(s.gates.startup); return status; };
    auto &phase = s.iris_clock_probe.controllerPhase;
    // A busy XO lease after clock startup leaves the pre-write boundary retryable.
    if (s.stage == Stage::CpuReady && phase == Phase::HardwareClockEnabled) {
        sourceError = s.iris_clock_probe.startupRateError;
        return finish(configureIrisBeforeIrq26());
    }
    const bool startController = phase == Phase::Idle;
    if (s.stage != Stage::CpuReady || (!startController && phase != Phase::ClocksEnabled) || !s.clocks ||
        !s.iris_resources.borrowed || s.iris_resources.retained || !s.iris_resources.map ||
        !s.iris_resources.vidcMap || !s.iris_resources.providers[2] || !s.iris_resources.providers[3] ||
        (!startController && !s.iris_supplies.controllerOwnsParent))
        return finish(kIOReturnNotReady);
    if (startController) {
        const auto status = powerIrisControllerLocked26(sourceError);
        if (status) return finish(status);
    }
    auto fail = [&](IOReturn status) {
        if (startController && phase == Phase::ClocksEnabled) {
            const auto unwind = unwindIrisControllerLocked26();
            if (unwind) status = unwind;
        }
        return finish(status);
    };
    sourceError = INT32_MIN;
    auto status = switchIrisHardwareDomain26(true);
    if (status) return fail(status);
    bool cleanFailure = false;
    auto &probe = s.iris_clock_probe;
    uint64_t sourceRate = 0;
    int32_t rateError = INT32_MIN;
    status = runIrisClockOperation26([&] {
        auto result = s.clocks->enableIrisHardwareClock26(s.gates.startup, cleanFailure, sourceError);
        if (result) return result;
        result = s.clocks->setIrisStartupRate26(s.gates.startup, rateError, sourceRate);
        sourceError = rateError;
        return result;
    });
    probe.startupRateError = rateError;
    probe.startupCcfRate = sourceRate;
    if (phase == Phase::Uncertain) return finish(status);
    if (!status) {
        phase = Phase::HardwareClockEnabled;
        return finish(configureIrisBeforeIrq26());
    }
    if (cleanFailure) {
        const auto unwind = switchIrisHardwareDomain26(false);
        if (unwind) status = unwind;
    } else phase = Phase::Uncertain;
    return fail(status);
}

IOReturn ZornGen7DarwinBoardOwner::unwindIrisHardwareBeforeFirmware26()
{
    using Phase = IrisClockProbeStorage26::ControllerPhase;
    if (!callable()) return kIOReturnNotReady;
    auto &s = *storage_;
    IORecursiveLockLock(s.gates.startup);
    auto &phase = s.iris_clock_probe.controllerPhase;
    if (phase == Phase::IrqReady) {
        const auto status = retireIrisInterruptLocked26();
        if (status) { IORecursiveLockUnlock(s.gates.startup); return status; }
    }
    if (phase == Phase::HardwareClockEnabled || phase == Phase::RegistersConfigured) {
        const auto status = runIrisClockOperation26([&]()->IOReturn {
            return s.clocks->releaseIrisHardwareClock26(s.gates.startup) ? kIOReturnSuccess : kIOReturnNotReady;
        });
        phase = status ? Phase::Uncertain : Phase::HardwareDomainEnabled;
    }
    const auto status = phase == Phase::HardwareDomainEnabled ? switchIrisHardwareDomain26(false) : kIOReturnNotReady;
    IORecursiveLockUnlock(s.gates.startup);
    return status;
}

IOReturn ZornGen7DarwinBoardOwner::powerIrisController26(int32_t &sourceError)
{
    sourceError = INT32_MIN;
    if (!callable()) return kIOReturnNotReady;
    auto *gate = storage_->gates.startup;
    IORecursiveLockLock(gate);
    const auto status = powerIrisControllerLocked26(sourceError);
    IORecursiveLockUnlock(gate);
    return status;
}

IOReturn ZornGen7DarwinBoardOwner::unwindIrisControllerBeforeHardware26()
{
    if (!callable()) return kIOReturnNotReady;
    auto *gate = storage_->gates.startup;
    IORecursiveLockLock(gate);
    const auto status = unwindIrisControllerLocked26();
    IORecursiveLockUnlock(gate);
    return status;
}
