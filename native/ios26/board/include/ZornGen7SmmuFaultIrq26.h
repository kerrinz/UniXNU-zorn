// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "ZornGen7NativeSmmuIrqResult26.h"
#include "ArmSmmu4KProgram.h"
#include <IOKit/IOService.h>
class ZornGen7SmmuDomain26;
// Independent cold exclusive SPI/Group1/current-CPU routing and masking grant.
// Source tuples and context numbers do not establish these hardware rights.
struct ZornGen7SmmuFaultIrqAuthority26 {
    void *cookie=nullptr;
    // Real global SPI/Group1/current-CPU routing and mask authority, distinct
    // from any context-bank IRQ grant. No source tuple is a hardware lease.
    int (*authorizeActualGlobalSpi)(void *,IOService &actualController,
        unsigned source,uint32_t intid)=nullptr;
    // Exclusive controller fault-control/global-sync access. Covers every
    // current user; may not be inferred from ownership of one bank or stream.
    int (*acquireActualFaultControl)(void *,IOService &actualController,
        uint32_t actualBefore,uint32_t proposedAfter)=nullptr;
    int (*authorizeActualContextSpi)(void *,IOService &actualController,
        IOService &actualConsumer,unsigned actualBank,unsigned source,uint32_t intid)=nullptr;
};
class ZornGen7SmmuFaultIrq26 final : public OSObject {
    OSDeclareDefaultStructors(ZornGen7SmmuFaultIrq26);
public:
    void free() override;
private:
    friend class ZornGen7SmmuDomain26;
    enum class Scope {Context,Global};
    static IOReturn createAndArm(IOService &,IOService &,Scope,unsigned actualBank,
        unsigned actualObservedBanks,const ArmSmmu4KIo &actualOwnedContext,
        OSObject &actualContextOwner,OSObject &actualAuthorityOwner,
        const ZornGen7SmmuFaultIrqAuthority26 &,OSObject &actualParentWithHeldPower,
        void (*actualFaultStop)(void *),void *actualParentContext,
        ZornGen7SmmuFaultIrq26 *&actualPartialOutput);
    static IOReturn createMasked(IOService &,IOService &,Scope,unsigned actualBank,
        unsigned actualObservedBanks,const ArmSmmu4KIo &actualOwnedContext,
        OSObject &actualContextOwner,OSObject &actualAuthorityOwner,
        const ZornGen7SmmuFaultIrqAuthority26 &,OSObject &actualParentWithHeldPower,
        void (*actualFaultStop)(void *),void *actualParentContext,
        ZornGen7SmmuFaultIrq26 *&actualPartialOutput);
    static IOReturn createNativeGlobalMasked(IOService &,unsigned,const ArmSmmu4KIo &,
        OSObject &,OSObject &,void (*)(void *),void *,ZornGen7SmmuFaultIrq26 *&,ZornGen7NativeSmmuIrqResult26 &,
        OSObject &authorityOwner,const ZornGen7SmmuFaultIrqAuthority26 *);
    static IOReturn createMaskedImpl(IOService &,IOService &,Scope,unsigned,unsigned,const ArmSmmu4KIo &,
        OSObject &,OSObject &,const ZornGen7SmmuFaultIrqAuthority26 *,OSObject &,
        void (*)(void *),void *,ZornGen7SmmuFaultIrq26 *&,bool nativeGlobal);
    IOReturn arm();
    IOReturn armNativeGlobalAfterControl();
    IOReturn armImpl(bool actualNativeGlobalControlReady);
    bool ready() const;
    IOReturn verifyNoFault();
    void observeAndContain();
    static void deliver(void *,uint32_t);
    struct Storage;Storage *storage_=nullptr;bool pinned_=false;
};
