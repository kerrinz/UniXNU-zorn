// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <IOKit/IOService.h>
#include <IOKit/IOLocks.h>
#include <kern/thread.h>
extern "C" IOReturn ZornCreateBootPresenter26(IOService &,IOService *&);
class ZornPresenterStartup26 final : public OSObject {
    OSDeclareDefaultStructors(ZornPresenterStartup26);
public:
    struct Status {
        bool submitted=false,threadHandleReturned=false,creationReturned=false;
        kern_return_t submissionRaw=KERN_FAILURE;
        IOReturn creationRaw=kIOReturnNotReady;
    };
    static IOReturn createAndSchedule(IOService &,ZornPresenterStartup26 *&);
    Status readStatus();
    void free() override;
private:
    static void worker(void *,wait_result_t);
    IOService *provider_=nullptr,*presenter_=nullptr;
    IOLock *gate_=nullptr;Status status_;bool pinned_=false;
};
extern "C" void zorn26_cpu_presenter_start(IOService *);

// Private actual-return snapshot;not an IOKit/user/wire ABI or hardware grant.
struct ZornPresenterStartupSnapshot26 {
    bool scheduleReturned=false,statusReturned=false;
    IOReturn scheduleRaw=kIOReturnNotReady;
    ZornPresenterStartup26::Status status;
};
bool zorn26_cpu_presenter_snapshot26(ZornPresenterStartupSnapshot26 &);
