// SPDX-License-Identifier: BSD-2-Clause-Patent
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <mutex>
#include "ZornGopLiveSession348.h"

namespace Live348 = ZornGopLiveSession348;
namespace Trace348 = Live348::T;
namespace Phase349 = ZornScanoutPhase349;
constexpr unsigned SWAP_QUEUE = 2;
constexpr int THREAD_UNINT = 0;
static uint64_t now;
static uint32_t zornGopTransferUncertain339;
static unsigned sleeps;

struct Lock {
    std::mutex gate;
    bool held = false;
    unsigned wakeups = 0;
};

static void IOLockLock(Lock *lock)
{
    lock->gate.lock();
    assert(!lock->held);
    lock->held = true;
}

static void IOLockUnlock(Lock *lock)
{
    assert(lock->held);
    lock->held = false;
    lock->gate.unlock();
}

static void IOLockWakeup(Lock *lock, const void *, bool)
{
    assert(lock->held);
    ++lock->wakeups;
}

static void IOLockSleepDeadline(Lock *lock, const void *, uint64_t deadline, int)
{
    assert(lock->held && now < deadline);
    ++sleeps;
    now = deadline;
}

static uint64_t mach_absolute_time() { return now; }

struct IOMobileFramebuffer {
    Lock writer, queue;
    Lock *fLock = &writer, *fSwapLock = &queue;
    Live348::Session *fZornLiveScanout348 = nullptr;
    unsigned fSwapFirst = 0, fSwapsWaiting = SWAP_QUEUE;
    uint8_t *fBase = nullptr;
    unsigned transfers = 0;
    unsigned restores = 0;

    bool deferLiveSwap(uint64_t now);
    void lockForPresent350() { IOLockLock(fLock); }
    bool show(bool gpu, bool &deferred, bool pixels, uint64_t drawn, uint64_t signatureDone,
              uint64_t transferDone, bool transferSuccess, bool uncertain = false);
    bool withdraw();
};

#include "gate.inc"

bool IOMobileFramebuffer::show(bool gpu, bool &retry, bool pixels, uint64_t drawn,
                               uint64_t signatureDone, uint64_t transferDone,
                               bool transferSuccess, bool uncertain)
{
    const int gpuToken = 1;
    const auto *gpuReadLease = gpu ? &gpuToken : nullptr;
    if (gpuReadLease) IOLockLock(fLock);
    bool *deferred = &retry;
#include "prepare.inc"
    bool wrotePixels = pixels;
    if (live && wrotePixels) {
#include "after-draw.inc"
        now = signatureDone;
#include "after-signature.inc"
        ++transfers;
        ++live->out[Trace348::Attempts];
        wrotePixels = transferSuccess;
        if (uncertain) live->buffers.markUncertain();
        now = transferDone;
#include "finish.inc"
    IOLockUnlock(fLock);
    return true;
}

bool IOMobileFramebuffer::withdraw()
{
    auto *fb = this;
    bool retained;
    IOLockLock(fLock);
    auto &s = *fZornLiveScanout348;
    const auto finish = [&] {
#include "observer.inc"
    };
    retained = finish();
    IOLockUnlock(fLock);
    return retained;
}

static void restore(Live348::Session &s, uint8_t *)
{
    ++static_cast<IOMobileFramebuffer *>(s.context)->restores;
    s.out[Trace348::Status] = Trace348::Restored;
}

struct Scenario {
    IOMobileFramebuffer fb{};
    uint32_t trace[Trace348::Words]{};
    uint32_t phase[Phase349::Words]{};
    Live348::Session live{trace, phase, &fb, nullptr, nullptr, restore};
    bool retry = false;

    Scenario()
    {
        now = zornGopTransferUncertain339 = sleeps = 0;
        fb.fZornLiveScanout348 = &live;
        live.deadline = 100;
        trace[Trace348::StopUs] = 500000;
    }

    void unchangedHead() const
    {
        assert(fb.fSwapFirst == 0 && fb.fSwapsWaiting == SWAP_QUEUE && !fb.writer.held && !fb.queue.held);
    }

    void retryOnGop()
    {
        assert(retry && fb.writer.wakeups && !fb.withdraw());
        assert(!fb.fZornLiveScanout348 && fb.restores == 1 && trace[Trace348::StopUs] == 500000);
        unchangedHead();
        retry = false;
        assert(fb.show(true, retry, true, now, now, now, false));
        assert(!retry && fb.fSwapFirst == 1 && fb.fSwapsWaiting == 1 && fb.queue.wakeups == 1);
    }
};

int main()
{
    // Both writer paths must keep the same head, including after GPU cache acquisition.
    for (bool gpu : {false, true}) {
        Scenario x;
        now = 100;
        assert(x.fb.show(gpu, x.retry, true, 100, 100, 100, false));
        assert(x.fb.transfers == 0 && x.retry);
        x.retryOnGop();
    }
    {
        Scenario x;
        assert(x.fb.show(true, x.retry, true, 100, 100, 100, false));
        assert(x.fb.transfers == 0);
        x.retryOnGop();
    }
    {
        Scenario x;
        assert(x.fb.show(false, x.retry, true, 90, 100, 101, false));
        assert(x.fb.transfers == 0);
        x.retryOnGop();
    }
    {
        Scenario x;
        assert(x.fb.show(true, x.retry, true, 90, 91, 101, false));
        assert(x.fb.transfers == 1 && x.trace[Trace348::Attempts] == 1);
        x.retryOnGop();
    }
    {
        Scenario x;
        x.trace[Trace348::Attempts] = Trace348::MaxFlips - 1;
        assert(x.fb.show(true, x.retry, true, 1, 2, 3, true));
        assert(!x.retry && x.fb.fSwapFirst == 1 && x.fb.fSwapsWaiting == 1);
        assert(x.fb.writer.wakeups == 1 && !x.fb.withdraw());
        assert(!sleeps && x.trace[Trace348::CapReached] && x.trace[Trace348::StopUs] == 500000);
    }
    {
        Scenario x;
        x.trace[Trace348::Attempts] = Trace348::MaxFlips - 1;
        assert(x.fb.show(true, x.retry, true, 1, 2, 3, false));
        assert(x.fb.transfers == 1 && x.trace[Trace348::Attempts] == Trace348::MaxFlips);
        x.retryOnGop();
        assert(!sleeps && x.trace[Trace348::CapReached]);
    }
    {
        Scenario x;
        assert(!x.fb.show(true, x.retry, true, 1, 2, 3, false, true));
        assert(!x.retry && x.fb.withdraw() && !x.fb.restores && zornGopTransferUncertain339);
        x.unchangedHead();
    }
    std::puts("PASS deadline/cap deferrals, one dequeue, and uncertain ownership retention");
}
