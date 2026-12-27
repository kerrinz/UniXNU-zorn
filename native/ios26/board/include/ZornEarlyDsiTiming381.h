// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once

#include <string.h>
#include "ZornScanoutPhase349.h"

namespace ZornEarlyDsiTiming381 {
namespace Trace = ZornScanoutTrace348;
namespace Phase = ZornScanoutPhase349;

enum Field : unsigned {
    CadenceTE, Status, Retain, StartUs, StopUs, Attempts, Completed, Refused,
    CapReached, ChangedMask, EntryPhase, RestorePhase, FinalConfig,
    PriorWaits, PriorIdle, PriorMaxUs, CompletionOffsets,
    Words = CompletionOffsets + Trace::MaxFlips,
};
constexpr unsigned PrefixBytes = sizeof(",ds381=") - 1;
constexpr unsigned MaxBytes = PrefixBytes + 4 * ((Words * sizeof(uint32_t) + 2) / 3);

inline bool snapshot(uint32_t (&out)[Words], uint32_t cadence,
                     const uint32_t (&trace)[Trace::Words], const uint32_t (&phase)[Phase::Words])
{
    const auto status = trace[Trace::Status];
    const auto completed = trace[Trace::Completed];
    if (!status || status == Trace::Active || completed > Trace::MaxFlips) return false;

    out[CadenceTE] = cadence;
    out[Status] = status;
    out[Retain] = trace[Trace::Retain];
    out[StartUs] = trace[Trace::StartUs];
    out[StopUs] = trace[Trace::StopUs];
    out[Attempts] = trace[Trace::Attempts];
    out[Completed] = completed;
    out[Refused] = trace[Trace::Refused];
    out[CapReached] = trace[Trace::CapReached];
    out[ChangedMask] = phase[Phase::SampledRgbChanged];
    out[EntryPhase] = trace[Trace::EntryPhase];
    out[RestorePhase] = trace[Trace::RestorePhase];
    out[FinalConfig] = trace[Trace::FinalConfig];
    out[PriorWaits] = phase[Phase::PriorDsiWaitAttempts];
    out[PriorIdle] = phase[Phase::PriorDsiWaitIdle];
    out[PriorMaxUs] = phase[Phase::PriorDsiWaitMaxUs];

    uint32_t previous = out[StartUs];
    for (unsigned i = 0; i < completed; ++i) {
        const auto done = trace[Trace::Frames + i * Trace::FrameWords + 2];
        if (done <= previous) return false;
        out[CompletionOffsets + i] = done - out[StartUs];
        previous = done;
    }
    return true;
}

template<class Encode>
unsigned format(char (&output)[MaxBytes + 1], const uint32_t (&row)[Words], Encode encode)
{
    if (row[Completed] > Trace::MaxFlips) return 0;
    const unsigned count = CompletionOffsets + row[Completed];
    uint8_t bytes[Words * sizeof(uint32_t)];
    for (unsigned i = 0; i < count; ++i) {
        for (unsigned j = 0; j < sizeof(uint32_t); ++j)
            bytes[i * sizeof(uint32_t) + j] = uint8_t(row[i] >> (j * 8));
    }
    constexpr char prefix[] = ",ds381=";
    for (unsigned i = 0; i < PrefixBytes; ++i) output[i] = prefix[i];
    const unsigned size = count * sizeof(uint32_t);
    encode(output + PrefixBytes, bytes, size);
    return PrefixBytes + 4 * ((size + 2) / 3);
}

template<class Journal>
unsigned append(char *line, unsigned cap, unsigned size,
                const char *display, unsigned displayBytes, const char *touch, unsigned touchBytes,
                Journal journal)
{
    auto bounded = [&](unsigned dsiBytes) {
        const unsigned total = dsiBytes + touchBytes;
        if (size >= cap || total >= cap - size) return 0u;
        unsigned formatted = journal(cap - total);
        if (!formatted || !total) return formatted;
        if (dsiBytes) memcpy(line + formatted - 2, display, dsiBytes);
        if (touchBytes) memcpy(line + formatted - 2 + dsiBytes, touch, touchBytes);
        formatted += total;
        memcpy(line + formatted - 2, "\r\n", 3);
        return formatted;
    };
    if (displayBytes) {
        if (const auto formatted = bounded(displayBytes)) return formatted;
    }
    if (const auto formatted = bounded(0)) return formatted;
    return touchBytes ? journal(cap) : 0;
}
}
