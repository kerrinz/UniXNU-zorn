/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef ZORN_GEN7_CX_STARTUP_H
#define ZORN_GEN7_CX_STARTUP_H
#include "ZornGen7SmmuStage1Tlb.h"

namespace ZornGen7ColdBoot { class HwschedRunningBandwidthBackend; }

namespace ZornGen7Smmu {
struct RuntimeGetResult {
    ZornGen7ColdBoot::OperationResult operation;
    const ControllerPower::Reference *active_controller;
};

/* Implemented by the actual registered controller PM owner. An acquired
 * runtime use holds the same controller reference through flush and normal
 * put. The returned pointer identifies that persistent controller pin.
 * The owner retains the reached state and surviving borrows on failure
 * or an unobservable return.
 */
class ControllerRuntimePm {
public:
    ControllerRuntimePm(const ControllerRuntimePm &) = delete;
    ControllerRuntimePm &operator=(const ControllerRuntimePm &) = delete;
protected:
    explicit ControllerRuntimePm(ControllerPower &power) : power_(power) {}
    ~ControllerRuntimePm() = default;
    virtual RuntimeGetResult resumeAndGetActual() = 0;
    virtual ZornGen7ColdBoot::OperationResult markLastBusyActual(const ControllerPower::Reference &) = 0;
    virtual ZornGen7ColdBoot::OperationResult putAutosuspendActual(const ControllerPower::Reference &) = 0;
private:
    friend class ZornGen7CxGdsc::Startup;
    ControllerPower &power_;
};

struct BoundStartupDomain {
    Stage1TlbDomain &domain;
    ControllerRuntimePm &runtime_pm;
};
struct ActualStartupTlbDomains {
    const BoundStartupDomain &user;
    const BoundStartupDomain *const *lpac;
    const BoundStartupDomain *const *gmu;
};
}

namespace ZornGen7CxGdsc {
/* Cold start with the actual registered CX regulator and attached S1 domains.
 * Null values in the supplied optional cells denote observed absence. The
 * real startup owner pins each domain and its native PM lifetime under the
 * same gate. An observed wait deadline retains its separate raw outcome.
 */
class Startup final {
public:
    Startup(Completion &, const ZornGen7Smmu::ActualStartupTlbDomains &);
    Startup(const Startup &) = delete;
    Startup &operator=(const Startup &) = delete;

    ZornGen7ColdBoot::OperationResult runActual(IORecursiveLock *startup_gate,
        const ZornGen7RegisterConfig::Region &gmu_registers);
private:
    friend class ZornGen7ColdBoot::HwschedRunningBandwidthBackend;
    Completion &completion_;
    const ZornGen7Smmu::ActualStartupTlbDomains domains_;
    bool attempted_ = false;
    bool completed_ = false;
    bool usesGpuBankViews(const ArmSmmu4KMmio &user, const ArmSmmu4KMmio *lpac) const;
    bool bound(const ZornGen7Smmu::BoundStartupDomain &) const;
    static ZornGen7ColdBoot::OperationResult flushActual(const ZornGen7Smmu::BoundStartupDomain &);
};
}
#endif
