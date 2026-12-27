/* SPDX-License-Identifier: GPL-2.0-only */
#include "ZornGen7CxGdscRegisterEnable.h"
#include "ZornGen7DarwinCompletionImports.h"
#include "gen7_reg.h"
#include <IOKit/IOLib.h>
#include <kern/clock.h>
#include <libkern/OSAtomic.h>
#include <libkern/OSByteOrder.h>

namespace ZornGen7CxGdsc {
namespace {
using ZornGen7ColdBoot::Disposition;
using ZornGen7ColdBoot::OperationResult;
using ZornGen7ColdBoot::StatusDomain;
constexpr uint32_t hardwareControl = 1u << 1;
constexpr uint32_t softwareCollapse = 1u;
constexpr uint32_t retainFlipFlops = 1u << 11;
constexpr uint32_t powerOn = 1u << 31;
constexpr int32_t sourceBusy = -16;
constexpr int32_t sourceTimedOut = -110;
constexpr int32_t sourcePermissionDenied = -1;
constexpr uint32_t changeStatus = 1u << 3;
constexpr uint64_t regulatorEventDisable = 0x80;
constexpr uint32_t collapseDone = 1u << 15;
constexpr uint64_t interruptMask = (uint64_t(1) << 6) | (uint64_t(1) << 7) | (uint64_t(1) << 8);
constexpr OperationResult unavailable{Disposition::Unavailable, StatusDomain::Unavailable, 0, 0};

OperationResult sourceReturned(int32_t raw)
{
    return {raw ? Disposition::Failed : Disposition::Complete, StatusDomain::Platform32, 1, uint32_t(raw)};
}

bool fitsWord(const volatile void *mapping, size_t bytes)
{
    const uintptr_t base = reinterpret_cast<uintptr_t>(mapping);
    return base && base % alignof(uint32_t) == 0 && base <= UINTPTR_MAX - 3 &&
        bytes >= sizeof(uint32_t);
}

size_t collapseWordOffset(const ZornGen7RegisterConfig::Region &region)
{
    return (size_t(GEN7_GPU_CC_CX_CFG_GDSCR) - region.source_word_origin) * sizeof(uint32_t);
}

bool admitsCollapseWord(const ZornGen7RegisterConfig::Region &region)
{
    if (!fitsWord(region.mapped, region.bytes) || region.source_word_origin > GEN7_GPU_CC_CX_CFG_GDSCR)
        return false;
    const size_t offset = collapseWordOffset(region);
    return offset <= region.bytes - sizeof(uint32_t) &&
        reinterpret_cast<uintptr_t>(region.mapped) <= UINTPTR_MAX - offset - (sizeof(uint32_t) - 1);
}

void writeControl(volatile void *mapping, uint32_t value)
{
    OSSynchronizeIO();
    OSWriteLittleInt32(mapping, 0, value);
}

void waitForRegulatorRamp(uint32_t us)
{
    uint32_t ms = us / 1000u;
    us %= 1000u;
    if (ms >= 20u)
        IOSleep(ms);
    else
        us += ms * 1000u;
    if (us >= 10u)
        delay_for_interval_with_leeway(us, 100, 1000);
    else
        IODelay(us);
}
}

RegisterEnable::RegisterEnable(const Inputs &inputs) : inputs_(inputs) {}

bool RegisterEnable::hasDirectInputs() const
{
    const auto &f = inputs_;
    return f.source == Source::ActualDirectCxWithHwStatusAndRetain && f.provider_gate &&
        f.provider_enabled && f.source_poll_count <= INT32_MAX && f.control != f.hw_status &&
        fitsWord(f.control, f.control_bytes) && fitsWord(f.hw_status, f.hw_status_bytes);
}

uint32_t RegisterEnable::readControl()
{
    result_.last_control = OSReadLittleInt32(inputs_.control, 0);
    OSSynchronizeIO();
    return result_.last_control;
}

uint32_t RegisterEnable::readStatus()
{
    result_.last_status = OSReadLittleInt32(inputs_.hw_status, 0);
    OSSynchronizeIO();
    result_.status_observed = true;
    return result_.last_status;
}

bool RegisterEnable::pollPowerOn()
{
    for (uint32_t remaining = inputs_.source_poll_count; remaining; --remaining) {
        if (readStatus() & powerOn) return true;
        IODelay(1);
    }
    return false;
}

Result RegisterEnable::enableActual()
{
    const auto &f = inputs_;
    if ((__builtin_arm_rsr64("DAIF") & interruptMask) || !f.provider_gate ||
        !IORecursiveLockHaveLock(f.provider_gate) || attempted_) return {};
    attempted_ = true;
    if (!hasDirectInputs())
        return result_;

    if (readControl() & hardwareControl) {
        result_.assessment = Assessment::HardwareControlRefused;
        result_.source_return_available = true;
        result_.source_return = sourceBusy;
        return result_;
    }

    const uint32_t released = readControl() & ~softwareCollapse;
    writeControl(f.control, released);
    readControl();
    IODelay(1);
    if (!pollPowerOn()) {
        readControl();
        readStatus();
        // The source status check takes a second sample window on this
        // separate HW status mapping within the same enable attempt.
        if (!pollPowerOn()) {
            readControl();
            readStatus();
            result_.assessment = Assessment::PowerStatusTimedOut;
            result_.source_return_available = true;
            result_.source_return = sourceTimedOut;
            return result_;
        }
    }

    if (!(released & retainFlipFlops)) writeControl(f.control, released | retainFlipFlops);
    IODelay(1);
    IODelay(1);
    __atomic_store_n(f.provider_enabled, true, __ATOMIC_RELAXED);
    result_.assessment = Assessment::EnableReturned;
    result_.source_return_available = true;
    return result_;
}

RegulatorCore::RegulatorCore(IORecursiveLock *startup_gate,
    const ZornGen7Rpmh::ActualCoreVoltageFields &core, const ZornGen7Rpmh::ActualCoreEnableFields &enable,
    ZornGen7Rpmh::NativeCoreConsumer &primary, const ActualArcParentSupply &parent,
    RegisterEnable &registers, ZornGen7Rpmh::NativeRegulatorNotifiers &notifiers)
    : startup_gate_(startup_gate), core_(core), enable_(enable), primary_(primary),
      parent_core_lock_(parent.core.dependent_lock), parent_aggregate_lock_(parent.rail.aggregate_lock),
      parent_(parent.core, parent.enable, &parent.consumer, parent.rail, &parent.voter,
          parent.cache, parent.reservation, parent.notifiers),
      registers_(registers), notifiers_(notifiers)
{}

bool RegulatorCore::underStartupGate() const
{
    return !(__builtin_arm_rsr64("DAIF") & interruptMask) && startup_gate_ &&
        IORecursiveLockHaveLock(startup_gate_);
}

bool RegulatorCore::hasConsumer(const ZornGen7Rpmh::NativeCoreConsumer &consumer) const
{
    if (!core_.consumers)
        return false;
    for (auto *entry = *core_.consumers; entry; entry = entry->next)
        if (entry == &consumer)
            return true;
    return false;
}

OperationResult RegulatorCore::enablePrimary()
{
    if (!underStartupGate() || primary_attempted_ || !core_.dependent_lock)
        return unavailable;
    primary_attempted_ = true;
    IOLockLock(core_.dependent_lock);
    const auto result = enablePrimaryLocked();
    IOLockUnlock(core_.dependent_lock);
    return result;
}

OperationResult RegulatorCore::enablePrimaryLocked()
{
    if (!core_.has_supply || !*core_.has_supply || !core_.n_coupled || *core_.n_coupled != 1 ||
        !enable_.use_count || !hasConsumer(primary_) ||
        *enable_.use_count == UINT32_MAX || primary_.enable_count == UINT32_MAX)
        return unavailable;

    const bool first = *enable_.use_count == 0;
    if (first) {
        if (parent_core_lock_ == core_.dependent_lock || parent_aggregate_lock_ == core_.dependent_lock ||
            !registers_.hasDirectInputs() || !core_.valid_ops_mask ||
            !enable_.has_enable_gpio || *enable_.has_enable_gpio ||
            !enable_.constraint_enable_time || !enable_.descriptor_enable_time || *enable_.descriptor_enable_time ||
            !enable_.off_on_delay || *enable_.off_on_delay || !enable_.poll_enabled_time || *enable_.poll_enabled_time)
            return unavailable;
        const auto supply = parent_.enableActual();
        if (!supply.source_return_available)
            return unavailable;
        if (supply.source_return)
            return sourceReturned(supply.source_return);
    }

    // Direct gdsc_ops has neither get_optimum_mode nor set_load.
    ++primary_.enable_count;
    if (first) {
        const auto &provider = registers_.inputs_;
        IORecursiveLockLock(provider.provider_gate);
        const bool enabled = __atomic_load_n(provider.provider_enabled, __ATOMIC_RELAXED);
        const bool can_enable = (*core_.valid_ops_mask & changeStatus) != 0;
        Result hardware{};
        int32_t ramp = 0;
        if (!enabled && can_enable) {
            ramp = int32_t(*enable_.constraint_enable_time);
            hardware = registers_.enableActual();
        }
        IORecursiveLockUnlock(provider.provider_gate);

        if (!enabled) {
            if (!can_enable || (hardware.source_return_available && hardware.source_return)) {
                // Preserve the source consumer undo. The acquired parent is retained.
                if (primary_.enable_count)
                    --primary_.enable_count;
                return sourceReturned(can_enable ? hardware.source_return : sourcePermissionDenied);
            }
            if (!hardware.source_return_available || hardware.assessment != Assessment::EnableReturned)
                return unavailable;
            waitForRegulatorRamp(ramp < 0 ? 0u : uint32_t(ramp));
            const ZornGen7Rpmh::NativeVoltageNotification event{0x1000, nullptr, false, 0};
            if (!notifiers_.callActual(event).actual_return_available)
                return unavailable;
        }
    }
    *enable_.use_count = *enable_.use_count + 1u;
    primary_held_ = true;
    return sourceReturned(0);
}

OperationResult RegulatorCore::changeSharedReference(ZornGen7Rpmh::NativeCoreConsumer &consumer,
    bool acquire, bool &held)
{
    if (!underStartupGate() || !core_.dependent_lock)
        return unavailable;
    IOLockLock(core_.dependent_lock);
    auto result = unavailable;
    if (primary_held_ && primary_.enable_count && &consumer != &primary_ &&
        held != acquire && *core_.n_coupled == 1 && hasConsumer(primary_) && hasConsumer(consumer)) {
        const uint32_t use_count = *enable_.use_count;
        if (acquire && use_count && use_count < UINT32_MAX && consumer.enable_count < UINT32_MAX) {
            ++consumer.enable_count;
            *enable_.use_count = use_count + 1u;
            held = true;
            result = sourceReturned(0);
        } else if (!acquire && use_count > 1 && consumer.enable_count) {
            *enable_.use_count = use_count - 1u;
            --consumer.enable_count;
            held = false;
            result = sourceReturned(0);
        }
    }
    IOLockUnlock(core_.dependent_lock);
    return result;
}

Completion::Completion(RegulatorCore &regulator, IOLock *lock, const ZornGen7RegisterConfig::Region &gmu)
    : regulator_(regulator), lock_(lock), gmu_(gmu), node_{{receiveDisable, nullptr, 0}, *this}
{}

ZornGen7Rpmh::NativeNotifierResult Completion::registerActual(ZornGen7Rpmh::NativeNotifierNode **actual_head)
{
    if (!regulator_.underStartupGate() || registration_attempted_ || !lock_ ||
        !regulator_.core_.dependent_lock || lock_ == regulator_.core_.dependent_lock || !admitsCollapseWord(gmu_))
        return {};

    registration_attempted_ = true;
    IOLockLock(lock_);
    completed_ = true; // Initial complete_all precedes registration. No waiter is visible yet.
    IOLockUnlock(lock_);
    const auto result = regulator_.notifiers_.registerActual(actual_head, node_);
    if (result.actual_return_available && result.actual_return == 0) {
        IOLockLock(lock_);
        registered_ = true;
        IOLockUnlock(lock_);
    }
    return result;
}

bool Completion::armForNormalDisable()
{
    if (!regulator_.underStartupGate() || !registration_attempted_)
        return false;
    // Serialize the reinitialization against an in-flight disable notifier.
    IOLockLock(regulator_.core_.dependent_lock);
    IOLockLock(lock_);
    const bool armed = registered_;
    if (armed) {
        completed_ = false;
        waiting_for_disable_ = true;
    }
    IOLockUnlock(lock_);
    IOLockUnlock(regulator_.core_.dependent_lock);
    return armed;
}

WaitResult Completion::waitActual()
{
    WaitResult result{};
    uint64_t deadline = 0;
    clock_interval_to_deadline(5000, 1000000, &deadline);
    IOLockLock(lock_);
    if (registered_) {
        for (;;) {
            if (completed_) {
                result.assessment = WaitAssessment::Completed;
                break;
            }
            wait_result_t raw = assert_wait_deadline(&completed_, THREAD_UNINT, deadline);
            IOLockUnlock(lock_);
            if (raw == THREAD_WAITING)
                raw = thread_block(THREAD_CONTINUE_NULL);
            IOLockLock(lock_);
            result.native_return_available = true;
            result.native_return = raw;
            if (completed_ || raw == THREAD_AWAKENED)
                continue;
            result.assessment = raw == THREAD_TIMED_OUT ? WaitAssessment::DeadlineReached :
                WaitAssessment::NativeWaitUnavailable;
            break;
        }
    }
    IOLockUnlock(lock_);
    return result;
}

EnablePrefixResult Completion::waitAndEnablePrimary()
{
    EnablePrefixResult result{{}, unavailable};
    if (!regulator_.underStartupGate() || !registration_attempted_ || enable_attempted_)
        return result;
    enable_attempted_ = true;
    result.wait = waitActual();
    if (result.wait.assessment == WaitAssessment::Completed)
        result.regulator = regulator_.enablePrimary();
    primary_result_=result;
    return result;
}
EnablePrefixResult Completion::enableOrBorrowForStartup()
{
    if(!regulator_.underStartupGate())return {{},unavailable};
    if(!enable_attempted_)return waitAndEnablePrimary();
    // Reuse only this same live reference, originally acquired by actual
    // wait/enable. Never replay a failed attempt or manufacture source0.
    if(primary_result_.wait.assessment!=WaitAssessment::Completed ||
       primary_result_.regulator.disposition!=Disposition::Complete ||
       !regulator_.core_.dependent_lock)return {{},unavailable};
    IOLockLock(regulator_.core_.dependent_lock);
    IOLockLock(lock_);
    const bool held=registered_ && completed_ && !waiting_for_disable_ &&
        regulator_.primary_held_ && regulator_.primary_.enable_count &&
        regulator_.enable_.use_count && *regulator_.enable_.use_count &&
        regulator_.hasConsumer(regulator_.primary_);
    IOLockUnlock(lock_);
    IOLockUnlock(regulator_.core_.dependent_lock);
    return held?primary_result_:EnablePrefixResult{{},unavailable};
}

void Completion::clearWaitAfterHint()
{
    IOLockLock(regulator_.core_.dependent_lock);
    IOLockLock(lock_);
    waiting_for_disable_ = false;
    IOLockUnlock(lock_);
    IOLockUnlock(regulator_.core_.dependent_lock);
}

void Completion::observeCollapseStatus()
{
    const size_t offset = collapseWordOffset(gmu_);
    uint64_t deadline = 0;
    clock_interval_to_deadline(100, 1000000, &deadline);
    for (;;) {
        const uint32_t status = OSReadLittleInt32(gmu_.mapped, offset);
        OSSynchronizeIO();
        if (status & collapseDone)
            return;
        uint64_t now = 0;
        clock_get_uptime(&now);
        if (now > deadline) {
            // Source read_poll_timeout takes a final read. Its return is nonfatal here.
            (void)OSReadLittleInt32(gmu_.mapped, offset);
            OSSynchronizeIO();
            return;
        }
        delay_for_interval_with_leeway(26, 74, 1000);
        __asm__ volatile("yield" ::: "memory");
    }
}

int32_t Completion::receiveDisable(ZornGen7Rpmh::NativeNotifierNode *node,
    const ZornGen7Rpmh::NativeVoltageNotification &notification)
{
    if (!(notification.action & regulatorEventDisable))
        return 0;

    auto &completion = static_cast<Node &>(*node).owner;
    IOLockLock(completion.lock_);
    const bool waiting = completion.waiting_for_disable_;
    IOLockUnlock(completion.lock_);
    if (!waiting)
        return 0;

    completion.observeCollapseStatus();
    IOLockLock(completion.lock_);
    completion.waiting_for_disable_ = false;
    completion.completed_ = true;
    (void)thread_wakeup_prim(&completion.completed_, FALSE, THREAD_AWAKENED);
    IOLockUnlock(completion.lock_);
    return 0;
}
}
