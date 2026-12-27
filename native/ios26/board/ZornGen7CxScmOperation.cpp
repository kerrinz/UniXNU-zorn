/* SPDX-License-Identifier: GPL-2.0-only */
#include "ZornGen7CxScmOperation.h"
namespace ZornGen7ColdBoot {
CxScmRegisterOperation::CxScmRegisterOperation(ZornGen7ScmRegisters::Convention convention,
    uint32_t gpu_request, uint32_t entry_budget_per_call)
    : convention_(convention), gpu_request_(gpu_request), entry_budget_(entry_budget_per_call)
{
}

OperationResult CxScmRegisterOperation::run(
    const CxScmSession &session, const IORecursiveLock &startup_gate)
{
    if (attempted_)
        return operation_;
    attempted_ = true;
    const auto held = session.checkHeldCxRegisterSession(startup_gate, convention_, gpu_request_, entry_budget_);
    if (held.disposition != Disposition::Complete) {
        operation_ = held;
        return operation_;
    }
    constexpr uint64_t aif = (uint64_t(1) << 6) | (uint64_t(1) << 7) | (uint64_t(1) << 8);
    if ((__builtin_arm_rsr64("DAIF") & aif) || !IORecursiveLockHaveLock(&startup_gate))
        return operation_;

    result_ = ZornGen7ScmGpuInit::InitializeOverSmc(convention_, gpu_request_, entry_budget_);
    operation_ = {Disposition::Unavailable, StatusDomain::Unavailable, 0, 0};

    // A successful earlier availability query must not be reported as the raw
    // result of a later initialization stage that never returned an entry.
    const ZornGen7ScmRegisters::CallResult *current = nullptr;
    if (result_.stage == ZornGen7ScmGpuInit::Stage::Availability)
        current = &result_.availability;
    else if (result_.stage == ZornGen7ScmGpuInit::Stage::Initialize)
        current = &result_.initialize;
    if (current && current->last_return_available && current->last_return.raw_returned) {
        operation_.domain = StatusDomain::Platform64;
        operation_.raw_status_available = 1;
        operation_.raw_status = current->last_return.raw.x0;
    }
    switch (result_.assessment) {
    case ZornGen7ScmGpuInit::Assessment::FirmwareNonzero:
        if (operation_.raw_status_available && operation_.raw_status)
            operation_.disposition = Disposition::Failed;
        break;
    case ZornGen7ScmGpuInit::Assessment::InitializeReturnedZero:
        // Complete is this operation's source contract within the REAL owned
        // session precondition, never acquisition of that session or GPU ready.
        if (current == &result_.initialize && result_.availability_returned &&
            result_.availability.last_return_available &&
            result_.availability.last_return.raw_returned &&
            result_.availability.last_return.raw.x0 == 0 &&
            result_.availability.last_return.raw.x1 != 0 &&
            current->progress == ZornGen7ScmRegisters::Progress::RawReturned &&
            operation_.raw_status_available && operation_.raw_status == 0)
            operation_.disposition = Disposition::Complete;
        break;
    default:
        // Unavailable includes budget/WAITQ/unsupported/unknown inputs. Its
        // actual raw a0 may be0; the controller branches on disposition.
        break;
    }
    return operation_;
}
}
