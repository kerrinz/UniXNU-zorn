// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "ZornGen7OperationGuard26.h"
#include <IOKit/IOService.h>
class ZornGen7InactiveOwner26;
// Distinct nonblocking/IRQ-safe access callbacks. Ordinary sleepable operation
// guards cannot be substituted while the real remote spinlock is held. The
// retained owner covers real CPU/alias/reserved-SMEM/TCSR access and excludes
// competing APPS-side users for the complete read/lock lifetime. A descriptor,
// source address,CPU lock or successful map alone confers none of these rights.
struct ZornGen7StockAtomicAccess26 {
    void *cookie=nullptr;
    int (*admit)(void *,IOMemoryDescriptor &,uint32_t physical,unsigned width,bool write,uint32_t value)=nullptr;
    int (*observe)(void *,IOMemoryDescriptor &,uint32_t physical,unsigned width,bool write,uint32_t actualValue)=nullptr;
};
class ZornGen7StockIdentity26 final : public OSObject {
    OSDeclareDefaultStructors(ZornGen7StockIdentity26);
public:
    // Actual providers/immutable resource lists must already exist. The SMEM
    // source is its real no-map reserved region;TCSR is its actual syscon.
    // This does not construct physical descriptors or grant hardware rights.
    static IOReturn createAndRead(IOService &actualQfprom,IOService &actualSmem,
        IOService &actualTcsr,OSObject &actualCodeContextAndAccessOwner,
        const ZornGen7OperationGuard26 &actualMapGuard,const ZornGen7StockAtomicAccess26 &,
        unsigned explicitLockPollBudget,ZornGen7StockIdentity26 *&actualPartialOutput);
    IOReturn prepareHostTables(ZornGen7InactiveOwner26 &actualSameBoardParent);
    void free() override;
private:
    IOReturn readActual(unsigned);
    bool access(unsigned region,size_t offset,unsigned width,bool write,uint32_t &actualValue);
    bool word(size_t actualSmemOffset,uint32_t &actualValue);
    bool half(size_t actualSmemOffset,uint32_t &actualValue);
    bool findActualSocInfo(size_t &actualOffset,size_t &actualBytes);
    bool findPartitionItem(size_t actualStart,size_t actualBytes,size_t actualCacheline,
        size_t &actualOffset,size_t &actualItemBytes);
    struct Storage;Storage *storage_=nullptr;IOLock *gate_=nullptr;bool pinned_=false;
};
