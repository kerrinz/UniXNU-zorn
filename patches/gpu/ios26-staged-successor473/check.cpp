// SPDX-License-Identifier: BSD-2-Clause-Patent
#include <cassert>
#include <cstdint>
#include <cstdio>

constexpr unsigned SWAP_QUEUE = 2, SWAP_LAYERS = 4, ZornScaledStageBytes407 = 16;
static unsigned queueSize = 1;
static unsigned swapQueue() { return queueSize; }

struct Lock {
    bool held = false;
    unsigned wakeups = 0;
};
static void IOLockLock(Lock *lock) { assert(!lock->held); lock->held = true; }
static void IOLockUnlock(Lock *lock) { assert(lock->held); lock->held = false; }
static void IOLockWakeup(Lock *lock, const void *, bool one) {
    assert(lock->held && one);
    ++lock->wakeups;
}

struct ZornStagedLayer420 {};
struct Lease {
    bool released = false;
    void release() { assert(!released); released = true; }
};
static uint64_t mach_absolute_time() { return 1; }
static uint64_t zornDisplayUptimeUs348(uint64_t at) { return at; }

struct IOMobileFramebuffer {
    Lock queue, display{true, 0};
    Lock *fSwapLock = &queue, *fLock = &display;
    unsigned fSwapFirst = 1, fSwapsWaiting = 1;
    uint32_t slots[SWAP_QUEUE]{0, 17};
    bool fZornPresenterStopped = false, fZornSuccessorSlot396 = false;
    bool fZornScaledStage407 = true, fRecBase = false, fRecDone = false, expires = false;
    unsigned fPanelWidth = 1440, fWidth = 1125, fPanelHeight = 3200, fHeight = 2436;
    unsigned copied = 0;
    struct Stats {
        unsigned copies = 0;
        void noteCopy(uint32_t, uint64_t) { ++copies; }
    } fZornScaledStageTrace408;
    void admitLiveSuccessor396();
    void closeLiveSuccessor473();
    bool deferLiveSwap(uint64_t) const { return expires; }

    unsigned zorn26StageScaledLayers420(bool, unsigned, unsigned, const void *, ZornStagedLayer420 *) {
        return copied;
    }

    bool stage(Lease &lease, bool live, bool *deferred)
    {
        unsigned swap = 0;
        const void *surfaces = nullptr;
        Lease *gpuReadLease = &lease;
        #include "defer.inc"
        #include "stage.inc"
        return stagedFrame;
    }

    bool enqueue(uint32_t id)
    {
        IOLockLock(fSwapLock);
        #include "queue-limit.inc"
        const bool capacity = !fZornPresenterStopped && fSwapsWaiting < queueLimit();
        if (capacity) {
            #include "queue-slot.inc"
            slots[slot] = id;
            ++fSwapsWaiting;
        }
        IOLockUnlock(fSwapLock);
        return capacity;
    }

    void retire()
    {
        #include "retire.inc"
        retireQueueHead();
    }
};

#include "admission.inc"

int main()
{
    IOMobileFramebuffer fb;
    Lease lease;
    bool deferred = false;
    assert(!fb.enqueue(18) && !fb.stage(lease, true, &deferred));
    assert(!lease.released && !fb.fZornSuccessorSlot396);
    fb.copied = 12;
    assert(fb.stage(lease, true, &deferred) && lease.released && !deferred);
    assert(fb.fZornScaledStageTrace408.copies == 1 && fb.enqueue(18) && !fb.enqueue(19));
    assert(fb.slots[1] == 17 && fb.slots[0] == 18 && fb.queue.wakeups == 1);
    fb.admitLiveSuccessor396(); // Existing DSI callback is idempotent.
    assert(fb.queue.wakeups == 1);
    fb.closeLiveSuccessor473();
    assert(!fb.enqueue(19) && fb.fSwapFirst == 1 && fb.fSwapsWaiting == 2);
    fb.retire();
    assert(fb.fSwapFirst == 0 && fb.fSwapsWaiting == 1 && fb.slots[0] == 18 && !fb.enqueue(19));

    IOMobileFramebuffer expired;
    Lease late;
    expired.expires = true;
    expired.copied = 12;
    assert(expired.stage(late, true, &deferred) && deferred && late.released);
    assert(!expired.display.held && !expired.fZornSuccessorSlot396 && !expired.enqueue(18));

    IOMobileFramebuffer ordinary;
    Lease copy;
    ordinary.copied = 12;
    assert(ordinary.stage(copy, false, &deferred) && copy.released);
    assert(!ordinary.fZornSuccessorSlot396 && !ordinary.enqueue(18));

    queueSize = 2;
    IOMobileFramebuffer doubleQueue;
    Lease two;
    doubleQueue.copied = 12;
    assert(doubleQueue.stage(two, true, &deferred) && two.released);
    assert(doubleQueue.enqueue(18) && !doubleQueue.fZornSuccessorSlot396 && !doubleQueue.queue.wakeups);
    std::puts("PASS private-stage early admission, one successor, expiry, FIFO and ordinary fallback");
}
