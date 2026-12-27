// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "ArmSmmu4KProgram.h"
#include <IOKit/IOMemoryDescriptor.h>
#include <libkern/c++/OSObject.h>
class ZornGen7RegisterMaps26;
class ZornGen7SmmuDomain26;
// Distinct type: these real immutable callbacks MUST be nonblocking and
// IRQ-safe. Each access masks/restores local IRQ state; polling and normal
// preparation remain outside that scope. The sleeping operation guard cannot be passed here.
// The caller owns the actual bank/epoch/access authority independently;
// a mapped extent or CPU pointer is not a lease.
struct ZornGen7AtomicSmmuGuard26 {
    void *cookie=nullptr;
    int (*admitAtomicAccess)(void *,IOMemoryDescriptor &,uint32_t,unsigned,bool,uint64_t)=nullptr;
    int (*observeAtomicAccess)(void *,IOMemoryDescriptor &,uint32_t,unsigned,bool,uint64_t)=nullptr;
};
class ZornGen7AtomicSmmuIo26 final : public OSObject {
    OSDeclareDefaultStructors(ZornGen7AtomicSmmuIo26);
public:
    void free() override;
private:
    friend class ZornGen7RegisterMaps26;
    friend class ZornGen7SmmuDomain26;
    static IOReturn create(OSObject &actualMapOwner,OSObject &actualGuardOwner,
        IOMemoryDescriptor &,volatile unsigned char *actualRetainedView,
        uint32_t actualPhysical,size_t actualBytes,const ZornGen7AtomicSmmuGuard26 &,
        ZornGen7AtomicSmmuIo26 *&actualPartialOutput);
    bool bind(ArmSmmu4KIo &actualPrivateOutput);
    int access(size_t,unsigned,bool,uint64_t &);
    static int read32(void *,size_t,uint32_t *);
    static int read64(void *,size_t,uint64_t *);
    static int write32(void *,size_t,uint32_t);
    static int write64(void *,size_t,uint64_t);
    static int barrier(void *);
    struct Storage;Storage *storage_=nullptr;bool pinned_=false;
};
