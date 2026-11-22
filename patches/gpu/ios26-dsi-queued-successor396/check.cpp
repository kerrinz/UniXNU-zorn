#include "wire-fixture.inc"

constexpr unsigned SWAP_QUEUE = 2;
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

struct IOMobileFramebuffer {
    Lock queue;
    Lock *fSwapLock = &queue;
    unsigned fSwapFirst = 1, fSwapsWaiting = 1;
    uint32_t slots[SWAP_QUEUE]{0, 17};
    bool fZornPresenterStopped = false, fZornDsiPending396 = false;
    void admitDsiSuccessor396();
    bool enqueue(uint32_t id)
    {
        IOLockLock(fSwapLock);
        #include "queue-limit.inc"
        const bool capacity = !fZornPresenterStopped && fSwapsWaiting < queueLimit();
        if (capacity) {
            #include "queue-slot.inc"
            slots[slot] = id;
            fSwapsWaiting++;
        }
        IOLockUnlock(fSwapLock);
        return capacity;
    }
    void retire()
    {
        #include "retire.inc"
        retireQueueHead();
    }
    void stopPresentation()
    {
        #include "terminal-close.inc"
        fZornPresenterStopped = true;
    }
};
#include "admit.inc"

struct Flight {
    IOMobileFramebuffer fb;
    Wire &wire;
    const uint32_t (&report)[T::Words];
    unsigned notified = 0;
    static void notice(void *cookie)
    {
        auto &self = *static_cast<Flight *>(cookie);
        assert(++self.notified == 1);
        assert(self.report[T::Evidence] == T::PendingFlush);
        assert(self.report[T::Retain] && self.report[T::Sequence] && self.report[T::DsiUs] == 0);
        assert(self.wire.pulses == 1 && self.wire.flush == C::VigFlush && self.wire.tick == 0);
        assert(self.fb.fSwapFirst == 1 && self.fb.fSwapsWaiting == 1 && self.fb.slots[1] == 17);
        self.fb.admitDsiSuccessor396();
        // Emergency notifications cannot grow the queue or wake a second time.
        self.fb.admitDsiSuccessor396();
        assert(self.fb.queue.wakeups == unsigned(queueSize < SWAP_QUEUE));
        assert(self.fb.enqueue(18) && !self.fb.enqueue(19));
        assert(self.fb.slots[1] == 17 && self.fb.slots[0] == 18);
    }
};

static void checkFlight(Mode busMode, Case test, T::Result expected, unsigned notices)
{
    Wire wire{Port{busMode}, test};
    wire.period = uint32_t(T::Mode::LiveOneTe);
    Ownership buffers;
    uint32_t report[T::Words]{};
    Flight flight{{}, wire, report};
    if (queueSize == 1) assert(!flight.fb.enqueue(18));
    const auto now = wire.nowUs();
    const bool shown = ZornScanoutLive348::present(wire, buffers, 1, 17, ZORN_SCANOUT_BACK,
        now - 200, now - 100, report, now + 30000, nullptr, nullptr, T::Mode::LiveOneTe,
        Flight::notice, &flight);
    assert(flight.notified == notices && report[T::Status] == expected);
    if (shown) {
        assert(expected == T::TransferObserved && notices == 1 && buffers.shown().swap == 17);
        assert(flight.fb.fSwapFirst == 1 && flight.fb.fSwapsWaiting == 2);
        flight.fb.retire();
        assert(flight.fb.fSwapFirst == 0 && flight.fb.fSwapsWaiting == 1 && !flight.fb.fZornDsiPending396);
        assert(flight.fb.slots[0] == 18 && flight.fb.enqueue(19) == (queueSize == SWAP_QUEUE));
    } else if (report[T::Retain]) {
        assert(buffers.uncertain() && !buffers.writableAddress());
        flight.fb.stopPresentation();
        assert(!flight.fb.fZornDsiPending396 && !flight.fb.enqueue(19));
        assert(flight.fb.fSwapFirst == 1 && flight.fb.fSwapsWaiting == 1 + notices);
    } else {
        assert(!buffers.uncertain() && !flight.fb.fZornDsiPending396 && !notices);
        assert(flight.fb.fSwapFirst == 1 && flight.fb.fSwapsWaiting == 1 && !flight.fb.enqueue(18));
    }
}

int main()
{
    retainedWireChecks();
    checkFlight(Healthy, Case::Idle, T::TransferObserved, 1);
    checkFlight(Healthy, Case::BusyStays, T::PriorDsiNotIdle, 0);
    checkFlight(Healthy, Case::AfterSourceFailure, T::ProgramUncertain, 0);
    checkFlight(FlushDidNotPend, Case::Idle, T::ProgramUncertain, 0);
    checkFlight(Hung, Case::Idle, T::Timeout, 1);
    queueSize = 2;
    checkFlight(Healthy, Case::Idle, T::TransferObserved, 1);
}
