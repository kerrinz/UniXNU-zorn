/* SPDX-License-Identifier: GPL-2.0-only */
/* MiCode d9e81e6: __qcom_scm_is_call_available + qcom_scm_kgsl_init_regs.
 * The actual service constants are required source semantics, not a selected
 * runtime command/capability. This source has no registered/native caller.
 */
#include "ZornGen7ScmGpuInit.h"

namespace ZornGen7ScmGpuInit {
using namespace ZornGen7ScmRegisters;
static bool unfinished(ReturnKind kind)
{
    return kind == ReturnKind::Interrupted || kind == ReturnKind::WaitQueueSleep ||
        kind == ReturnKind::WaitQueueWake || kind == ReturnKind::Busy;
}
Result InitializeOverSmc(Convention convention, uint32_t gpu_request,
    uint32_t entry_budget_per_call)
{
    Result result{};
    result.stage = Stage::Input;
    result.assessment = Assessment::InputUnavailable;
    result.software_status = Status::Invalid;
    // Unknown input is never replaced by a board feature/default convention.
    if (!gpu_request || (convention != Convention::Arm32 && convention != Convention::Arm64))
        return result;
    constexpr uint32_t owner_sip = 2;
    constexpr uint32_t service_info = 6, is_call_available = 1;
    constexpr uint32_t service_gpu = 0x28, gpu_init_registers = 1;
    constexpr uint32_t one_value_argument = 1;
    const Format format{convention, CallKind::Normal};
    const Descriptor availability{service_info, is_call_available, one_value_argument,
        owner_sip, {((service_gpu << 8) | gpu_init_registers) | (owner_sip << 24), 0, 0, 0}};
    result.stage = Stage::Availability;
    result.software_status = EncodeRegisterCall(&availability, &format, &result.last_frame);
    if (result.software_status != Status::Encoded) {
        result.assessment = Assessment::SoftwareRefused;
        return result;
    }
    result.frame_available = 1;
    result.availability = InvokeWithInterruptedContinuation(&result.last_frame, entry_budget_per_call);
    if (result.availability.software_status_available)
        result.software_status = result.availability.software_status;
    result.availability_returned = result.availability.last_return_available;
    if (result.availability.last_return_available)
        result.last_frame = result.availability.last_returned_frame;
    if (result.availability.progress != Progress::RawReturned || !result.availability.last_return_available) {
        result.assessment = result.availability.progress == Progress::SoftwareRefused ?
            Assessment::SoftwareRefused : Assessment::TransportIncomplete;
        return result;
    }
    if (unfinished(result.availability.last_return.kind)) {
        result.assessment = Assessment::TransportIncomplete;
        return result;
    }
    if (result.availability.last_return.kind != ReturnKind::A0Zero) {
        result.assessment = Assessment::FirmwareNonzero;
        return result;
    }
    // Linux consumes !!res.result[0], which is the actual returned a1.
    if (!result.availability.last_return.raw.x1) {
        result.assessment = Assessment::ServiceUnavailable;
        return result;
    }
    const Descriptor initialize{service_gpu, gpu_init_registers, one_value_argument,
        owner_sip, {gpu_request, 0, 0, 0}};
    result.stage = Stage::Initialize;
    result.frame_available = 0;
    result.software_status = EncodeRegisterCall(&initialize, &format, &result.last_frame);
    if (result.software_status != Status::Encoded) {
        result.assessment = Assessment::SoftwareRefused;
        return result;
    }
    result.frame_available = 1;
    result.initialize = InvokeWithInterruptedContinuation(&result.last_frame, entry_budget_per_call);
    if (result.initialize.software_status_available)
        result.software_status = result.initialize.software_status;
    result.initialize_returned = result.initialize.last_return_available;
    if (result.initialize.last_return_available)
        result.last_frame = result.initialize.last_returned_frame;
    if (result.initialize.progress != Progress::RawReturned || !result.initialize.last_return_available) {
        result.assessment = result.initialize.progress == Progress::SoftwareRefused ?
            Assessment::SoftwareRefused : Assessment::TransportIncomplete;
        return result;
    }
    if (unfinished(result.initialize.last_return.kind))
        result.assessment = Assessment::TransportIncomplete;
    else
        result.assessment = result.initialize.last_return.kind == ReturnKind::A0Zero ?
            Assessment::InitializeReturnedZero : Assessment::FirmwareNonzero;
    return result;
}
}
