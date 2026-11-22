// SPDX-License-Identifier: BSD-2-Clause-Patent
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <unordered_map>
#include "ZornPanelSampling383.h"

static std::unordered_map<uint32_t *, size_t> live;
static unsigned allocations, deallocations;
static bool failNext;

static uint32_t *allocate(size_t elements)
{
    ++allocations;
    assert(elements > 0);
    if (failNext) {
        failNext = false;
        return nullptr;
    }
    auto *p = new uint32_t[elements];
    assert(live.emplace(p, elements).second);
    return p;
}

static void deallocate(uint32_t *p, size_t elements)
{
    const auto it = live.find(p);
    assert(it != live.end() && it->second == elements);
    live.erase(it);
    ++deallocations;
    delete[] p;
}

#define IONew(type, count) allocate(count)
#define IODelete(pointer, type, count) deallocate(pointer, count)

struct RowJob;

struct IOMobileFramebuffer {
    unsigned fThreads;
    uint32_t *fBlendRow = nullptr;
    uint32_t fBlendRowSize = 0;
    size_t fBlendAllocationElements = 0;
    uint32_t *fHelperBlend[7]{};

    uint32_t fPanelHeight = 4, fRowBytes = 16;
    uint32_t fColumn[4]{};
    uint16_t fColumnWeight[4]{};
    bool fDiff = false;
    unsigned fDiffPixels = 0, fDiffLeft = ~0u, fDiffRight = 0, fDiffTop = ~0u, fDiffBottom = 0;

    bool ensureBlendRows(uint32_t width);
    void drawRowsImpl(const RowJob *, int32_t, int32_t, uint32_t *);
    void prepareScratch(RowJob &);
};

#include "rows.inc"
#include "scratch.inc"

static void verifyLanes(const IOMobileFramebuffer &fb, unsigned expectedStride)
{
    assert(fb.fBlendRowSize == expectedStride);
    assert(fb.fBlendAllocationElements == expectedStride * fb.fThreads);
    assert(live.at(fb.fBlendRow) == fb.fBlendAllocationElements);
    for (unsigned helper = 0; helper + 1 < fb.fThreads; ++helper)
        assert(fb.fHelperBlend[helper] == fb.fBlendRow + expectedStride * (helper + 1));
    for (unsigned lane = 0; lane < fb.fThreads; ++lane) {
        auto *row = lane ? fb.fHelperBlend[lane - 1] : fb.fBlendRow;
        row[0] = row[expectedStride - 1] = lane + 1;
    }
    for (unsigned lane = 0; lane < fb.fThreads; ++lane)
        assert(fb.fBlendRow[expectedStride * lane] == lane + 1);
}

static void lifecycle(unsigned workers)
{
    IOMobileFramebuffer fb{workers};
    RowJob job{};
    job.sw = 1125;
    job.sh = 2436;
    job.py1 = 3200;
    job.filter = true;
    const unsigned first = allocations;
    const unsigned freed = deallocations;

    failNext = true;
    fb.prepareScratch(job);
    assert(!job.filter && live.empty() && !fb.fBlendRow && !fb.fBlendAllocationElements);
    assert(allocations == first + 1 && deallocations == freed);

    job.filter = true;
    fb.prepareScratch(job);
    assert(job.filter && live.size() == 1 && allocations == first + 2);
    verifyLanes(fb, 1136);
    auto *firstRow = fb.fBlendRow;
    job.sw = 1136;
    fb.prepareScratch(job);
    assert(job.filter && allocations == first + 2);

    failNext = true;
    job.sw = 1137;
    fb.prepareScratch(job);
    assert(!job.filter && live.size() == 1 && fb.fBlendRow == firstRow);
    assert(allocations == first + 3 && deallocations == freed);
    verifyLanes(fb, 1136);

    job.sw = 1125;
    job.filter = true;
    fb.prepareScratch(job);
    assert(job.filter && allocations == first + 3);

    job.sw = 1137;
    assert(job.filter);
    fb.prepareScratch(job);
    assert(job.filter && live.size() == 1 && fb.fBlendRow != firstRow);
    assert(allocations == first + 4 && deallocations == freed + 1);
    verifyLanes(fb, 1152);
    deallocate(fb.fBlendRow, fb.fBlendAllocationElements);
    assert(live.empty());
}

static void withoutScratch(int32_t sourceRows, int32_t panelRows, bool injectFailure = false)
{
    IOMobileFramebuffer fb{3};
    uint32_t source[] = {0xff113366, 0xff4477aa, 0xffbbeeff, 0x80ffcc11, 0x80441177, 0x80dddddd};
    uint32_t target[16]{};
    int64_t offsets[4]{};
    ZornPanelSampling383::Cache columns, rows;

    RowJob job{};
    job.pixels = reinterpret_cast<const uint8_t *>(source);
    job.target = reinterpret_cast<uint8_t *>(target);
    job.stride = 3 * sizeof(uint32_t);
    job.sw = 3;
    job.sh = sourceRows;
    job.px1 = job.cx1 = 4;
    job.py1 = panelRows;
    job.filter = true;

    const unsigned before = allocations;
    failNext = injectFailure;
    fb.prepareScratch(job);
    assert(job.filter == !injectFailure && !fb.fBlendRow && !failNext &&
           allocations == before + unsigned(injectFailure));
    ZornPanelSampling383::columns(columns, {0, 4, 0, 4, 3, 0, job.filter}, fb.fColumn, fb.fColumnWeight);
    ZornPanelSampling383::rows(rows, {0, panelRows, 0, panelRows, sourceRows, 0, job.filter}, offsets);

    for (auto *rowOffsets : {offsets, static_cast<int64_t *>(nullptr)}) {
        job.rowOffsets = rowOffsets;
        fb.drawRowsImpl(&job, 0, panelRows, nullptr);
        for (int y = 0; y < panelRows; ++y) {
            const auto *row = source + (y * sourceRows / panelRows) * 3;
            for (int x = 0; x < 4; ++x) {
                const auto c = fb.fColumn[x], w = uint32_t(fb.fColumnWeight[x]);
                const auto expected = job.filter ? blend(row[c], row[c + (w != 0)], w) : row[c];
                assert(target[y * 4 + x] == expected);
            }
        }
    }
}

int main()
{
    for (unsigned workers = 1; workers <= 8; ++workers) lifecycle(workers);
    withoutScratch(1, 4);
    withoutScratch(2, 2);
    withoutScratch(2, 4, true);
    assert(allocations == 33 && deallocations == 16);
    std::puts("PASS exact-size retirement, 1–8 drawers, failed growth, and filtered output with no scratch");
}
