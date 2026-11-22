// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "ZornLogicalScanout480.h"

#include <cassert>
#include <cstdio>
#include <vector>

namespace Scanout = ZornLogicalScanout480;

int main()
{
    constexpr uint32_t untouched = 0xdeadbeef;
    constexpr uint32_t solid = 0x8d617bad;
    constexpr unsigned stride = Scanout::StridePixels;
    std::vector<uint32_t> native(stride * ZORN_SCANOUT_HEIGHT);
    std::vector<uint32_t> logical(native.size(), untouched);
    for (unsigned y = 0; y < ZORN_SCANOUT_HEIGHT; ++y)
        for (unsigned x = 0; x < ZORN_SCANOUT_WIDTH; ++x)
            native[y * stride + x] = 0xff000000u | (y << 11) | x;
    auto *src = reinterpret_cast<uint8_t *>(native.data());
    auto *dst = reinterpret_cast<uint8_t *>(logical.data());
    Scanout::seedFromNative(dst, src);
    for (unsigned y = 0; y < Scanout::Height; ++y) {
        for (unsigned x = 0; x < Scanout::Width; ++x) {
            const unsigned physicalY = y * ZORN_SCANOUT_HEIGHT / Scanout::Height;
            const unsigned physicalX = x * ZORN_SCANOUT_WIDTH / Scanout::Width;
            assert(logical[y * stride + x] == native[physicalY * stride + physicalX]);
        }
        for (unsigned x = Scanout::Width; x < stride; ++x)
            assert(logical[y * stride + x] == untouched);
    }
    assert(logical[Scanout::Height * stride] == untouched);
    const size_t sample = (Scanout::Height / 16) * stride + Scanout::Width / 16;
    const auto initial = Scanout::signature(dst);
    logical[sample] ^= 0xff000000;
    assert(Scanout::signature(dst) == initial);
    logical[sample] ^= 1;
    assert(Scanout::signature(dst) != initial);

    for (unsigned y = 0; y < Scanout::Height; ++y)
        for (unsigned x = 0; x < Scanout::Width; ++x)
            logical[y * stride + x] = solid;
    Scanout::expandForRestore(src, dst);
    for (auto pixel : native)
        assert(pixel == solid);
    logical[0] = 0;
    logical[1] = 0xffffffffu;
    constexpr uint32_t last = 0xfdb97531;
    logical[(Scanout::Height - 1) * stride + Scanout::Width - 1] = last;
    Scanout::expandForRestore(src, dst);
    assert(native[0] == 0);
    assert(native[1] == 0xc7c7c7c7u);
    assert(native.back() == last);
    assert(logical[(Scanout::Height - 1) * stride + Scanout::Width - 1] == last);
    assert(logical[Scanout::Height * stride] == untouched);
    std::puts("Logical scanout geometry, padding, RGB sampling and native restore passed.");
}
