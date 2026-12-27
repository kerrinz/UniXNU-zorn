// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdint.h>

extern "C" uint64_t zorn_gen7_present_progress_epoch384(void);
extern "C" void zorn_gen7_present_wait_progress384(uint64_t observed);

// A notification requests another locked readiness check. No GPU state or
// resource authority is carried by this ticket.
namespace ZornPresentWake384 {
class Event {
public:
    using Key = const void *;
    uint64_t snapshot() const { return __atomic_load_n(&epoch_, __ATOMIC_SEQ_CST); }

    template<class Wake>
    void publish(Wake wake)
    {
        __atomic_add_fetch(&epoch_, 1, __ATOMIC_SEQ_CST);
        if (__atomic_load_n(&waiters_, __ATOMIC_SEQ_CST)) wake(&epoch_);
    }

    template<class Arm, class Cancel, class Block>
    void wait(uint64_t observed, Arm arm, Cancel cancel, Block block)
    {
        if (snapshot() != observed || !arm(&epoch_)) return;
        // A publish before waiter registration is caught by the recheck.
        // A later publish sees the registration and wakes the armed event.
        __atomic_add_fetch(&waiters_, 1, __ATOMIC_SEQ_CST);
        if (snapshot() != observed) cancel();
        else block();
        __atomic_sub_fetch(&waiters_, 1, __ATOMIC_SEQ_CST);
    }

private:
    uint64_t epoch_ = 0;
    uint32_t waiters_ = 0;
};
}
