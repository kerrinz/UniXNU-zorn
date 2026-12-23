// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdint.h>

// K80 v1 Method 17 uses the existing 3104-byte batch. Like caihong scoped
// submissions, only the leading IB count reaches the command processor.
// The suffix describes imports, never instructions or device addresses.
namespace ZornScopedImports26 {
constexpr uint32_t Capability = 1u << 30, Scoped = 1u << 31;
constexpr uint64_t Read = 1, Write = 2;
constexpr uintptr_t DisjointNonScanout = 1;
struct Scope {
    static constexpr unsigned MaxWritten = 8;
    bool present = false;
    uint32_t entries = 0, writes = 0, unmatched = 0;
    void *first = nullptr;
    bool several = false;
    void *written[MaxWritten]{};
    uint32_t writtenCount = 0;
    bool overflow = false;
};

// Resolve under the submitting client's namespace and issuer. A declaration
// cannot replace normal cache acquisition or prove the absence of aliases.
template<class Batch, class Lookup>
bool inspect(const Batch &request, Lookup lookup, Scope &out)
{
    out = {};
    constexpr unsigned limit = sizeof(request.buffers)/sizeof(request.buffers[0]);
    const uint32_t n = request.buffer_count;
    if (!n || n > limit) return false;
    if (!request.reserved) return true;
    const uint32_t count = request.reserved ^ Scoped;
    if (count > limit-n) return false;
    Scope result{};
    result.present = true;
    result.entries = count;
    for (unsigned i=0; i<count; ++i) {
        const auto &ref = request.buffers[n+i];
        if (!ref.handle || ref.iova || (ref.bytes != Read && ref.bytes != (Read|Write))) return false;
        for (unsigned j=0; j<i; ++j)
            if (request.buffers[n+j].handle == ref.handle) return false;
        void *surface = nullptr;
        const bool write = (ref.bytes & Write) != 0;
        if (!lookup(ref.handle, write, surface)) return false;
        if (!write) continue;
        if (reinterpret_cast<uintptr_t>(surface) == DisjointNonScanout) continue;
        ++result.writes;
        if (!surface) ++result.unmatched;
        else {
            if (!result.first) result.first = surface;
            else if (surface != result.first) result.several = true;
            bool seen = false;
            for (unsigned k = 0; k < result.writtenCount; ++k) {
                if (result.written[k] == surface) { seen = true; break; }
            }
            if (!seen) {
                if (result.writtenCount < Scope::MaxWritten) result.written[result.writtenCount++] = surface;
                else result.overflow = true;
            }
        }
    }
    out = result;
    return true;
}
} // namespace ZornScopedImports26

namespace ZornScopedImports26 {
enum Kind : unsigned { Missing, Legacy, Empty, Unresolved, Multiple, Other, Matched, Kinds };
struct Receipts {
    // A single atomic load validates the exact ring fence and allocation.
    // Never truncate a generation into another allocation's identity.
    static constexpr uint32_t MaxGeneration = 0xfffffff0u;
    uint64_t values[256]{};
    uint32_t counts[Kinds]{};
    void publish(uint32_t fence, const Scope &s, uint32_t generation) {
        if (!fence) return;
        uint32_t tag;
        if (!s.present) tag = Legacy;
        else if (!s.writes) tag = Empty;
        else if (s.several) tag = Multiple;
        else if (!s.first || s.unmatched || !generation || generation > MaxGeneration) tag = Unresolved;
        else tag = generation + Kinds;
        __atomic_store_n(values + fence%256, (uint64_t(fence)<<32) | tag, __ATOMIC_RELEASE);
    }
    Kind lookup(uint32_t fence, uint32_t generation) const {
        const auto word = __atomic_load_n(values + fence%256, __ATOMIC_ACQUIRE);
        if (!fence || (word>>32) != fence) return Missing;
        const auto tag = uint32_t(word);
        if (tag < Kinds) return Kind(tag);
        return generation && tag-Kinds == generation ? Matched : Other;
    }
    bool matchedRetired(uint32_t actualTail, uint32_t actualDone, uint32_t generation,
                        unsigned maxScan = 16) const {
        if (!actualTail || !generation || int32_t(actualTail - actualDone) < 0) return false;
        for (unsigned step = 0; step < maxScan; ++step) {
            const uint32_t f = actualTail - step;
            if (!f) return false;
            const Kind k = lookup(f, generation);
            const bool retired = int32_t(actualDone - f) >= 0;
            if (k == Matched) return retired;
            if (k != Other && k != Empty) return false;
        }
        return false;
    }
    void sample(uint32_t fence, uint32_t generation) {
        __atomic_fetch_add(counts + lookup(fence,generation), 1u, __ATOMIC_RELAXED);
    }
    void snapshot(uint32_t *out) const {
        for (unsigned i=0; i<Kinds; ++i) out[i]=__atomic_load_n(counts+i, __ATOMIC_RELAXED);
    }
};
struct MultiReceipts {
    struct Slot {
        uint32_t seq;
        uint32_t fence;
        uint32_t count;
        uint32_t gens[Scope::MaxWritten];
    };
    Slot slots[256]{};
    void publish(uint32_t fence, const uint32_t *gens, uint32_t count) {
        if (!fence || !gens || !count || count > Scope::MaxWritten) return;
        auto &slot = slots[fence % 256];
        const uint32_t s = __atomic_load_n(&slot.seq, __ATOMIC_RELAXED);
        __atomic_store_n(&slot.seq, s + 1u, __ATOMIC_RELEASE);
        __atomic_thread_fence(__ATOMIC_ACQ_REL);
        slot.fence = fence;
        slot.count = count;
        for (uint32_t i = 0; i < count; ++i) slot.gens[i] = gens[i];
        __atomic_store_n(&slot.seq, s + 2u, __ATOMIC_RELEASE);
    }
    Kind lookup(uint32_t fence, uint32_t generation) const {
        if (!fence || !generation) return Multiple;
        const auto &slot = slots[fence % 256];
        for (unsigned tries = 0; tries < 4u; ++tries) {
            const uint32_t s1 = __atomic_load_n(&slot.seq, __ATOMIC_ACQUIRE);
            if (s1 & 1u) continue;
            const uint32_t f = slot.fence;
            const uint32_t c = slot.count;
            uint32_t g[Scope::MaxWritten]{};
            if (f == fence && c > 0 && c <= Scope::MaxWritten) {
                for (uint32_t i = 0; i < c; ++i) g[i] = slot.gens[i];
            }
            __atomic_thread_fence(__ATOMIC_ACQUIRE);
            const uint32_t s2 = __atomic_load_n(&slot.seq, __ATOMIC_ACQUIRE);
            if (s1 != s2) continue;
            if (f != fence || !c || c > Scope::MaxWritten) return Multiple;
            for (uint32_t i = 0; i < c; ++i)
                if (g[i] == generation) return Matched;
            return Other;
        }
        return Multiple;
    }
};
inline bool matchedRetiredWithMulti(const Receipts &single, const MultiReceipts &multi,
                                    uint32_t actualTail, uint32_t actualDone,
                                    uint32_t generation, unsigned maxScan = 16) {
    if (!actualTail || !generation || int32_t(actualTail - actualDone) < 0) return false;
    for (unsigned step = 0; step < maxScan; ++step) {
        const uint32_t f = actualTail - step;
        if (!f) return false;
        Kind k = single.lookup(f, generation);
        if (k == Multiple) k = multi.lookup(f, generation);
        const bool retired = int32_t(actualDone - f) >= 0;
        if (k == Matched) return retired;
        if (k != Other && k != Empty) return false;
    }
    return false;
}
extern Receipts receipts;
extern MultiReceipts multiReceipts;
} // namespace ZornScopedImports26
