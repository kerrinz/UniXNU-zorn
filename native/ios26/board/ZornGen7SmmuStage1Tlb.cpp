/* SPDX-License-Identifier: GPL-2.0-only */
#include "ZornGen7SmmuStage1Tlb.h"
#include <IOKit/IOLib.h>

namespace ZornGen7Smmu {
namespace {
constexpr size_t invalidateAsid = 0x610;
constexpr size_t tlbSync = 0x7f0;
constexpr size_t tlbStatus = 0x7f4;
constexpr uint32_t active = 1;
constexpr uint32_t loopTimeout = 500000;
constexpr uint32_t delayStepLimit = 1000;
constexpr uint64_t timeoutBit = 1;
constexpr int32_t sourceInvalid = -22;

FlushResult ioFailed(int32_t raw)
{
    return {FlushAssessment::IoFailed, true, raw, false};
}
}

Stage1TlbDomain::Stage1TlbDomain(const ControllerTlbState &controller, const Stage1TlbFields &fields)
    : controller_(controller), fields_(fields)
{}

bool Stage1TlbDomain::gatherContext() const
{
    return controller_.power.underStartupGate() && fields_.source == Stage1FlushSource::Qsmmuv500Adreno &&
        fields_.gather_lock && fields_.skip && fields_.deferred_flush;
}

bool Stage1TlbDomain::setSkipActual(bool skip)
{
    if (!gatherContext())
        return false;
    const auto prior = IOSimpleLockLockDisableInterrupt(fields_.gather_lock);
    *fields_.skip = skip;
    IOSimpleLockUnlockEnableInterrupt(fields_.gather_lock, prior);
    return true;
}

FlushAdmission Stage1TlbDomain::prepareActualFlush()
{
    if (!gatherContext())
        return FlushAdmission::InputUnavailable;
    const auto prior = IOSimpleLockLockDisableInterrupt(fields_.gather_lock);
    const bool skip = *fields_.skip;
    if (skip)
        *fields_.deferred_flush = false;
    IOSimpleLockUnlockEnableInterrupt(fields_.gather_lock, prior);
    return skip ? FlushAdmission::SkipWithoutRuntimeGet : FlushAdmission::NeedsRuntimeGet;
}

FlushResult Stage1TlbDomain::forceFlushWithControllerReference(const ControllerPower::Reference &reference)
{
    auto &power = controller_.power;
    if (!gatherContext() || !power.context(reference) || !reference.held_ || power.suspended_or_retained_)
        return {};

    const auto prior = IOSimpleLockLockDisableInterrupt(fields_.gather_lock);
    const auto result = flushLocked();
    IOSimpleLockUnlockEnableInterrupt(fields_.gather_lock, prior);
    return result;
}

FlushResult Stage1TlbDomain::flushLocked()
{
    if (*fields_.skip)
        return {FlushAssessment::SkippedAfterRuntimeGet, false, 0, false};
    if (!fields_.retirements)
        return {};
    if (*fields_.retirements)
        return {FlushAssessment::NeedsActualRetirement, false, 0, false};

    if (!fields_.asid ||
        !fields_.sync_lock || fields_.sync_lock == fields_.gather_lock)
        return {};

    if (controller_.source_debug != TlbSyncDebug::Disabled &&
        (controller_.source_debug != TlbSyncDebug::Enabled || !controller_.sync_timed_out))
        return {};

    ArmSmmu4KIo io{};
    if(fields_.guarded_context_io) {
        const auto &actual=*fields_.guarded_context_io;
        if(!actual.cookie || !actual.read32 || !actual.write32 || !actual.barrier ||
           actual.register_bytes<tlbStatus+sizeof(uint32_t))return {};
        io=actual;
    } else {
        if(!fields_.context_page || fields_.context_page->bytes<tlbStatus+sizeof(uint32_t))return {};
        const auto bound=ArmSmmu4KBindMmio(fields_.context_page,&io);
        if(bound!=ArmSmmu4KSuccess)return ioFailed(int32_t(bound));
    }

    if (const int raw = io.barrier(io.cookie))
        return ioFailed(raw);
    if (const int raw = io.write32(io.cookie, invalidateAsid, *fields_.asid))
        return ioFailed(raw);

    const auto prior = IOSimpleLockLockDisableInterrupt(fields_.sync_lock);
    const auto result = synchronizeLocked(io);
    IOSimpleLockUnlockEnableInterrupt(fields_.sync_lock, prior);
    if (result.assessment == FlushAssessment::Synchronized)
        *fields_.deferred_flush = false;
    return result;
}

FlushResult Stage1TlbDomain::synchronizeLocked(const ArmSmmu4KIo &io)
{
    auto *timed_out = controller_.sync_timed_out;
    const bool debug = controller_.source_debug == TlbSyncDebug::Enabled;
    if (debug && (__atomic_load_n(timed_out, __ATOMIC_RELAXED) & timeoutBit))
        return {FlushAssessment::PriorSyncTimeout, true, sourceInvalid, false};

    if (const int raw = io.write32(io.cookie, tlbSync, UINT32_MAX))
        return ioFailed(raw);
    for (uint32_t delay = 1, step = 1; delay < loopTimeout; delay += step) {
        uint32_t status;
        if (const int raw = io.read32(io.cookie, tlbStatus, &status))
            return ioFailed(raw);
        if (!(status & active))
            return {FlushAssessment::Synchronized, true, 0, false};

        __asm__ volatile("yield" ::: "memory");
        IODelay(step);
        if (step < delayStepLimit)
            step *= 2;
    }

    const bool needs_handler = !debug ||
        !(__atomic_fetch_or(timed_out, timeoutBit, __ATOMIC_ACQUIRE) & timeoutBit);
    return {FlushAssessment::SyncTimedOut, true, sourceInvalid, needs_handler};
}
}
