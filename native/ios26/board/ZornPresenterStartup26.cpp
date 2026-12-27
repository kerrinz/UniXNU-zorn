// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "ZornPresenterStartup26.h"
#include <pexpert/pexpert.h>
#include <kern/sched_prim.h>
#include <machine/machine_routines.h>
#include <IOKit/IOLib.h>
OSDefineMetaClassAndStructors(ZornPresenterStartup26,OSObject);
namespace {
uint32_t presenterCreatorAttempted26;
ZornPresenterStartup26 *platformPresenter26;
ZornPresenterStartup26 *completedPresenter26;
IOReturn completedScheduleRaw26=kIOReturnNotReady;
uint32_t startObserved26=0,snapshotReady26=0;
bool normal(){return preemption_enabled() && !ml_at_interrupt_context() && ml_get_interrupts_enabled();}
}
IOReturn ZornPresenterStartup26::createAndSchedule(IOService &provider,ZornPresenterStartup26 *&out)
{
    if(out || !normal())return kIOReturnBadArgument;
    uint32_t empty=0;
    if(!__atomic_compare_exchange_n(&presenterCreatorAttempted26,&empty,1u,false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE))return kIOReturnExclusiveAccess;
    auto *owner=new ZornPresenterStartup26;if(!owner)return kIOReturnNoMemory;
    if(!owner->init()){owner->release();return kIOReturnError;}
    owner->retain();owner->pinned_=true;out=owner;
    provider.retain();owner->provider_=&provider;owner->gate_=IOLockAlloc();if(!owner->gate_)return kIOReturnNoMemory;
    thread_t thread=THREAD_NULL;
    const auto raw=kernel_thread_start(worker,owner,&thread);
    IOLockLock(owner->gate_);owner->status_.submissionRaw=raw;owner->status_.submitted=raw==KERN_SUCCESS;
    owner->status_.threadHandleReturned=thread!=THREAD_NULL;IOLockUnlock(owner->gate_);
    if(raw!=KERN_SUCCESS)return kIOReturnNoResources;
    if(thread==THREAD_NULL)return kIOReturnNotReady;
    thread_deallocate(thread);return kIOReturnSuccess;
}
void ZornPresenterStartup26::worker(void *context,wait_result_t)
{
    auto &owner=*static_cast<ZornPresenterStartup26 *>(context);
    const auto raw=ZornCreateBootPresenter26(*owner.provider_,owner.presenter_);
    IOLockLock(owner.gate_);owner.status_.creationRaw=raw;owner.status_.creationReturned=true;IOLockUnlock(owner.gate_);
    // No caller may mistake CPU service registration for physical presentation.
    (void)thread_terminate(current_thread());panic("K80 presenter worker termination returned");
}
ZornPresenterStartup26::Status ZornPresenterStartup26::readStatus()
{
    if(!gate_ || !normal())return {};
    IOLockLock(gate_);const auto value=status_;IOLockUnlock(gate_);return value;
}
void ZornPresenterStartup26::free(){if(pinned_)return;OSObject::free();}
extern "C" void zorn26_cpu_presenter_start(IOService *platform)
{
    unsigned selected=0,record=0;
    if(!PE_parse_boot_argn("zorn26_cpu_presenter",&selected,sizeof(selected)) || selected!=1 || !platform || !normal())return;
    // The previously proposed single-log platform trial is a separate scope.
    if(PE_parse_boot_argn("zorn26_platform_record",&record,sizeof(record)) && record)return;
    uint32_t empty=0;
    if(!__atomic_compare_exchange_n(&startObserved26,&empty,1u,false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE))return;
    const auto actual=ZornPresenterStartup26::createAndSchedule(*platform,platformPresenter26);
    completedScheduleRaw26=actual;completedPresenter26=platformPresenter26;
    __atomic_store_n(&snapshotReady26,1u,__ATOMIC_RELEASE);
}

bool zorn26_cpu_presenter_snapshot26(ZornPresenterStartupSnapshot26 &out)
{
    if(!normal() || !__atomic_load_n(&snapshotReady26,__ATOMIC_ACQUIRE))return false;
    out={};out.scheduleReturned=true;out.scheduleRaw=completedScheduleRaw26;
    // Success guarantees a real allocated gate and self-pinned owner;other
    // actual returns carry only the returned schedule status,not made-up fields.
    if(completedScheduleRaw26==kIOReturnSuccess && completedPresenter26){
        out.status=completedPresenter26->readStatus();out.statusReturned=true;
    }
    return true;
}
