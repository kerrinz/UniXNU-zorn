// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include <IOKit/IOService.h>
#include <IOKit/IOMemoryDescriptor.h>
#include <IOKit/IOLocks.h>
class ZornGen7SmmuRuntimePm26;class ZornGen7IccInputs26;
struct ZornGen7QtbFenceResult26 {
    bool attempted=false,opened=false,mapped=false,req_before_returned=false,ack_before_returned=false;
    bool request_returned=false,ack_returned=false,held=false;
    bool power_returned=false,resume_attempted=false,resume_write_returned=false,resume_sync_returned=false;
    bool resume_readback_returned=false,resume_complete=false,power_release_returned=false;
    IOReturn power_raw=kIOReturnNotReady,power_release_raw=kIOReturnNotReady;uint64_t resume_request=0;
    uint64_t req_before=0,ack_before=0,ack=0;uint32_t reads=0;
};
class ZornGen7QtbFence26 final : public OSObject {
    OSDeclareDefaultStructors(ZornGen7QtbFence26);
public:
    void free() override;
private:
    friend class ZornGen7SmmuDomain26;
    static IOReturn createAndHalt(IOService &,IOService &,IOMemoryDescriptor &,
        ZornGen7SmmuRuntimePm26 &,ZornGen7IccInputs26 &,IORecursiveLock &,OSObject &,unsigned,
        ZornGen7QtbFence26 *&,ZornGen7QtbFenceResult26 &);
    IOReturn rearmAfterQuiescedSmmuOperation(OSObject &,ZornGen7IccInputs26 &,unsigned,ZornGen7QtbFenceResult26 &);
    IOReturn resumeAfterQuiescedSmmuOperation(ZornGen7QtbFenceResult26 &);
    IOReturn lowerPowerAfterWriteSync(ZornGen7QtbFenceResult26 &);
    ZornGen7IccInputs26 *power_=nullptr;bool halted_=false,resumeAttempted_=false;
    IOService *provider_=nullptr,*controller_=nullptr,*client_=nullptr;
    IOMemoryDescriptor *descriptor_=nullptr;IOMemoryMap *map_=nullptr;
    ZornGen7SmmuRuntimePm26 *pm_=nullptr;OSObject *owner_=nullptr,*rearm_owner_=nullptr;
    IORecursiveLock *gate_=nullptr;bool pinned_=false;
};
