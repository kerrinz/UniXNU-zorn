// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "ZornGen7RegisterConfig.h"
#include <IOKit/IOService.h>
#include <IOKit/IOWorkLoop.h>
class ZornGen7RegisterMaps26;
class ZornGen7DarwinBoardOwner;
class ZornGen7SmmuDomain26;
class ZornGen7GmuIrqProvider26;
class ZornGen7ScmOwner26;
// Genuine cold-exclusive source SPI/Group1/current-CPU route, level-high and
// mask/unmask authority, retained through deferred work and uncertain failure.
// DT tuples/native CPU locks/attached objects supply none of these rights.
struct ZornGen7GmuIrqAuthority26 {
    void *cookie=nullptr;
    int (*authorizeActualSpi)(void *,IOService &actualGmu,unsigned source,uint32_t intid)=nullptr;
};
class ZornGen7GmuIrq26 final : public OSObject {
    OSDeclareDefaultStructors(ZornGen7GmuIrq26);
public:
    bool halted() const;
    void free() override;
private:
    friend class ZornGen7DarwinBoardOwner;
    friend class ZornGen7SmmuDomain26;
    friend class ZornGen7BootBuffers26;
    friend class ZornGen7HwschedBuffers26;
    friend class ZornGen7DirectHfi26;
    friend class ZornGen7HwschedHfi26;
    friend class ZornGen7GmuIrqProvider26;
    static IOReturn createDisabled(IOService &actualGmu,ZornGen7RegisterMaps26 &,IOWorkLoop &,
        OSObject &actualAuthorityOwner,const ZornGen7GmuIrqAuthority26 &,ZornGen7GmuIrq26 *&);
    // Private source-ordered native backend: only the board's completed CX
    // security path may call it while its actual startup gate is held. The
    // real SCM session stays retained;GIC returns remain actual operations,
    // never a substituted external grant or IRQ-delivery acknowledgement.
    static IOReturn createDisabledWithNativeGic(IOService &,ZornGen7RegisterMaps26 &,IOWorkLoop &,
        OSObject &,ZornGen7ScmOwner26 &actualCompletedCxOwner,const IORecursiveLock &actualStartupGate,
        ZornGen7GmuIrq26 *&);
    static IOReturn createDisabledImpl(IOService &,ZornGen7RegisterMaps26 &,IOWorkLoop &,
        OSObject &,const ZornGen7GmuIrqAuthority26 &,ZornGen7ScmOwner26 *,ZornGen7GmuIrq26 *&);
    ZornGen7RegisterConfig::CheckedResult configure(const ZornGen7RegisterConfig::Parameters &);
    // No default/synthetic HFI consumer: bind the real retained receiver before
    // future enable. This candidate's HFI/GMU protocol applicability remains
    // independently required; this method is not yet a startup caller.
    IOReturn bindReceiver(OSObject &,int (*actualConsumeHfi)(OSObject &,uint32_t));
    IOReturn armBoundReceiver();
    IOReturn bindHwschedReceiver(OSObject &,int (*actualConsume)(OSObject &,uint32_t));
    IOReturn enableHwschedAsync(OSObject &actualBoundReceiver);
    int accessHfiWord(uint32_t,bool,uint32_t &);
    int accessIrqWord(uint32_t,bool,uint32_t &);
    bool forwardAllowed() const;
    void primaryArrived();
    void stopFromProvider();
    void stopAndMask();
    static int clearFault(OSObject &);
    static void action(OSObject *,class IOInterruptEventSource *,int);
    void handle(unsigned);
    struct Storage;Storage *storage_=nullptr;bool pinned_=false;
};
