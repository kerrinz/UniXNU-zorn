// SPDX-License-Identifier: BSD-2-Clause-Patent
#include <algorithm>
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <random>
#include <vector>
#include "ZornPanelSampling383.h"

struct RowJob;
struct IOMobileFramebuffer {
    uint32_t fPanelHeight = 1, fRowBytes = 0;
    uint32_t fColumn[256]{};
    uint16_t fColumnWeight[256]{};
    bool fDiff = false;
    unsigned fDiffPixels = 0, fDiffLeft = ~0u, fDiffRight = 0, fDiffTop = ~0u, fDiffBottom = 0;
    void drawRowsImpl(const RowJob *, int32_t, int32_t, uint32_t *);
};
#include "rows.inc"

int main()
{
    std::mt19937 random(399);
    unsigned flatOutputs = 0, filteredOutputs = 0, diffPixels = 0;
    constexpr uint32_t clear = 0xdeadbeef, flat = 0xff010203;
    namespace P = ZornPanelSampling383;
    for (unsigned trial = 0; trial < 300; ++trial) {
        const int width = 8 + random() % 210;
        const int extent = 64 + random() % 190;
        const int origin = int(random() % 17) - 8;
        const int begin = std::max(0, origin);
        const int end = std::min(250, origin + extent - int(random() % 8));
        const uint32_t vweight = 1 + random() % 255;
        const int64_t offset = vweight;
        const int change = 1 + random() % unsigned(width - 1);
        const uint32_t changePixel = 0xff302010u + trial;
        std::vector<uint32_t> source(2 * width, flat);
        source[width + change] = changePixel;
        std::vector<uint32_t> scratch(width, clear), output(256, clear);
        IOMobileFramebuffer fb;
        fb.fRowBytes = unsigned(output.size() * sizeof(uint32_t));
        fb.fDiff = trial % 3 == 0;
        P::Cache cache;
        P::columns(cache, {origin, origin + extent, begin, end, width, 0, true}, fb.fColumn, fb.fColumnWeight);
        const RowJob job{reinterpret_cast<const uint8_t *>(source.data()), reinterpret_cast<uint8_t *>(output.data()),
                         unsigned(width * sizeof(uint32_t)), 0, 0, width, 2, origin, 0, origin + extent, 3,
                         begin, end, 0, 1, true, false, false, &offset};
        fb.drawRowsImpl(&job, 0, 1, scratch.data());
        for (int x = 0; x < int(output.size()); ++x) {
            if (x < begin || x >= end) {
                assert(output[x] == clear);
                continue;
            }
            const uint32_t col = fb.fColumn[x], weight = fb.fColumnWeight[x];
            const uint32_t other = col + (weight != 0);
            assert(other < unsigned(width));
            const uint32_t a = blend(source[col], source[width + col], vweight);
            const uint32_t b = blend(source[other], source[width + other], vweight);
            assert(output[x] == blend(a, b, weight));
        }
        if (fb.fDiff) {
            assert(fb.fDiffPixels == unsigned(end - begin));
            assert(fb.fDiffLeft == unsigned(begin) && fb.fDiffRight == unsigned(end - 1));
            diffPixels += fb.fDiffPixels;
        } else {
            unsigned prefix = 0;
            if (end - begin >= 64) {
                // Direct call checks the contributor edge independently of the row dispatcher.
                std::fill(output.begin(), output.end(), clear);
                prefix = renderSharedFlatPrefix(source.data(), source.data() + width, fb.fColumn + begin,
                                                fb.fColumnWeight + begin, output.data() + begin, end - begin);
                assert(prefix <= unsigned(end - begin));
                for (unsigned i = 0; i < unsigned(end - begin); ++i) {
                    const unsigned x = begin + i;
                    if (i < prefix) {
                        const unsigned column = fb.fColumn[x];
                        const unsigned contributor = column + (fb.fColumnWeight[x] != 0);
                        assert(output[x] == flat && column != unsigned(change) && contributor != unsigned(change));
                    } else {
                        assert(output[x] == clear);
                    }
                }
            }
            flatOutputs += prefix;
            filteredOutputs += end - begin - prefix;
        }
    }
    assert(flatOutputs && filteredOutputs && diffPixels);
    printf("PASS %u shared-prefix pixels, %u suffix pixels, and %u diff pixels\n",
           flatOutputs, filteredOutputs, diffPixels);
}
