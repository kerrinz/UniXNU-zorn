// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include "ZornTouchBoard26.h"
#include <kern/thread.h>
#include "ZornTouchPlatformStart26.h"

// Private K80 platform creator. The provider open arbitrates clients of the
// actual touch resource provider; it is not a firmware/security or physical-alias
// lease. GPIO/engine handoff reads and all original bus refusals stay in the
// concrete board path. A future device scope must explicitly cover that path.
// This service is never registered for matching. It and all partial bus/HID
// objects remain retained, including after a cooperative stop request.
class ZornTouchPlatform26 final : public IOService {
    OSDeclareDefaultStructors(ZornTouchPlatform26);
public:
    struct Status {
        bool resourcesReturned=false;
        IOReturn resourcesRaw=kIOReturnNotReady;
        bool providerOpenReturned=false,providerOpened=false;
        bool threadReturned=false,threadHandleReturned=false;
        kern_return_t threadRaw=KERN_FAILURE;
        bool boardCreateReturned=false;
        IOReturn boardCreateRaw=kIOReturnNotReady;
        bool boardStartReturned=false;
        ZornTouchBoard26::Status board;
    };
    static IOReturn createAndSchedule(IOService &actualPlatform,
        unsigned existingPacingMode,uint32_t explicitFrameLimit,
        ZornTouchPlatform26 *&actualPartialOutput);
    static IOReturn createAndScheduleContinuous(IOService &,unsigned,ZornTouchPlatform26 *&);
    Status readStatus();
    void stop(IOService *) override;
    void free() override;
private:
    static IOReturn createWithMode(IOService &,unsigned,ZornTouchRunPolicy26,ZornTouchPlatform26 *&);
    IOService *platform_=nullptr;
    IOService *touchProvider_=nullptr;
    IORegistryEntry *root_=nullptr;
    IORegistryEntry *touchNode_=nullptr;
    IOMemoryDescriptor *gpioResources_[6]={};
    ZornTouchBoard26 *board_=nullptr;
    IOLock *gate_=nullptr;
    unsigned pacing_=0;
    ZornTouchRunPolicy26 runPolicy_{false,0};
    bool pinned_=false,stopRequested_=false;
    Status status_;
    IOReturn prepareProvider();
    static void worker(void *,wait_result_t);
};
