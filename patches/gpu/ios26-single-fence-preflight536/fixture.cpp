#include <cassert>
#include "ZornWaitFenceScope299.h"

struct Ring {
    bool held = false, runtimeReady = true, lockedSerial = false, poison = false;
    unsigned phase = 6, stopped = 0, issued = 5, done = 4, acquisitions = 0;
    int gate = 0, waitGate = 0, irqCandidates = 0;
    bool issuerHeld() { return held; }
    bool appSerialHeld() { return lockedSerial; }
    void lockIssuer() { assert(!held); held = true; ++acquisitions; }
    void unlockIssuer() { assert(held); held = false; }
    Ring &native = *this, &memory = *this, &irq = *this, &gmu = *this, &domain = *this;
    bool poisoned() { assert(held); return poison; }
    unsigned lastSubmitted() { assert(held); return issued; }
    unsigned completedFence() { assert(held); return done; }
    bool halted() { return false; }
    bool faulted() { return false; }
    Ring& bo(int) { assert(held); return *this; }
    uint32_t data[0xc8100 / 4 + 2]{};
    void *mapping() { return data; }
};
constexpr int FHG_GPU_POOL_SLOT = 1, THREAD_UNINT = 1;
bool IORecursiveLockHaveLock(int*) { return false; }
void clock_get_uptime(uint64_t *t) { static uint64_t tick; *t = ++tick; }
void absolutetime_to_nanoseconds(uint64_t t, uint64_t *n) { *n = t; }
void clock_interval_to_deadline(uint64_t ns, int, uint64_t *d) { *d = ns; }
void IOLockLock(int) {}
void IOLockUnlock(int) {}
unsigned sleeps;
int IOLockSleepDeadline(int,int*,uint64_t,int) { ++sleeps; return 0; }

// PRODUCTION_WAIT

int main() {
    Ring ring;
    using Mode = ApplicationFenceSelection;
    auto wait = [&](Mode mode, uint64_t target, uint64_t ns = 3) {
        return awaitApplicationRingFence(ring, mode, target, ns, [&] {assert(ring.held); return true;}, [&] { return ring.faulted(); });
    };
    assert(wait(Mode::Requested, 0) == 3 && wait(Mode::Requested, 1ULL << 32) == 3);
    assert(wait(Mode::Latest, 0, 0) == 0 && !ring.acquisitions);
    ring.lockedSerial = true;
    assert(wait(Mode::Latest, 0) == 3 && !ring.acquisitions);
    ring.lockedSerial = false;
    assert(wait(Mode::Requested, 6) == 3 && ring.acquisitions == 1);
    assert(wait(Mode::Requested, 4) == 0 && ring.acquisitions == 2 && !sleeps);
    ring.data[0xc8100 / 4 + 1] = ring.issued;
    assert(wait(Mode::Latest, 0) == 0 && ring.acquisitions == 3 && !sleeps);
    ring.data[0xc8100 / 4 + 1] = 0;
    assert(wait(Mode::Latest, 0) == 0 && ring.acquisitions == 4 && sleeps);
    ring.poison = true;
    assert(wait(Mode::Latest, 0) == 3 && ring.acquisitions == 5 && !ring.held);
}
