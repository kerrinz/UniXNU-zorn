/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef ZORN_GEN7_CX_GDSC_REGISTER_ENABLE_H
#define ZORN_GEN7_CX_GDSC_REGISTER_ENABLE_H
#include "ZornGen7ArcCoreEnable.h"
#include "ZornGen7ColdBoot.h"
#include "ZornGen7RegisterConfig.h"
#include <IOKit/IOLocks.h>
#include <stddef.h>
#include <stdint.h>

namespace ZornGen7ColdBoot {
class GpuSmmuSharedCxReference;
}
namespace ZornGen7Smmu { class ControllerPower; }

namespace ZornGen7CxGdsc {
class Startup;
enum class Source : uint32_t { Unknown, ActualDirectCxWithHwStatusAndRetain };
struct Inputs {
    Source source;
    volatile void *control;
    size_t control_bytes;
    const volatile void *hw_status;
    size_t hw_status_bytes;
    uint32_t source_poll_count;
    IORecursiveLock *provider_gate;
    volatile bool *provider_enabled;
};
enum class Assessment : uint32_t {
    InputUnavailable, HardwareControlRefused, PowerStatusTimedOut, EnableReturned
};
struct Result {
    Assessment assessment;
    bool source_return_available;
    int32_t source_return;
    bool status_observed;
    uint32_t last_control;
    uint32_t last_status;
};

/* Source direct CX GDSC enable callback after its regulator core supplies
 * the actual registered provider, upstream supply and any required clock
 * access. The held gate covers both words and the provider software state.
 * This branch uses software collapse control and separate hardware status.
 * Source admission includes the actual absence of the alternate reset,
 * mailbox, collapse-vote, ICC and root-clock branches. The owner supplies
 * actual mappings, register access, poll count, state and their lifetimes.
 * The KGSL completion gate, regulator core counts and SMMU hint are callers.
 */
class RegisterEnable final {
public:
    explicit RegisterEnable(const Inputs &);
    Result enableActual();
    RegisterEnable(const RegisterEnable &)=delete;
    RegisterEnable &operator=(const RegisterEnable &)=delete;
private:
    friend class RegulatorCore;
    const Inputs inputs_;
    bool attempted_=false;
    Result result_{};
    bool hasDirectInputs() const;
    uint32_t readControl();
    uint32_t readStatus();
    bool pollPowerOn();
};

struct ActualArcParentSupply {
    const ZornGen7Rpmh::ActualCoreVoltageFields &core;
    const ZornGen7Rpmh::ActualCoreEnableFields &enable;
    ZornGen7Rpmh::NativeCoreConsumer &consumer;
    const ZornGen7Rpmh::ActualArcFields &rail;
    ZornGen7Rpmh::ArcVoter &voter;
    ZornGen7Rpmh::NativeCommandCache &cache;
    ZornGen7Rpmh::NativeReservation &reservation;
    ZornGen7Rpmh::NativeRegulatorNotifiers &notifiers;
};

/* The owner supplies the registered direct-CX provider, its actual core
 * fields and notifier chain, and the registered ARC parent-supply consumer.
 * This core owns the persistent operation for that parent reference. The
 * admitted CX registration uses direct logical collapse, no enable GPIO or
 * coupling, and the GDSC descriptor has no timing or load ops. Its provider
 * supplies the logical enabled cell consumed by gdsc_is_enabled.
 *
 * The startup gate encloses each reference operation. The owner establishes
 * the dependency lock order (CX core, ARC parent or GDSC provider) and pins
 * callbacks, mappings and registers for this epoch. The primary consumer is
 * entered through the CX completion wait. The SMMU helper applies
 * only when its distinct consumer resolves to this same live core and the
 * primary startup reference is held through the access scope.
 */
class RegulatorCore final {
public:
    RegulatorCore(IORecursiveLock *startup_gate, const ZornGen7Rpmh::ActualCoreVoltageFields &,
        const ZornGen7Rpmh::ActualCoreEnableFields &, ZornGen7Rpmh::NativeCoreConsumer &primary,
        const ActualArcParentSupply &, RegisterEnable &,
        ZornGen7Rpmh::NativeRegulatorNotifiers &);
    RegulatorCore(const RegulatorCore &) = delete;
    RegulatorCore &operator=(const RegulatorCore &) = delete;
private:
    friend class ZornGen7ColdBoot::GpuSmmuSharedCxReference;
    friend class ZornGen7Smmu::ControllerPower;
    friend class Completion;
    friend class Startup;
    IORecursiveLock *const startup_gate_;
    const ZornGen7Rpmh::ActualCoreVoltageFields core_;
    const ZornGen7Rpmh::ActualCoreEnableFields enable_;
    ZornGen7Rpmh::NativeCoreConsumer &primary_;
    IOLock *const parent_core_lock_;
    IOLock *const parent_aggregate_lock_;
    ZornGen7Rpmh::UncoupledArcCoreEnable parent_;
    RegisterEnable &registers_;
    ZornGen7Rpmh::NativeRegulatorNotifiers &notifiers_;
    bool primary_attempted_ = false, primary_held_ = false;
    bool underStartupGate() const;
    bool hasConsumer(const ZornGen7Rpmh::NativeCoreConsumer &) const;
    ZornGen7ColdBoot::OperationResult enablePrimary();
    ZornGen7ColdBoot::OperationResult enablePrimaryLocked();
    ZornGen7ColdBoot::OperationResult changeSharedReference(
        ZornGen7Rpmh::NativeCoreConsumer &, bool acquire, bool &held);
};

enum class WaitAssessment : uint32_t { InputUnavailable, Completed, DeadlineReached, NativeWaitUnavailable };
struct WaitResult {
    WaitAssessment assessment;
    bool native_return_available;
    int32_t native_return;
};
struct EnablePrefixResult {
    WaitResult wait;
    ZornGen7ColdBoot::OperationResult regulator;
};

/* Persistent CX completion and disable notifier on the same registered core.
 * The owner supplies the exact retained register view covering the Gen7.9.1
 * CFG word. The Linux GMU view or a source-qualified GPUCC alias must identify
 * the same actual word; the logical origin never grants register access.
 * It keeps the core, chain, this node and readable mapping live
 * through every callback, including collapse, and owns notifier retirement.
 *
 * Registration and waiting run under the actual device startup gate. Normal
 * disable arms the completion after the original skip-TLB hint and before
 * regulator_disable, without the core lock already held. The core delivers
 * synchronous disable events under its dependency lock. The callback takes
 * the separate completion lock and can run while a caller waits at the
 * startup gate. Wait outcomes remain distinct from the regulator result.
 */
class Completion final {
public:
    Completion(RegulatorCore &, IOLock *completion_lock, const ZornGen7RegisterConfig::Region &registered_gmu);
    ZornGen7Rpmh::NativeNotifierResult registerActual(ZornGen7Rpmh::NativeNotifierNode **actual_head);
    bool armForNormalDisable();
    EnablePrefixResult waitAndEnablePrimary();
    Completion(const Completion &) = delete;
    Completion &operator=(const Completion &) = delete;
private:
    friend class Startup;
    struct Node final : ZornGen7Rpmh::NativeNotifierNode { Completion &owner; };
    RegulatorCore &regulator_;
    IOLock *const lock_;
    const ZornGen7RegisterConfig::Region gmu_;
    Node node_;
    bool registration_attempted_ = false, enable_attempted_ = false;
    bool registered_ = false, completed_ = false, waiting_for_disable_ = false;
    WaitResult waitActual();
    EnablePrefixResult primary_result_{};
    EnablePrefixResult enableOrBorrowForStartup();
    void clearWaitAfterHint();
    void observeCollapseStatus();
    static int32_t receiveDisable(ZornGen7Rpmh::NativeNotifierNode *, const ZornGen7Rpmh::NativeVoltageNotification &);
};
}
#endif
