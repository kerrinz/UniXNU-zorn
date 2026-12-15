// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdint.h>

// ABI v1 supplies IBs only. A writable mapping is a *possible* destination.
// This observer never authorizes scanout or replaces the real producer wait.
namespace ZornSurfaceAudit26 {
enum Field : unsigned {
    Attempts, Unknown, NoImport, Older, Newer, Exact, Retired, TailEqual,
    OneMap, ManyMaps, UnmatchedImport, SeveralTargets, Duplicate,
    Unavailable, Sampled, Mismatch, Pending, Ctl, Done, Error, Busy, Crossed, Fields
};
struct Counters {
    uint32_t values[Fields]{};
    void add(Field f) { __atomic_fetch_add(values + f, 1u, __ATOMIC_RELAXED); }
    void snapshot(uint32_t *out) const {
        for (unsigned i=0; i<Fields; ++i)
            out[i] = __atomic_load_n(values + i, __ATOMIC_RELAXED);
    }
};

// Each import holds its MiniIOSurface table entry through unmap. SID reuse
// and CPU mapping changes are serialized by gSurfaceLock. The submit owner
// publishes one word after a successful ring commit, before issuer unlock.
struct Entry {
    uint64_t publication{};
    uint32_t generation{}, maps{};
    void map() { if (maps != UINT32_MAX) ++maps; }
    void unmap() { if (!maps || maps == UINT32_MAX) maps = UINT32_MAX; else --maps; }
    void submitted(uint32_t fence, bool unmatched, bool several) {
        if (!fence) return;
        const uint64_t next = uint64_t(fence) << 32 | (unmatched ? 1u : 0u) | (several ? 2u : 0u);
        const uint64_t old = __atomic_load_n(&publication, __ATOMIC_RELAXED);
        // A repeated mapping of this same object in a single submission.
        if ((old >> 32) == fence) __atomic_fetch_or(&publication, 4ULL, __ATOMIC_RELEASE);
        else if ((old >> 32) < fence) __atomic_store_n(&publication, next, __ATOMIC_RELEASE);
    }
    void observe(Counters &c, uint32_t expected, uint32_t producer, uint32_t retired,
                 uint32_t tail, uint32_t completed) const {
        if (!expected || expected != generation || !producer || maps == UINT32_MAX) {
            c.add(Unknown);
            return;
        }
        if (maps) c.add(maps == 1 ? OneMap : ManyMaps);
        const uint64_t word = __atomic_load_n(&publication, __ATOMIC_ACQUIRE);
        const auto fence = uint32_t(word >> 32);
        if (!fence) { c.add(NoImport); return; }
        if (fence != producer) { c.add(fence < producer ? Older : Newer); return; }
        c.add(Exact);
        if (retired == producer) c.add(Retired);
        if (tail == producer && completed == producer) c.add(TailEqual);
        if (word & 1) c.add(UnmatchedImport);
        if (word & 2) c.add(SeveralTargets);
        if (word & 4) c.add(Duplicate);
    }
};
extern Counters counters;
} // namespace ZornSurfaceAudit26

extern "C" void zorn26_surface_submit(void *, uint32_t, bool, bool);
extern "C" void zorn26_surface_observe(void *, uint32_t, uint32_t, uint32_t, uint32_t);
