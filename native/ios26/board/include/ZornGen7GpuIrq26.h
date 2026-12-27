/* SPDX-License-Identifier: GPL-2.0-only */
#pragma once
#include <IOKit/IOService.h>
#include <IOKit/IOWorkLoop.h>
#include "NativeAdrenoIrq.h"
class ZornGen7RegisterMaps26;class ZornGen7InactiveOwner26;class ZornGen7GpuIrqProvider26;
class ZornGen7HostGpuRegisters26;
// Real SPI300/INTID332 level-high,Group1/current-CPU route and mask/unmask
// authority plus actual powered GPU IRQ/GMU keepalive MMIO lifetime. DT tuple,
// OOB,attached CPU object or previous GMU/SMMU grant is not this authority.
// Normal deferred MMIO still requires the independent per-access operation guard.
struct ZornGen7GpuIrqAuthority26 {
    void *cookie=nullptr;
    int (*authorizeActualSpi)(void *,IOService &actualGpu,uint32_t actualIntid)=nullptr;
};
class ZornGen7GpuIrq26 final : public OSObject {
    OSDeclareDefaultStructors(ZornGen7GpuIrq26);
public:
    bool halted() const;
    void free() override;
private:
    friend class ZornGen7DarwinBoardOwner;
    friend class ZornGen7GpuIrqProvider26;
    friend class ZornGen7HostRing26;
    static IOReturn createDisabled(IOService &actualGpu,ZornGen7InactiveOwner26 &actualParent,
        ZornGen7RegisterMaps26 &,IOWorkLoop &,OSObject &actualAuthorityOwner,
        const ZornGen7GpuIrqAuthority26 &,ZornGen7GpuIrq26 *&actualPartialOutput);
    // Only the real completed register owner can enter the native path.
    // It checks the same GPU,parent,map and its actual retained live sources;
    // no caller boolean or substituted external IRQ grant is accepted.
    static IOReturn createDisabledWithNativeGic(IOService &,ZornGen7InactiveOwner26 &,
        ZornGen7RegisterMaps26 &,IOWorkLoop &,OSObject &,ZornGen7HostGpuRegisters26 &,
        ZornGen7GpuIrq26 *&);
    static IOReturn createDisabledImpl(IOService &,ZornGen7InactiveOwner26 &,
        ZornGen7RegisterMaps26 &,IOWorkLoop &,OSObject &,const ZornGen7GpuIrqAuthority26 &,
        ZornGen7HostGpuRegisters26 *,ZornGen7GpuIrq26 *&);
    IOReturn bindReceiver(OSObject &actualRingOwner,int (*actualConsume)(OSObject &,const NativeAdrenoIrqResult &));
    IOReturn armBoundReceiver();
    bool forwardAllowed() const;
    void primaryArrived();void stopFromProvider();void stopAndMask();
    static void action(OSObject *,class IOInterruptEventSource *,int);void handle();
    int access(uint32_t sourceWord,bool write,uint32_t &actualValue);
    int accessRingWord(uint32_t sourceWord,bool write,uint32_t &actualValue);
    bool acquireKeepalive();bool releaseKeepalive();
    static int read(void *,uint32_t,uint32_t *);static int write(void *,uint32_t,uint32_t);static int barrier(void *);
    struct Storage;Storage *storage_=nullptr;bool pinned_=false;
};
