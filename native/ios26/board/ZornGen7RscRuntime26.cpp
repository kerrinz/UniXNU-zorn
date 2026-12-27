/* SPDX-License-Identifier: GPL-2.0-only */
#include "ZornGen7RscStageScreen26.h"
#include "ZornGen7RscRuntime26.h"
#include "ZornGen7DarwinBoardOwner.h"
#include <IOKit/IOLib.h>
#include <IOKit/IOService.h>
#include <IOKit/IOWorkLoop.h>
#include <IOKit/IODeviceTreeSupport.h>
#include <libkern/c++/OSData.h>
#include <libkern/c++/OSSharedPtr.h>
#include <kern/sched_prim.h>
#include <machine/machine_routines.h>
OSDefineMetaClassAndStructors(ZornGen7RscRuntime26,OSObject)
namespace {
bool normalContext(){return preemption_enabled() && !ml_at_interrupt_context();}
bool mappingContained(const ZornGen7RscInputs26 &in)
{
    const uintptr_t drv=reinterpret_cast<uintptr_t>(in.actualReservation.drv_base.mapped);
    const uintptr_t tcs=reinterpret_cast<uintptr_t>(in.actualTcs.mapped);
    const size_t bytes=in.actualReservation.drv_base.bytes;
    // Only relative CPU extent consistency, not a selected TCS offset/address.
    return drv && tcs>=drv && !(drv&3u) && !(tcs&3u) && bytes &&
        drv<=UINTPTR_MAX-(bytes-1u) && in.actualTcs.bytes &&
        tcs-drv<=bytes && in.actualTcs.bytes<=bytes-(tcs-drv);
}
}
class ZornGen7RscRuntime26::Registry final : public ZornGen7Rpmh::CompletionRegistry {
    ZornGen7RscRuntime26 &owner_;
public:
    Registry(ZornGen7RscRuntime26 &owner,const ZornGen7RscInputs26 &in)
        :CompletionRegistry(in.actualTcs,in.actualLayout,in.actualTcsGuard,
            in.actualSenderIrqGate,in.actualTcsInUse),owner_(owner){}
    static void *operator new(size_t,void *p) noexcept{return p;}
private:
    void handleActualRscIrqUncertainty(uint32_t status) override {owner_.latchRscFault(status);}
    void handleActualNativeInterruptUncertainty(ZornGen7Rpmh::InterruptOperation,IOReturn) override
        {owner_.latchNativeFault();} // Raw return remains in genuine event source.
};
struct ZornGen7RscRuntime26::Storage {
    IOService &platform;
    const ZornGen7RscInputs26 inputs;
    IOLock *gate=nullptr;
    Registry *registry=nullptr;
    ZornGen7Rpmh::NativeCommandCache *cache=nullptr;
    ZornGen7Rpmh::NativeReservation *reservation=nullptr;
    bool attempted=false,enableAttempted=false;
    Result result;
    Storage(IOService &p,const ZornGen7RscInputs26 &in):platform(p),inputs(in){}
    static void *operator new(size_t,void *p) noexcept{return p;}
};
IOReturn ZornGen7RscRuntime26::create(IOService &platform,const ZornGen7RscInputs26 &in,
    ZornGen7RscRuntime26 *&output)
{
    if(output || !normalContext() || in.actualIrqIndex<0 || !mappingContained(in) ||
        in.actualLayout==ZornGen7Rpmh::ActualLayout::Unknown || !in.actualTcsGuard ||
        !in.actualSenderIrqGate || !in.actualTcsInUse || !in.actualCache.guard ||
        in.actualCache.guard==in.actualTcsGuard || !in.actualCache.entries ||
        in.actualCache.capacity<250 || !in.actualCache.used || !in.actualCache.dirty || !in.actualCache.in_solver_mode ||
        !in.actualCache.controller_flags || !in.actualReservation.rsc_in_solver_mode ||
        !in.actualReservation.channels || !in.actualReservation.num_channels ||
        !in.actualReservation.total_tcs)return kIOReturnBadArgument;
    auto *owner=new ZornGen7RscRuntime26;if(!owner)return kIOReturnNoMemory;
    if(!owner->init()){owner->release();return kIOReturnError;}
    owner->retain();owner->pinned_=true;output=owner;
    platform.retain();in.actualFieldsAndMappingOwner.retain();
    in.actualIrqProvider.retain();in.actualWorkloop.retain();
    void *memory=IOMallocZero(sizeof(Storage));if(!memory)return kIOReturnNoMemory;
    owner->storage_=new(memory) Storage(platform,in);auto &s=*owner->storage_;
    s.gate=IOLockAlloc();if(!s.gate)return kIOReturnNoMemory;
    void *registry=IOMallocZero(sizeof(Registry));if(!registry)return kIOReturnNoMemory;
    s.registry=new(registry) Registry(*owner,in);
    void *cache=IOMallocZero(sizeof(ZornGen7Rpmh::NativeCommandCache));if(!cache)return kIOReturnNoMemory;
    s.cache=::new(cache) ZornGen7Rpmh::NativeCommandCache(in.actualCache);
    void *reservation=IOMallocZero(sizeof(ZornGen7Rpmh::NativeReservation));if(!reservation)return kIOReturnNoMemory;
    s.reservation=::new(reservation) ZornGen7Rpmh::NativeReservation(*s.registry,in.actualReservation);
    s.result.constructed=true;return kIOReturnSuccess;
}
IOReturn ZornGen7RscRuntime26::installDisabled()
{
    if(!storage_ || !storage_->gate || !normalContext())return kIOReturnNotReady;
    auto &s=*storage_;IOLockLock(s.gate);
    if(!s.result.constructed || s.attempted){IOLockUnlock(s.gate);return kIOReturnNotReady;}
    s.attempted=true;IOLockUnlock(s.gate);
    zorn26_rsc_stage_screen(0x0f);
    const auto binding=s.registry->installDisabled(this,&s.inputs.actualIrqProvider,
        &s.inputs.actualWorkloop,s.inputs.actualIrqIndex);
    zorn26_rsc_stage_screen(0x10);
    IOLockLock(s.gate);s.result.installation=binding;s.result.installationReturned=true;IOLockUnlock(s.gate);
    auto observation=s.registry->actualInterruptResult();
    if(binding.assessment!=ZornGen7Rpmh::BindingAssessment::DisabledSourceInstalled) {
        if(observation.initial_disable_returned && observation.initial_disable!=kIOReturnSuccess)
            return observation.initial_disable;
        return binding.native_return_available?binding.native_return:kIOReturnNotReady;
    }
    return kIOReturnSuccess; // Disabled install only;ready_ remains false.
}
IOReturn ZornGen7RscRuntime26::enableInstalled()
{
    if(!storage_ || !storage_->gate || !normalContext())return kIOReturnNotReady;
    auto &s=*storage_;IOLockLock(s.gate);
    if(!s.result.installationReturned ||
       s.result.installation.assessment!=ZornGen7Rpmh::BindingAssessment::DisabledSourceInstalled ||
       s.enableAttempted){IOLockUnlock(s.gate);return kIOReturnNotReady;}
    s.enableAttempted=true;IOLockUnlock(s.gate);
    zorn26_rsc_stage_screen(0x11);
    const auto enabled=s.registry->enableForActualOwner();zorn26_rsc_stage_screen(0x12);
    IOLockLock(s.gate);s.result.enable=enabled;s.result.enableReturned=true;IOLockUnlock(s.gate);
    const auto observation=s.registry->actualInterruptResult();
    if(!enabled.call_returned || !observation.initial_enable_returned)return kIOReturnNotReady;
    if(observation.initial_enable!=kIOReturnSuccess)return observation.initial_enable;
    if(!enabled.software_enabled || __atomic_load_n(&nativeFault_,__ATOMIC_ACQUIRE) ||
        __atomic_load_n(&rscFaultState_,__ATOMIC_ACQUIRE))return kIOReturnNotReady;
    __atomic_store_n(&ready_,true,__ATOMIC_RELEASE);
    return forwardAllowed()?kIOReturnSuccess:kIOReturnNotReady;
}
IOReturn ZornGen7RscRuntime26::installAndEnable()
{
    const auto installed=installDisabled();
    return installed==kIOReturnSuccess?enableInstalled():installed;
}
IOReturn ZornGen7RscRuntime26::bindToClockOwner(ZornGen7DarwinBoardOwner &clocks)
{
    if(!storage_ || !storage_->gate || !normalContext() || !forwardAllowed())return kIOReturnNotReady;
    auto &s=*storage_;IOLockLock(s.gate);
    if(s.result.bindAttempted){IOLockUnlock(s.gate);return kIOReturnNotReady;}
    s.result.bindAttempted=true;IOLockUnlock(s.gate);
    const IOReturn raw=clocks.bindActualRscRuntime(s.platform,*this,*s.cache,*s.reservation);
    IOLockLock(s.gate);s.result.bindReturn=raw;s.result.bindReturned=true;IOLockUnlock(s.gate);
    return raw;
}
void ZornGen7RscRuntime26::latchNativeFault()
{__atomic_store_n(&nativeFault_,true,__ATOMIC_RELEASE);}
void ZornGen7RscRuntime26::latchRscFault(uint32_t status)
{
    uint32_t expected=0;
    if(__atomic_compare_exchange_n(&rscFaultState_,&expected,1,false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE)) {
        rscFault_=status;__atomic_store_n(&rscFaultState_,2,__ATOMIC_RELEASE);
    }
}
bool ZornGen7RscRuntime26::usesCompletionWorkloop(IOWorkLoop &loop) const
{return storage_ && forwardAllowed() && &storage_->inputs.actualWorkloop==&loop;}
bool ZornGen7RscRuntime26::forwardAllowed() const
{
    return storage_ && storage_->registry && !storage_->registry->forwardWorkStopped() &&
        __atomic_load_n(&ready_,__ATOMIC_ACQUIRE) &&
        !__atomic_load_n(&nativeFault_,__ATOMIC_ACQUIRE) &&
        !__atomic_load_n(&rscFaultState_,__ATOMIC_ACQUIRE);
}
ZornGen7RscRuntime26::Result ZornGen7RscRuntime26::readResult()
{
    if(!storage_ || !storage_->gate || !normalContext())return {};
    auto &s=*storage_;IOLockLock(s.gate);auto out=s.result;IOLockUnlock(s.gate);
    if(s.registry)out.interrupt=s.registry->actualInterruptResult();
    if(__atomic_load_n(&rscFaultState_,__ATOMIC_ACQUIRE)==2) {
        out.rscFaultAvailable=true;out.actualRscFault=rscFault_;
    }
    out.forwardAllowed=forwardAllowed();return out;
}
void ZornGen7RscRuntime26::free()
{
    if(pinned_)return; // No uncertain IRQ/controller teardown is invented.
    OSObject::free();
}

bool ZornGen7RscRuntime26::ownsIccVoterParent(IORegistryEntry &drv,
    ZornGen7Rpmh::NativeCommandCache &cache,ZornGen7Rpmh::NativeReservation &reservation) const
{
    if(!normalContext() || !storage_ || !forwardAllowed())return false;const auto &s=*storage_;
    if(&cache!=s.cache || &reservation!=s.reservation)return false;
    OSSharedPtr<IORegistryEntry> parent(drv.copyParentEntry(gIODTPlane),OSNoRetain);
    if(parent.get()!=&s.inputs.actualIrqProvider)return false;
    OSSharedPtr<OSObject> property(drv.copyProperty("qcom,drv-id"),OSNoRetain);
    auto *data=OSDynamicCast(OSData,property.get());if(!data || data->getLength()!=4 || !data->getBytesNoCopy())return false;
    const auto *p=static_cast<const uint8_t *>(data->getBytesNoCopy());
    const uint32_t id=uint32_t(p[0])|uint32_t(p[1])<<8|uint32_t(p[2])<<16|uint32_t(p[3])<<24;
    return id==uint32_t(s.inputs.actualIrqIndex); // Exact same native DRV/provider/cache/reservation identity only.
}
