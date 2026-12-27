// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once

#include <stdint.h>

namespace ZornScaledStageTrace408 {
constexpr uint32_t Capacity = 12u * 1024 * 1024;

// Completed frames only. All timestamps are in the display uptime domain.
struct TransferTiming {
    uint32_t count = 0;
    uint64_t queueToDrawUs = 0, readyToProgramUs = 0, programToDoneUs = 0;
    uint64_t maxQueueToDrawUs = 0, maxReadyToProgramUs = 0, maxProgramToDoneUs = 0;

    void note(uint64_t queued, uint64_t draw, uint64_t ready, uint64_t programmed, uint64_t done)
    {
        if (!queued || queued > draw || draw > ready || ready > programmed || programmed >= done)
            return;
        const auto queueWait = draw - queued;
        const auto armWait = programmed - ready;
        const auto scanoutWait = done - programmed;
        ++count;
        queueToDrawUs += queueWait;
        readyToProgramUs += armWait;
        programToDoneUs += scanoutWait;
        if (queueWait > maxQueueToDrawUs) maxQueueToDrawUs = queueWait;
        if (armWait > maxReadyToProgramUs) maxReadyToProgramUs = armWait;
        if (scanoutWait > maxProgramToDoneUs) maxProgramToDoneUs = scanoutWait;
    }
};

enum GapPart : unsigned { QueueSleep, GpuProgressSleep, WriterProgressSleep, ClearKept, GapParts };

struct GapPending {
    uint64_t previousDoneUs = 0;
    uint64_t partUs[GapParts]{};

    void measure(GapPart part, uint64_t beganUs, uint64_t endedUs)
    {
        if (beganUs >= previousDoneUs && endedUs >= beganUs)
            partUs[part] += endedUs - beganUs;
    }
};

// Measures disjoint work on the presenter thread between confirmed transfers.
// Excludes time before the first and after the last completed transfer.
struct GapTiming {
    uint32_t count = 0, totalUs = 0, maxUs = 0;
    uint32_t partUs[GapParts]{};
    bool invalid = false;

    void note(GapPending &pending, bool first, uint64_t drawUs, uint64_t doneUs)
    {
        if (!first && !invalid) {
            uint64_t sum = 0;
            for (auto part : pending.partUs) sum += part;
            if (!pending.previousDoneUs || drawUs < pending.previousDoneUs ||
                drawUs >= doneUs || doneUs >= 300000000 ||
                sum > drawUs - pending.previousDoneUs) {
                invalid = true;
            } else {
                const auto gap = uint32_t(drawUs - pending.previousDoneUs);
                ++count;
                totalUs += gap;
                if (gap > maxUs) maxUs = gap;
                for (unsigned i = 0; i < GapParts; ++i)
                    partUs[i] += uint32_t(pending.partUs[i]);
            }
        }
        pending = {doneUs, {}};
    }
};

// One writer owns the live counters. They become immutable before CDC
// acquires the sustained-session publication flag.
struct Summary {
    uint32_t startUs = 0, requested = 0, capacity = 0;
    uint32_t copied = 0, stagedCompleted = 0;
    uint64_t bytes = 0;
    uint64_t copyUs = 0, maxCopyUs = 0, stagedDrawUs = 0, directDrawUs = 0;
    TransferTiming transferTiming;
    GapTiming gapTiming;

    void noteCopy(uint32_t size, uint64_t elapsed)
    {
        ++copied;
        bytes += size;
        copyUs += elapsed;
        if (elapsed > maxCopyUs) maxCopyUs = elapsed;
    }

    void noteCompletion(bool staged, uint64_t drawUs)
    {
        if (staged) {
            ++stagedCompleted;
            stagedDrawUs += drawUs;
        } else {
            directDrawUs += drawUs;
        }
    }
};
}
