// SPDX-License-Identifier: MIT
#pragma once
#include <IOKit/IOService.h>
#include <IOKit/IOUserClient.h>
#include <IOKit/IOLocks.h>
#include "Adreno740/NativeAdrenoABI.h"
class ZornGen7HostRing26;
class ZornGen7DirectIoService26 final : public IOService {
    OSDeclareDefaultStructors(ZornGen7DirectIoService26);
    ZornGen7HostRing26 *owner_=nullptr;uint32_t attempted_=0;
public:
    static IOReturn createAndPublish(ZornGen7HostRing26 &,IOService *&);
    IOReturn newUserClient(task_t,void *,UInt32,OSDictionary *,IOUserClient **) override;
    void free() override;
};
class ZornGen7DirectIoClient26 final : public IOUserClient {
    OSDeclareDefaultStructors(ZornGen7DirectIoClient26);
    friend class ZornGen7DirectIoService26;
    ZornGen7HostRing26 *owner_=nullptr;IOLock *serial_=nullptr;
    task_t openingTask_=TASK_NULL;
    bool live_=false,pinned_=false,closing_=false;IOReturn viewError_=kIOReturnSuccess;
    struct View {IOMemoryDescriptor *descriptor=nullptr;IOMemoryMap *quarantine=nullptr;};
    View *views_=nullptr;static constexpr size_t ViewCount=4096;
    IOReturn dropViews(uint32_t);
    IOReturn run(uint32_t,const void *,size_t,void *,size_t);
    static IOReturn action(OSObject *,void *,IOExternalMethodArguments *);
public:
    IOReturn externalMethod(uint32_t,IOExternalMethodArguments *,IOExternalMethodDispatch *,OSObject *,void *) override;
    IOReturn clientMemoryForType(UInt32,IOOptionBits *,IOMemoryDescriptor **) override;
    IOReturn clientClose() override;
    void free() override;
};
