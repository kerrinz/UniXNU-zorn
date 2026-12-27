/* SPDX-License-Identifier: GPL-2.0-only */
#include "ZornGen7SmmuControllerPower.h"

namespace ZornGen7Smmu {
namespace {
using ZornGen7ColdBoot::Disposition;
using ZornGen7ColdBoot::OperationResult;
using ZornGen7ColdBoot::StatusDomain;
constexpr OperationResult unavailable{Disposition::Unavailable, StatusDomain::Unavailable, 0, 0};
constexpr OperationResult voidReturned{Disposition::Complete, StatusDomain::Unavailable, 0, 0};
constexpr OperationResult resumeReturned{Disposition::Complete, StatusDomain::Platform32, 1, 0};
constexpr uint32_t controllerPeakKbps = 1000; // ARM_SMMU_ICC_PEAK_BW_HIGH.
constexpr size_t id0Offset = 0x20; // ARM_SMMU_GR0_ID0, relative to the owned GR0 page.

OperationResult failed(int32_t raw)
{
    return {Disposition::Failed, StatusDomain::Platform32, 1, uint32_t(raw)};
}
}

ControllerPower::Reference::Reference(ControllerPower &controller) : controller_(controller) {}

ControllerPower::ControllerPower(const ControllerPowerFields &fields, ZornGen7CxGdsc::RegulatorCore &cx,
    ZornGen7Rpmh::NativeCoreConsumer &vdd)
    : fields_(fields), cx_(cx), vdd_(vdd), clocks_(fields.clocks)
{}

bool ControllerPower::underStartupGate() const
{
    return cx_.underStartupGate();
}

bool ControllerPower::context(const Reference &reference) const
{
    auto *lock = fields_.power_lock;
    return &reference.controller_ == this && underStartupGate() && fields_.power_count &&
        lock && lock != cx_.core_.dependent_lock && lock != cx_.parent_core_lock_ &&
        lock != cx_.parent_aggregate_lock_;
}

bool ControllerPower::pathMatches(ZornGen7Icc::NativePath *path) const
{
    auto *owner = fields_.icc_owner;
    return path ? owner && &owner->path_ == path : !owner;
}

OperationResult ControllerPower::voteActual(ZornGen7Icc::NativePath *path, uint32_t peak_kbps)
{
    if (!path)
        return voidReturned;
    const auto vote = fields_.icc_owner->setActualBandwidth(0, peak_kbps);
    if (!vote.source_return_available)
        return unavailable;
    if (vote.source_return)
        return failed(vote.source_return);
    return vote.assessment == ZornGen7Icc::IccApplyAssessment::SourceReturned ? voidReturned : unavailable;
}

OperationResult ControllerPower::resumeActual(Reference &reference)
{
    resume_phase_=1;
    if (!context(reference))
        return unavailable;
    resume_phase_=2;
    IOLockLock(fields_.power_lock);
    const auto result = resumeLocked(reference);
    IOLockUnlock(fields_.power_lock);
    return result;
}

OperationResult ControllerPower::resumeLocked(Reference &reference)
{
    if (reference.attempted_ || suspended_or_retained_)
        return unavailable;
    reference.attempted_ = true;resume_phase_=3;
    const int32_t count = *fields_.power_count;
    if (count < 0 || count == INT32_MAX)
        return unavailable;
    if (count > 0) {
        *fields_.power_count = count + 1;
        reference.held_ = true;
        resume_phase_=8;return resumeReturned;
    }

    if (transition_live_ || !cx_.primary_held_ || !fields_.registered_regulators ||
        *fields_.registered_regulators != 1 || !fields_.has_resume_callback ||
        *fields_.has_resume_callback || !fields_.icc_path)
        return unavailable;
    auto *path = *fields_.icc_path;
    if (!pathMatches(path))
        return unavailable;
    resume_phase_=4;
    active_path_ = path;
    suspended_or_retained_ = true; // Clear only after the complete forward transition.

    auto result = voteActual(active_path_, controllerPeakKbps);resume_phase_=5;
    if (result.disposition != Disposition::Complete)
        return result;
    result = cx_.changeSharedReference(vdd_, true, supply_held_);resume_phase_=6;
    if (result.disposition != Disposition::Complete)
        return result;

    const auto clocks = clocks_.prepareEnableActual();resume_clocks_=clocks;resume_phase_=7;
    if (!clocks.source_return_available)
        return unavailable;
    if (clocks.source_return)
        return failed(clocks.source_return);
    if (clocks.assessment != ZornGen7Clock::CcfBulkAssessment::SourceReturned)
        return unavailable;

    *fields_.power_count = 1;
    transition_live_ = true;
    suspended_or_retained_ = false;
    reference.held_ = true;
    resume_phase_=8;return resumeReturned;
}

OperationResult ControllerPower::suspendActual(Reference &reference)
{
    if (!context(reference))
        return unavailable;
    IOLockLock(fields_.power_lock);
    const auto result = suspendLocked(reference);
    IOLockUnlock(fields_.power_lock);
    return result;
}

OperationResult ControllerPower::suspendLocked(Reference &reference)
{
    if (!reference.held_ || suspended_or_retained_)
        return unavailable;
    const int32_t count = *fields_.power_count;
    if (count <= 0)
        return unavailable;
    if (count > 1) {
        *fields_.power_count = count - 1;
        reference.held_ = false;
        return voidReturned;
    }

    if (!transition_live_ || !supply_held_ || !cx_.primary_held_ ||
        !fields_.has_suspend_callback || *fields_.has_suspend_callback ||
        *fields_.icc_path != active_path_ || !pathMatches(active_path_))
        return unavailable;
    ArmSmmu4KIo io{};
    if(fields_.guarded_global_io) {
        const auto &actual=*fields_.guarded_global_io;
        if(!actual.cookie || !actual.read32 || !actual.barrier ||
           actual.register_bytes<id0Offset+sizeof(uint32_t))return unavailable;
        io=actual;
    } else {
        if(!fields_.global_page || fields_.global_page->bytes<id0Offset+sizeof(uint32_t))return unavailable;
        const auto bind=ArmSmmu4KBindMmio(fields_.global_page,&io);
        if(bind!=ArmSmmu4KSuccess)return failed(int32_t(bind));
    }
    suspended_or_retained_ = true;
    uint32_t id0;
    if (const int raw = io.read32(io.cookie, id0Offset, &id0))
        return failed(raw);
    if (const int raw = io.barrier(io.cookie))
        return failed(raw);

    const auto clocks = clocks_.disableUnprepareActual();
    if (clocks.assessment != ZornGen7Clock::CcfBulkReleaseAssessment::SourceVoidReturned) {
        const auto &vdd = clocks.unprepare.vdd;
        if (vdd.assessment == ZornGen7Rpmh::VddUnprepareAssessment::LowerErrorRetained &&
            vdd.last_class.forward_return_available && vdd.last_class.forward_return)
            return failed(vdd.last_class.forward_return);
        return unavailable;
    }

    auto result = cx_.changeSharedReference(vdd_, false, supply_held_);
    if (result.disposition != Disposition::Complete)
        return result;
    result = voteActual(active_path_, 0);
    if (result.disposition != Disposition::Complete)
        return result;

    if(!clocks_.beginNextAfterNormalRelease())
        return unavailable;
    *fields_.power_count = 0;
    transition_live_ = false;
    suspended_or_retained_ = false; // Verified normal completion, never error recovery.
    reference.held_ = false;
    return voidReturned;
}
}
