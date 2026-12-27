/* SPDX-License-Identifier: GPL-2.0-only */
#pragma once
#include <libkern/c++/OSObject.h>
#include <IOKit/IOLocks.h>
#include <IOKit/IOReturn.h>
#include "ZornGen7RpmhXoClock.h"
namespace ZornGen7Icc {class NativeIccClock;}
class IORegistryEntry;class ZornGen7RscRuntime26;class ZornGen7IccInputs26;
// Persistent real HLOS voter/domain/batch owner. This is source preparation,
// not a successful vote, full ICC provider or hardware authority.
class ZornGen7IccVoter26 final : public OSObject {
    OSDeclareDefaultStructors(ZornGen7IccVoter26);
public:
    void free() override;
private:
    friend class ZornGen7IccInputs26;
    static IOReturn create(IORegistryEntry &actualRoot,OSObject &actualTreeOwner,
        ZornGen7RscRuntime26 &,ZornGen7Rpmh::NativeCommandCache &,ZornGen7Rpmh::NativeReservation &,
        const ZornGen7Rpmh::ActualXoCommandDbSnapshot &,OSObject &actualSnapshotOwner,
        ZornGen7Icc::NativeIccClock &,OSObject &actualClockOwner,ZornGen7IccVoter26 *&);
    static IOReturn createResources(IORegistryEntry &,OSObject &,ZornGen7RscRuntime26 &,
        ZornGen7Rpmh::NativeCommandCache &,ZornGen7Rpmh::NativeReservation &,
        ZornGen7Rpmh::NativeCommandDbResourceReader &,OSObject &,ZornGen7Icc::NativeIccClock &,OSObject &,ZornGen7IccVoter26 *&);
    static IOReturn createInput(IORegistryEntry &,OSObject &,ZornGen7RscRuntime26 &,
        ZornGen7Rpmh::NativeCommandCache &,ZornGen7Rpmh::NativeReservation &,
        const ZornGen7Rpmh::ActualXoCommandDbSnapshot *,ZornGen7Rpmh::NativeCommandDbResourceReader *,OSObject &,
        ZornGen7Icc::NativeIccClock &,OSObject &,ZornGen7IccVoter26 *&);
    bool prepare();bool prepareGraph();bool sourceReady() const;
    bool prepareGraphSlice(size_t firstProvider, size_t lastProvider, size_t firstNode, size_t lastNode,
                           size_t firstBcm, size_t lastBcm);
    IOReturn prepareDisplayRegisterBandwidth(IORecursiveLock *actualStartupGate);
    IOReturn initializeInitialVotes(IORecursiveLock *actualStartupGate);
    IOReturn acquireQosProxy(IORecursiveLock *actualStartupGate);
    IOReturn recommitNormalQos(IORecursiveLock *actualStartupGate);
    IOReturn setTbuPowerBandwidth(IORecursiveLock *,bool raise);
    IOReturn setDisplayRegisterBandwidth(IORecursiveLock *actualStartupGate, uint32_t peakKbps);
    IOReturn applyBootstrapBandwidth(IORecursiveLock *actualStartupGate,uint32_t actualSourcePeak);
    IOReturn finishHostBootstrap(IORecursiveLock *actualStartupGate);
    IOReturn applyHostAverageMbps(IORecursiveLock *actualStartupGate,uint32_t actualSourceAverage);
    struct Storage;Storage *storage_=nullptr;bool pinned_=false;
};
