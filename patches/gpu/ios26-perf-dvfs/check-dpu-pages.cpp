// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "ZornDpuPages26.h"
#include <cassert>
#include <cstdio>
#include <random>
#include <unordered_set>
#include <vector>

int main()
{
    using P = ZornDpuPages26;
    constexpr uint64_t attrs = (3ULL << 53) | (1u << 10) | (3u << 6) | 3u;
    constexpr uint64_t splash = 0xfc400000u, end = 0xfef00000u;
    constexpr unsigned slots = 6, tables = 121;
    P scratch{};
    std::vector<uint64_t> pages(P::MaxPages), leaves(slots * P::MaxPages), table(tables);
    for (unsigned i = 0; i < tables; ++i) table[i] = 0x85000000u + i * 4096u;
    for (unsigned i = 0; i < P::MaxPages; ++i) pages[i] = 0x100000000ULL + 4096u * i;
    auto ok = [&](unsigned n) {
        return scratch.disjoint(pages.data(), n, splash, end, tables,
            [&](unsigned i) { return table[i]; }, leaves.data(), slots, attrs);
    };
    assert(!ok(0) && !ok(P::MaxPages + 1) && ok(P::MaxPages));
    auto original = pages;
    for (uint64_t invalid : std::vector<uint64_t>{0, 1, 1ULL << 36, splash, end - 4096,
                                                 table.front(), table.back(), pages[72]}) {
        pages[123] = invalid;
        assert(!ok(P::MaxPages));
        pages = original;
    }
    pages[0] = end;
    pages[1] = splash - 4096;
    pages[2] = P::AddressMask;
    assert(ok(P::MaxPages));
    pages = original;
    leaves.back() = attrs | pages[273];
    assert(!ok(P::MaxPages) && ok(273));
    leaves.back() = attrs | 0x200000000ULL;
    assert(ok(P::MaxPages));
    leaves.back() |= 1ULL << 36;
    assert(!ok(P::MaxPages));
    leaves.back() = 0;
    table.back() = 0;
    assert(!ok(1));
    table.back() = 0x86000000u;
    // Many distinct keys at one home bucket must fail closed, never hang.
    unsigned hits = 0;
    for (uint32_t k = 1; hits < 65; ++k)
        if ((k * 0x9e3779b9u) >> 18 == 123u) pages[hits++] = uint64_t(k) << 12;
    assert(!ok(hits));
    std::mt19937 rand(338);
    for (unsigned trial = 0; trial < 2000; ++trial) {
        std::unordered_set<uint64_t> candidate;
        unsigned n = 1 + rand() % 4096;
        bool clear = true;
        for (unsigned i = 0; i < n; ++i) {
            pages[i] = (0x100000ULL + rand() % 0x600000) << 12;
            if (!candidate.insert(pages[i]).second) clear = false;
        }
        for (unsigned i = 0; i < 1024; ++i) {
            const uint64_t page = (0x100000ULL + rand() % 0x600000) << 12;
            leaves[i * 47] = attrs | page;
            if (candidate.count(page)) clear = false;
        }
        assert(ok(n) == clear);
    }
    std::puts("PASS DPU page conflicts, 36-bit boundaries, stale PTEs, collisions, 2000 differential trials");
}
