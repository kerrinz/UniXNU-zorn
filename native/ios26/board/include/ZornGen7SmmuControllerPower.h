/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef ZORN_GEN7_SMMU_CONTROLLER_POWER_H
#define ZORN_GEN7_SMMU_CONTROLLER_POWER_H
#include "ArmSmmu4KMmio.h"
#include "ZornGen7CxGdscRegisterEnable.h"
#include "ZornGen7NativeCcfBulk.h"
#include "ZornGen7NativeIccProvider.h"

class ZornGen7SmmuRuntimePm26;
class ZornGen7DarwinBoardOwner;
namespace ZornGen7Smmu {
class Stage1TlbDomain;
struct ControllerPowerFields {
    IOLock *power_lock;
    volatile int32_t *power_count;
    const volatile int32_t *registered_regulators;
    const volatile bool *has_resume_callback;
    const volatile bool *has_suspend_callback;
    ZornGen7Clock::ActualCcfBulkFields clocks;
    ZornGen7Icc::NativePath *const *icc_path;
    ZornGen7Icc::NativeConstraintApplication::Owner *icc_owner;
    ArmSmmu4KMmio *global_page;
    // Optional real guarded native IO, owned and filled by the same root.
    // A present but unbound view is unavailable; never fall back to raw MMIO.
    const ArmSmmu4KIo *guarded_global_io=nullptr;
};

/* One owned startup epoch of the GPU QSMMUv500 controller. The native root
 * supplies the controller's registered vdd consumer, CCF slots, canonical
 * power lock and count, and the actual optional controller ICC path. The
 * KGSL IOMMU vddcx consumer and the TBU are separate registrations.
 *
 * The actual caller holds the same startup gate as the primary CX reference.
 * The controller power lock encloses count changes and the full transition.
 * Every reference and partially reached resource stays live through failure.
 * An inherited positive power count can be shared and balanced. Last-use
 * suspend requires this object's own completed transition, the actual global
 * register mapping and a caller authorized for the normal suspend callback.
 * The primary CX reference stays pinned through the shared regulator put.
 *
 * The root owns runtime-PM activation, usage references and autosuspend
 * dispatch. These operations implement the controller callbacks that root
 * can call under its established gate and lifetime contract.
 */
class ControllerPower final {
public:
    class Reference final {
    public:
        explicit Reference(ControllerPower &);
        Reference(const Reference &) = delete;
        Reference &operator=(const Reference &) = delete;
    private:
        friend class ControllerPower;
        friend class ::ZornGen7SmmuRuntimePm26;
        friend class Stage1TlbDomain;
        ControllerPower &controller_;
        bool attempted_ = false, held_ = false;
    };

    ControllerPower(const ControllerPowerFields &, ZornGen7CxGdsc::RegulatorCore &,
        ZornGen7Rpmh::NativeCoreConsumer &registered_vdd);
    ControllerPower(const ControllerPower &) = delete;
    ControllerPower &operator=(const ControllerPower &) = delete;

    ZornGen7ColdBoot::OperationResult resumeActual(Reference &);
    ZornGen7ColdBoot::OperationResult suspendActual(Reference &);
private:
    friend class ::ZornGen7SmmuRuntimePm26;
    friend class ::ZornGen7DarwinBoardOwner;
    uint32_t resume_phase_=0;
    ZornGen7Clock::CcfBulkResult resume_clocks_{};
    friend class Stage1TlbDomain;
    friend class ZornGen7CxGdsc::Startup;
    const ControllerPowerFields fields_;
    ZornGen7CxGdsc::RegulatorCore &cx_;
    ZornGen7Rpmh::NativeCoreConsumer &vdd_;
    ZornGen7Clock::NativeCcfBulk clocks_;
    ZornGen7Icc::NativePath *active_path_ = nullptr;
    bool transition_live_ = false;
    bool supply_held_ = false, suspended_or_retained_ = false;

    bool underStartupGate() const;
    bool context(const Reference &) const;
    bool pathMatches(ZornGen7Icc::NativePath *) const;
    ZornGen7ColdBoot::OperationResult voteActual(ZornGen7Icc::NativePath *, uint32_t peak_kbps);
    ZornGen7ColdBoot::OperationResult resumeLocked(Reference &);
    ZornGen7ColdBoot::OperationResult suspendLocked(Reference &);
};
}
#endif
