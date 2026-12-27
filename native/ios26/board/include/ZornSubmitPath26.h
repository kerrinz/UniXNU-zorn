// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdint.h>
#include "ZornStreamTrace26.h"

// Diagnostic only. A synchronous Submit or SubmitBatch can pass through
// several layers and sleep between them. At most one live thread owns each
// slot. Only that thread accesses the payload. No stack pointers, blocking,
// allocations or retries. A collision loses a sample, never a submission.
struct ZornSubmitPath26 {
    struct Stamp {
        uint64_t entry, request, locked, dispatch;
        uint64_t notify = 0, gateRequest = 0, gateHeld = 0, selecting = 0, restored = 0;
        ZornStreamTrace26 stream{};
    };
    struct Slot { uint64_t tid; Stamp stamp; };
    Slot slots[64];

    Stamp *find(uint64_t tid)
    {
        auto &slot = slots[tid % 64];
        return tid && __atomic_load_n(&slot.tid, __ATOMIC_ACQUIRE) == tid ? &slot.stamp : nullptr;
    }

    struct Scope {
        Slot *owned = nullptr;
        Scope(ZornSubmitPath26 &table, uint64_t tid, uint64_t entry)
        {
            if (!tid) return;
            auto &s = table.slots[tid % 64];
            uint64_t prior = 0;
            if (__atomic_compare_exchange_n(&s.tid, &prior, tid, false, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED)) {
                owned = &s;
                s.stamp = {entry, 0, 0, 0};
            } else if (prior == tid) {
                s.stamp.entry = 0; // reject both sides of unanticipated recursion
            }
        }
        Scope(const Scope &) = delete;
        Scope &operator=(const Scope &) = delete;
        ~Scope() { if (owned) __atomic_store_n(&owned->tid, 0ULL, __ATOMIC_RELEASE); }
    };

    enum { Matched, Early, BeforeEntry, Prelock, Serial, Context, Issue, Unknown, ToCP,
           StoredBeforeEntry, AfterStore, Width };
    // Same-client chains begin at the fast wait success. Different-client
    // chains begin at the first exact CP observation. Clip overlapping
    // work to that boundary. A CPU store is a separate, overlapping marker.
    template<class Add>
    static void split(const Stamp *p, uint64_t anchor, uint64_t end, uint32_t seen,
                      uint32_t fence, uint64_t stored, Add add)
    {
        add(ToCP, seen);
        if (!p || !p->entry || p->entry > p->request || p->request > p->locked ||
            p->locked > p->dispatch || p->dispatch > end || end - p->entry > 2100000) {
            add(Unknown, uint32_t(end - anchor));
            return;
        }
        auto relative = [&](uint64_t t) { return t > anchor ? uint32_t(t - anchor) : 0u; };
        const uint32_t entry = relative(p->entry), request = relative(p->request);
        const uint32_t locked = relative(p->locked), dispatch = relative(p->dispatch);
        add(Matched, 1);
        add(Early, p->entry < anchor);
        add(BeforeEntry, entry);
        add(Prelock, request - entry);
        add(Serial, locked - request);
        add(Context, dispatch - locked);
        add(Issue, uint32_t(end - anchor) - dispatch);
        const uint32_t age = uint32_t(end) - uint32_t(stored);
        if (fence && uint32_t(stored >> 32) == fence && age <= 2100000 && age <= end &&
            end - age <= p->entry) {
            add(StoredBeforeEntry, 1);
            add(AfterStore, entry - relative(end - age));
        }
    }
};
