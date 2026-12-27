// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "ZornPlatformRecordStart26.h"
#include <IOKit/IOService.h>
#include "ZornPlatformRecordIo26.h"
#include "ZornUfsOwner26.h"
#include "ZornPlatformRecordIdentity26.h"
#include "ZornPlatformTrial26.h"
#include "HoujiTerminal26.h"
#include <pexpert/pexpert.h>
#include <kern/thread.h>
#include <machine/machine_routines.h>
#include <kern/sched_prim.h>

// Actual normal-thread platform observer. It never stages/registers a root,
// advertises a device, initializes Data or starts GPU. The separate existing
// platform deadline/WDT remains authoritative even if storage does not return.
class ZornPlatformRecordOwner26 final : public OSObject {
    OSDeclareDefaultStructors(ZornPlatformRecordOwner26);
public:
    static void start(IOService &);
    void free() override { if(!pinned_)OSObject::free(); }
private:
    IOService *platform_=nullptr;
    ZornUfsOwner26 *ufs_=nullptr;
    bool pinned_=false;
    static void worker(void *,wait_result_t);
    static void trace(OSObject &,const char *);
};
OSDefineMetaClassAndStructors(ZornPlatformRecordOwner26,OSObject);
namespace { unsigned attempted=0; }
void ZornPlatformRecordOwner26::trace(OSObject &,const char *stage)
{
    if(stage)IOLog("K80 platform storage preparation: %s\n",stage);
}
void ZornPlatformRecordOwner26::start(IOService &platform)
{
    int selected=0;
    if(!PE_parse_boot_argn("zorn26_platform_record",&selected,sizeof(selected)) || selected!=1)return;
    if(!preemption_enabled() || ml_at_interrupt_context() || !ml_get_interrupts_enabled() ||
       !zorn26_platform_trial_admit())return;
    unsigned empty=0;
    if(!__atomic_compare_exchange_n(&attempted,&empty,1u,false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE))return;
    auto *owner=new ZornPlatformRecordOwner26;
    if(!owner)return;
    if(!owner->init()){owner->release();return;}
    owner->retain();owner->pinned_=true;platform.retain();owner->platform_=&platform;
    thread_t thread=THREAD_NULL;
    const kern_return_t raw=kernel_thread_start(worker,owner,&thread);
    IOLog("K80 platform record worker: native thread creation raw=%d handle-returned=%u\n",raw,thread!=THREAD_NULL);
    if(raw==KERN_SUCCESS && thread!=THREAD_NULL)thread_deallocate(thread);
}
void ZornPlatformRecordOwner26::worker(void *context,wait_result_t)
{
    auto &owner=*static_cast<ZornPlatformRecordOwner26 *>(context);
    const IOReturn created=ZornUfsOwner26::create(*owner.platform_,owner,trace,owner.ufs_);
    IOLog("K80 platform record: actual UFS owner creation raw=%08x\n",created);
    if(created==kIOReturnSuccess && owner.ufs_) {
        const auto prepared=owner.ufs_->prepare();
        if(prepared.phase==ZornUfsOwner26::Phase::Prepared && prepared.initializerReturned &&
           prepared.initializerSucceeded && !prepared.rootAttempted) {
            Hjt26Reason record={};
            // If this exact record reaches storage, GenericARMPE's registered
            // CPU/GIC path reached this worker, real UFS init returned, and the
            // writer's fresh primary/backup GPT pins passed. It does not claim
            // terminal/reset completion,readback success,root or GPU execution.
            hjt26_capture(&record,"K80 IOS26 native platform worker reached; UFS initialized; original GPT pair matched before write; GPU not started",kZornPlatformRecordTrial);
            ZornUfsCore26::PlatformRecordObservation observation;
            const IOReturn raw=ZornUfsCore26::persistPlatformRecordOnce(record.record,observation);
            IOLog("K80 platform record: raw=%08x GPT-reads=%u write-returned=%u readback-returned=%u readback-match=%u\n",raw,
                observation.GPTReadsReturned,observation.writeReturned,observation.readbackReturned,observation.readbackMatched);
        } else {
            IOLog("K80 platform record: UFS initialization refused phase=%u returned=%u success=%u reason=%s\n",
                unsigned(prepared.phase),prepared.initializerReturned,prepared.initializerSucceeded,
                prepared.originalFailureReason?prepared.originalFailureReason:"not returned");
        }
    }
    (void)thread_terminate(current_thread());panic("K80 platform record worker termination returned");
}
extern "C" void zorn26_platform_record_start(IOService *platform)
{
    if(platform)ZornPlatformRecordOwner26::start(*platform);
}
