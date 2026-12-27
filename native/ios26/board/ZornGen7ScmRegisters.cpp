/* SPDX-License-Identifier: GPL-2.0-only */
/* Adapted from MiCode d9e81e6 qcom_scm-smc.c / qcom_scm.h and arm-smccc.h.
 * No qcom_scm_call convention probe, HAB fallback, WAITQ or retry policy is
 * imported. There is no executed provider or response model in this source.
 */
#include "ZornGen7ScmRegisters.h"
#include <stddef.h>

namespace ZornGen7ScmRegisters {
static bool span(const void *p, size_t bytes, size_t alignment)
{
    const uintptr_t at = reinterpret_cast<uintptr_t>(p);
    return at && !(at % alignment) && at <= UINTPTR_MAX - (bytes - 1);
}
static bool overlap(const void *a, size_t an, const void *b, size_t bn)
{
    const uintptr_t x = reinterpret_cast<uintptr_t>(a);
    const uintptr_t y = reinterpret_cast<uintptr_t>(b);
    return x >= y ? x - y < bn : y - x < an;
}
Status EncodeRegisterCall(const Descriptor *descriptor, const Format *format,
    ZornGen7SmcccArgs *out)
{
    if (!span(descriptor, sizeof(*descriptor), alignof(Descriptor)) ||
        !span(format, sizeof(*format), alignof(Format)) ||
        !span(out, sizeof(*out), alignof(ZornGen7SmcccArgs)) ||
        overlap(out, sizeof(*out), descriptor, sizeof(*descriptor)) ||
        overlap(out, sizeof(*out), format, sizeof(*format)))
        return Status::Invalid;
    const Format f = *format;
    if (f.convention != Convention::Arm32 && f.convention != Convention::Arm64)
        return Status::UnsupportedConvention;
    if (f.kind != CallKind::Normal && f.kind != CallKind::Atomic && f.kind != CallKind::NoRetry)
        return Status::UnsupportedCallKind;
    const Descriptor d = *descriptor;
    if ((d.argument_info & 15u) > 4u)
        return Status::ExtendedArgumentsRequired;
    const uint32_t type = f.kind == CallKind::Atomic ? 1u : 0u;
    const uint32_t convention = f.convention == Convention::Arm64 ? 1u : 0u;
    const uint32_t function = ((d.service & 255u) << 8) | (d.command & 255u);
    ZornGen7SmcccArgs frame{};  // Actual source initializes the initial x6/x7 to0.
    frame.x[0] = (type << 31) | (convention << 30) | ((d.owner & 63u) << 24) | function;
    frame.x[1] = d.argument_info;
    for (size_t i = 0; i < 4; ++i)
        frame.x[i + 2] = d.arguments[i];
    *out = frame;
    return Status::Encoded;
}

static ReturnKind classify(uint64_t a0)
{
    if (!a0) return ReturnKind::A0Zero;
    if (a0 == 1) return ReturnKind::Interrupted;
    if (a0 == 2) return ReturnKind::WaitQueueSleep;
    if (a0 == 3) return ReturnKind::WaitQueueWake;
    // Raw unsigned-long comparison to source QCOM_SCM_V2_EBUSY (-12).
    if (a0 == UINT64_MAX - 11) return ReturnKind::Busy;
    return (a0 & (UINT64_C(1) << 63)) ? ReturnKind::OtherNegative : ReturnKind::OtherNonzero;
}

Status InvokeOnce(const ZornGen7SmcccArgs *arguments, Outcome *out)
{
    if (!span(arguments, sizeof(*arguments), alignof(ZornGen7SmcccArgs)) ||
        !span(out, sizeof(*out), alignof(Outcome)) ||
        overlap(arguments, sizeof(*arguments), out, sizeof(*out)))
        return Status::Invalid;
    ZornGen7SmcccResult raw;
    ZornGen7SmcccRawCall(arguments, &raw);
    const Outcome returned{raw, classify(raw.x0), 1};
    *out = returned;
    return Status::Returned;
}

Status EncodeInterruptedContinuation(const ZornGen7SmcccArgs *original,
    const ZornGen7SmcccResult *returned, ZornGen7SmcccArgs *out)
{
    if (!span(original, sizeof(*original), alignof(ZornGen7SmcccArgs)) ||
        !span(returned, sizeof(*returned), alignof(ZornGen7SmcccResult)) ||
        !span(out, sizeof(*out), alignof(ZornGen7SmcccArgs)) ||
        overlap(out, sizeof(*out), original, sizeof(*original)) ||
        overlap(out, sizeof(*out), returned, sizeof(*returned)))
        return Status::Invalid;
    if (returned->x0 != 1)
        return Status::NotInterrupted;
    ZornGen7SmcccArgs next = *original;
    next.x[0] = returned->x0;
    next.x[6] = returned->x6;
    *out = next;
    return Status::Encoded;
}

CallResult InvokeWithInterruptedContinuation(const ZornGen7SmcccArgs *original,
    uint32_t entry_budget)
{
    CallResult result{};
    result.progress = Progress::NoEntryAllowed;
    if (!span(original, sizeof(*original), alignof(ZornGen7SmcccArgs))) {
        result.progress = Progress::SoftwareRefused;
        result.software_status = Status::Invalid;
        result.software_status_available = 1;
        return result;
    }
    if (!entry_budget)
        return result;
    ZornGen7SmcccArgs frame = *original;
    for (uint32_t entry = 0; entry < entry_budget; ++entry) {
        Outcome returned;
        result.software_status = InvokeOnce(&frame, &returned);
        result.software_status_available = 1;
        if (result.software_status != Status::Returned) {
            result.progress = Progress::SoftwareRefused;
            return result;
        }
        ++result.returned_entries;
        result.last_returned_frame = frame;
        result.last_return = returned;
        result.last_return_available = 1;
        if (returned.kind != ReturnKind::Interrupted) {
            result.progress = Progress::RawReturned;
            return result;
        }
        if (result.returned_entries == entry_budget) {
            result.progress = Progress::EntryLimitReached;
            return result;
        }
        ZornGen7SmcccArgs next;
        result.software_status = EncodeInterruptedContinuation(original, &returned.raw, &next);
        if (result.software_status != Status::Encoded) {
            result.progress = Progress::SoftwareRefused;
            return result;
        }
        frame = next;
    }
    // Every legal loop exit above returns; no native result is synthesized.
    result.progress = Progress::EntryLimitReached;
    return result;
}
static_assert(sizeof(ZornGen7SmcccArgs) == 64 && sizeof(ZornGen7SmcccResult) == 40);
static_assert(offsetof(Outcome, raw) == 0);
}
