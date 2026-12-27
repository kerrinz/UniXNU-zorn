// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include "ZornScopedImports26.h"

// Cooperative IOSurface/NativeMetal ownership, not VM page protection.
// Under gSurfaceLock, exclude allocations with any CPU write lock or
// multiple clients for the rest of that allocation's lifetime.
namespace ZornScanLease26 {
inline constexpr int32_t kRetryWait = static_cast<int32_t>((0x38u << 26) | (0x3fu << 14) | 0x7e1u);
struct Access {
    bool cpu = false, held = false;
    bool acquire(uint32_t maps) {
        if (cpu || held || maps != 1) return false;
        return held = true;
    }
    bool write() { cpu = true; return !held; }
};
inline bool conflict(const ZornScopedImports26::Scope &s, bool ownBacking,
                     uint32_t target, uint32_t shown, uint32_t pending = 0,
                     uint32_t queued = 0)
{
    if (!shown && !pending && !queued) return false;
    // shown/pending sentinel means uncertain hardware ownership. The
    // queued sentinel only means there are multiple or unclassified frames.
    if (shown == UINT32_MAX || pending == UINT32_MAX || !s.present) return true;
    if (!s.writes) return false;
    if (queued == UINT32_MAX) return true;
    // A partial/foreign import may alias any part of the scanout. Only
    // another full, independently allocated kernel surface is disjoint.
    return s.unmatched || s.several || !ownBacking || !target ||
           target == shown || target == pending || target == queued;
}
template<class OwnFn, class GenFn>
inline bool conflictAll(const ZornScopedImports26::Scope &s, OwnFn ownBacking, GenFn generation,
                        uint32_t shown, uint32_t pending = 0, uint32_t queued = 0)
{
    if (!shown && !pending && !queued) return false;
    // shown/pending sentinel means uncertain hardware ownership. The
    // queued sentinel only means there are multiple or unclassified frames.
    if (shown == UINT32_MAX || pending == UINT32_MAX || !s.present) return true;
    if (!s.writes) return false;
    if (queued == UINT32_MAX) return true;
    if (s.unmatched || s.overflow || !s.writtenCount) return true;
    for (uint32_t i = 0; i < s.writtenCount; ++i) {
        void *surf = s.written[i];
        if (!surf || !ownBacking(surf)) return true;
        const uint32_t g = generation(surf);
        if (!g || g == shown || g == pending || g == queued) return true;
    }
    return false;
}
// A writer that lost two successive swaps can request a short gap in
// admission. Already queued swaps must continue draining normally.
extern uint32_t waitingWriters;
struct WriterWait {
    bool waiting = false;
    void begin() {
        if (!waiting) __atomic_fetch_add(&waitingWriters,1u,__ATOMIC_ACQ_REL);
        waiting = true;
    }
    ~WriterWait() {
        if (waiting) __atomic_fetch_sub(&waitingWriters,1u,__ATOMIC_RELEASE);
    }
};
extern uint32_t shown;
extern uint32_t pending;
extern uint32_t queued;
}
extern "C" bool zorn26_reclaim_scan();
extern "C" bool zorn26_reclaim_scan_for(uint32_t target);
extern "C" bool zorn26_swap_in_flight(void);
extern "C" void zorn26_wait_scan_ready(void);
