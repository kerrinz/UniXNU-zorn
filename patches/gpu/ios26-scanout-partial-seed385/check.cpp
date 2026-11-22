// SPDX-License-Identifier: BSD-2-Clause-Patent
#include <algorithm>
#include <cassert>
#include <cstdio>
#include <vector>

#include "ZornGopLiveSession348.h"

namespace {
constexpr unsigned Width = ZORN_SCANOUT_WIDTH, Height = ZORN_SCANOUT_HEIGHT;
constexpr size_t Pixels = size_t(Width) * Height;
constexpr uint32_t Guard = 0x77665544, Unwritten = 0xffabcdef;

struct Rect {
    unsigned left, top, right, bottom;
};

uint32_t pattern(size_t index)
{
    return uint32_t(index) * 0x5bd1e995u;
}

size_t check(Rect rect)
{
    std::vector<uint64_t> visible(Pixels / 2 + 2), candidate(visible.size()), baseline(visible.size());
    auto *front = reinterpret_cast<uint32_t *>(visible.data() + 1);
    auto *back = reinterpret_cast<uint32_t *>(candidate.data() + 1);
    auto *expected = reinterpret_cast<uint32_t *>(baseline.data() + 1);
    auto *referenceBytes = reinterpret_cast<uint8_t *>(expected);
    auto *targetBytes = reinterpret_cast<uint8_t *>(back);
    auto *visibleBytes = reinterpret_cast<const uint8_t *>(front);
    for (size_t index = 0; index < Pixels; ++index) front[index] = pattern(index);
    std::fill(back - 2, back + Pixels + 2, Guard);
    std::fill(back, back + Pixels, Unwritten);
    ZornGopLiveSession348::seed(referenceBytes, visibleBytes);
    ZornGopLiveSession348::seedUncovered(targetBytes, visibleBytes, rect.left, rect.top, rect.right, rect.bottom);
    size_t copied = 0;
    for (unsigned row = 0; row < Height; ++row) {
        for (unsigned col = 0; col < Width; ++col) {
            size_t index = size_t(row) * Width + col;
            if (row < rect.top || row >= rect.bottom || col < rect.left || col >= rect.right) {
                assert(back[index] == expected[index]);
                ++copied;
            } else {
                assert(back[index] == Unwritten);
                // Model the accepted layer's final store, preserving arbitrary pixels.
                back[index] = expected[index] = pattern(index) ^ 0x00ffffff;
            }
            assert(front[index] == pattern(index));
        }
    }
    assert(std::equal(back, back + Pixels, expected));
    assert(copied == Pixels - size_t(rect.right - rect.left) * (rect.bottom - rect.top));
    assert(back[-2] == Guard && back[-1] == Guard && back[Pixels] == Guard && back[Pixels + 1] == Guard);
    return copied * sizeof(uint32_t);
}
}

int main()
{
    assert(check({0, 0, Width, Height}) == 0);
    assert(check({0, 1, Width, Height - 1}) == 2 * ZORN_SCANOUT_STRIDE);
    assert(check({0, 0, Width - 1, Height}) == Height * sizeof(uint32_t));
    assert(check({1, 0, Width, Height}) == Height * sizeof(uint32_t));
    check({1, 0, Width - 1, Height});
    check({5, 17, 1018, 721});
    check({Width - 1, Height - 1, Width, Height});
    check({0, 0, 1, 1});
    const auto nearFull = check({1, 1, Width - 1, Height - 1});
    std::printf("baseline_bytes=%d complement_bytes=%zu\n", ZORN_SCANOUT_BYTES, nearFull);
}
