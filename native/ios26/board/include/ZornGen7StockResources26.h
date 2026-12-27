// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include "ZornGen7StockIdentity26.h"
// Real same-root native resource resolution. The caller owns frozen topology,
// exclusive unpublished nodes and no-map/cache/CPU/TCSR authority separately.
// Promotion transfers actual DT links;it is not a readonly clone. Nubs remain
// unregistered/unstarted,and all actual partial references remain retained.
class ZornGen7StockResources26 final : public OSObject {
    OSDeclareDefaultStructors(ZornGen7StockResources26);
public:
    static IOReturn create(IOService &actualPlatform,IORegistryEntry &actualRoot,
        OSObject &actualFrozenTreeAndAccessOwner,ZornGen7StockResources26 *&actualPartialOutput);
    IOReturn readIdentity(const ZornGen7OperationGuard26 &,const ZornGen7StockAtomicAccess26 &,
        unsigned explicitLockPollBudget,ZornGen7StockIdentity26 *&actualPartialOutput);
    void free() override;
private:
    IOReturn resolve();
    struct Storage;Storage *storage_=nullptr;IORecursiveLock *gate_=nullptr;bool pinned_=false;
};
