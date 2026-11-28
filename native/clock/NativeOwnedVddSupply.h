/* SPDX-License-Identifier: GPL-2.0-only */
#pragma once
#include "ZornGen7OwnedArcVoltage.h"
namespace ZornGen7Rpmh {
class NativeVddRail;
// Concrete companion to NativeVddRail for a registered ARC core with a real
// supply chain. Each request owns fresh persistent IRQ-visible leaf storage.
// No runtime callback table, supplied success or flattened supply view.
class NativeOwnedVddSupply final {
    friend class NativeVddRail;
    friend class ::ZornGen7DarwinBoardOwner;
    NativeOwnedVddSupply(NativeOwnedArcCore &,NativeCoreConsumer &,
        NativeCommandCache &,NativeReservation &,IORecursiveLock *);
    bool prepareActualHeldStartup();
    bool voltageActual(int32_t,int32_t,CoreVoltageResult &);
    bool enableActual(CoreEnableResult &);
    bool disableActual(CoreDisableResult &);
    bool context() const;
    void *allocatePersistent(size_t,size_t,void *&);
    struct VoltageFrame;struct EnableFrame;struct DisableFrame;
    NativeOwnedArcEnable prototype_;
    VoltageFrame *voltages_=nullptr;
    EnableFrame *enables_=nullptr,*active_=nullptr;
    DisableFrame *disables_=nullptr;
    bool prepared_=false,retained_=false;
    void *unpublished_=nullptr;
    NativeOwnedVddSupply(const NativeOwnedVddSupply &)=delete;
    NativeOwnedVddSupply &operator=(const NativeOwnedVddSupply &)=delete;
};
}
