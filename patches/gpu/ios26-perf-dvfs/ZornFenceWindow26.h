// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdint.h>

// The presenter retains the queue head until its attempt has completed.
// Keep the wait result only until the next attempt on that same head.
// An event or timeout never substitutes for the normal producer/lease check.
struct ZornFenceWindow26 {
    enum Outcome { NoBlock, Returned, Timeout };
    enum Bin { Immediate, Woken, ShortRetry, ShortCopy, LongRetry, LongCopy,
               OtherTimeout, Extended, Fields };
    bool trained = false, first = true, early = false, extended = false, pending = false;
    uint32_t previousFence = 0;
    uint64_t previousUs = 0;
    unsigned last = NoBlock;

    unsigned interval(uint32_t fence, uint64_t nowUs)
    {
        extended = first && trained && fence > previousFence && nowUs >= previousUs &&
                   nowUs - previousUs < 50000;
        first = false;
        return extended ? 4000 : 2000;
    }

    void waited(unsigned result) { last = result; pending = true; }

    template<class Add>
    void observe(uint32_t fence, uint64_t nowUs, bool retry, bool copied, Add add)
    {
        if (pending) {
            if (extended) add(Extended);
            if (last == Timeout) {
                if (retry) add(extended ? LongRetry : ShortRetry);
                else if (copied) add(extended ? LongCopy : ShortCopy);
                else add(OtherTimeout);
            } else add(last == Returned ? Woken : Immediate);
            if (retry && last == Timeout && !extended) early = true;
        }
        if (!retry) {
            // Only learn from an actual copy after an event. Drop the longer
            // deadline on a timeout that was useful, writer deferral or idle.
            trained = fence && copied && pending && last == Returned && (early || extended);
            previousFence = fence;
            previousUs = nowUs;
            first = true;
            early = false;
        }
        pending = false;
    }
};
