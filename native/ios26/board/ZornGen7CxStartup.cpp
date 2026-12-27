/* SPDX-License-Identifier: GPL-2.0-only */
#include "ZornGen7CxStartup.h"

namespace ZornGen7CxGdsc {
namespace {
using ZornGen7ColdBoot::Disposition;
using ZornGen7ColdBoot::OperationResult;
using ZornGen7ColdBoot::StatusDomain;
using ZornGen7Smmu::BoundStartupDomain;
using ZornGen7Smmu::FlushAdmission;
using ZornGen7Smmu::FlushAssessment;

constexpr OperationResult unavailable{Disposition::Unavailable, StatusDomain::Unavailable, 0, 0};
constexpr OperationResult voidReturned{Disposition::Complete, StatusDomain::Unavailable, 0, 0};
}

Startup::Startup(Completion &completion, const ZornGen7Smmu::ActualStartupTlbDomains &domains)
    : completion_(completion), domains_(domains)
{}

bool Startup::usesGpuBankViews(const ArmSmmu4KMmio &user, const ArmSmmu4KMmio *lpac) const
{
    if (!completed_ || domains_.user.domain.fields_.context_page != &user)
        return false;
    const auto *binding = *domains_.lpac;
    return lpac ? binding && binding->domain.fields_.context_page == lpac : !binding;
}

bool Startup::bound(const BoundStartupDomain &binding) const
{
    const auto &power = binding.domain.controller_.power;
    return &binding.runtime_pm.power_ == &power && &power.cx_ == &completion_.regulator_ &&
        binding.domain.gatherContext();
}

OperationResult Startup::flushActual(const BoundStartupDomain &binding)
{
    switch (binding.domain.prepareActualFlush()) {
    case FlushAdmission::InputUnavailable:
        return unavailable;
    case FlushAdmission::SkipWithoutRuntimeGet:
        return voidReturned;
    case FlushAdmission::NeedsRuntimeGet:
        break;
    }

    auto &pm = binding.runtime_pm;
    const auto acquired = pm.resumeAndGetActual();
    if (acquired.operation.disposition != Disposition::Complete)
        return acquired.operation;
    if (!acquired.active_controller)
        return unavailable;

    const auto &power = *acquired.active_controller;
    const auto flushed = binding.domain.forceFlushWithControllerReference(power);
    if (flushed.assessment != FlushAssessment::Synchronized &&
        flushed.assessment != FlushAssessment::SkippedAfterRuntimeGet) {
        if (!flushed.raw_status_available)
            return unavailable;
        return {Disposition::Failed, StatusDomain::Platform32, 1, uint32_t(flushed.raw_status)};
    }

    const auto busy = pm.markLastBusyActual(power);
    if (busy.disposition != Disposition::Complete)
        return busy;
    return pm.putAutosuspendActual(power);
}

OperationResult Startup::runActual(IORecursiveLock *startup_gate, const ZornGen7RegisterConfig::Region &gmu)
{
    auto &regulator = completion_.regulator_;
    const auto &completion_gmu = completion_.gmu_;
    if (startup_gate != regulator.startup_gate_ || !regulator.underStartupGate() || attempted_ ||
        completion_gmu.mapped != gmu.mapped || completion_gmu.bytes != gmu.bytes ||
        completion_gmu.source_word_origin != gmu.source_word_origin)
        return unavailable;
    attempted_ = true;

    if (!domains_.lpac || !domains_.gmu)
        return unavailable;
    const auto *lpac = *domains_.lpac;
    const auto *gmu_domain = *domains_.gmu;
    if (!bound(domains_.user) || (lpac && !bound(*lpac)) || (gmu_domain && !bound(*gmu_domain)))
        return unavailable;

    const auto prefix = completion_.enableOrBorrowForStartup();
    if (prefix.wait.assessment != WaitAssessment::Completed) {
        if (!prefix.wait.native_return_available)
            return unavailable;
        return {Disposition::Unavailable, StatusDomain::Darwin32, 1, uint32_t(prefix.wait.native_return)};
    }
    if (prefix.regulator.disposition != Disposition::Complete)
        return prefix.regulator;

    if (!domains_.user.domain.setSkipActual(false) || (lpac && !lpac->domain.setSkipActual(false)))
        return unavailable;
    auto result = flushActual(domains_.user);
    if (result.disposition != Disposition::Complete)
        return result;
    if (lpac) {
        result = flushActual(*lpac);
        if (result.disposition != Disposition::Complete)
            return result;
    }
    if (gmu_domain) {
        if (!gmu_domain->domain.setSkipActual(false))
            return unavailable;
        result = flushActual(*gmu_domain);
        if (result.disposition != Disposition::Complete)
            return result;
    }

    completion_.clearWaitAfterHint();
    completed_ = true;
    return prefix.regulator;
}
}
