// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdint.h>

// Test only. A synchronous owner wait holds the issuer, so no new job
// can enter its ring. The observed tail is NOT a completion or a lease.
// The normal locked capture still supplies the only fence to the presenter.
struct ZornDrainObservation26 {
    enum Match { Absent, Same, Advanced, Expired, Failed, Regressed, Groups };
    uint64_t epochAndTail = 0;
    uint64_t counts[Groups]{};

    template<class Call>
    auto during(uint32_t epoch, uint32_t tail, bool ready, Call call) -> decltype(call())
    {
        if (!(epoch & 1u) || !tail || !ready) return call();
        __atomic_store_n(&epochAndTail, (uint64_t(epoch) << 32) | tail, __ATOMIC_RELEASE);
        const auto result = call();
        __atomic_store_n(&epochAndTail, uint64_t(0), __ATOMIC_RELEASE);
        return result;
    }
    uint64_t observe() const
    {
        return __atomic_load_n(&epochAndTail, __ATOMIC_ACQUIRE);
    }
    static Match compare(uint64_t token, uint32_t epoch, uint32_t actual)
    {
        if (!token) return Absent;
        if (uint32_t(token >> 32) != epoch || !(epoch & 1u)) return Expired;
        if (!actual) return Failed;
        const uint32_t seen = uint32_t(token);
        return actual == seen ? Same : (actual > seen ? Advanced : Regressed);
    }
    void record(uint64_t token, uint32_t before, uint32_t after, uint32_t actual, uint64_t us)
    {
        if (!(before & 1u) || us > UINT32_MAX) return;
        const auto match = before == after ? compare(token, before, actual) : Expired;
        // Pair each count and duration in one atomic update. Fewer than
        // 2^32 calls per boot. Subtract snapshots before unpacking.
        __atomic_fetch_add(&counts[match], (us << 32) | 1u, __ATOMIC_RELAXED);
    }
    void snapshot(uint64_t (&out)[Groups]) const
    {
        for (unsigned i = 0; i < Groups; ++i)
            out[i] = __atomic_load_n(&counts[i], __ATOMIC_RELAXED);
    }
};
extern ZornDrainObservation26 zornDrainObservation26;
