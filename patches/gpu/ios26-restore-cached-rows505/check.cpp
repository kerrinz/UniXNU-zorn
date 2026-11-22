// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "ZornLogicalScanout480.h"
#include "ZornOpticalPresentMarkers486.h"

#include <cassert>
#include <cstdio>
#include <memory>
#include <vector>

int main()
{
    namespace Scanout = ZornLogicalScanout480;
    constexpr uint32_t guard = 0x28c10941;
    constexpr auto sourcePixels = Scanout::StridePixels * Scanout::Height;
    constexpr auto targetPixels = Scanout::StridePixels * ZORN_SCANOUT_HEIGHT;
    std::vector<uint32_t> source(sourcePixels), legacy(targetPixels + 2, guard), result(targetPixels + 2, guard);
    for (uint32_t i = 0; i < sourcePixels; ++i)
        source[i] = i * 0x1958f3u ^ (i >> 4);
    auto pixels = std::make_unique<ZornOpticalPresentMarkers486::Overlay>();
    auto scratch = std::make_unique<Scanout::RestoreRows>();
    pixels->draw(reinterpret_cast<uint8_t *>(source.data()), 55, 0x2a3bd, true);
    const auto *input = static_cast<const volatile uint32_t *>(source.data());
    for (bool marks : {true, false}) {
        if (!marks) {
            pixels->repaint(reinterpret_cast<uint8_t *>(source.data()));
            pixels->valid = false;
        }
        const auto pristine = [&](uint32_t y, uint32_t x) {
            assert(y < Scanout::Height && x < Scanout::Width);
            return pixels->pristine(input, y, x);
        };
        uint64_t legacyReads = 0, cachedReads = 0;
        Scanout::expandForRestoreWith(reinterpret_cast<uint8_t *>(legacy.data() + 1),
            [&](uint32_t y, uint32_t x) { ++legacyReads; return pristine(y, x); });
        Scanout::expandForRestoreCached(reinterpret_cast<uint8_t *>(result.data() + 1),
            [&](uint32_t y, uint32_t x) { ++cachedReads; return pristine(y, x); }, *scratch);
        assert(legacy == result && result.front() == guard && result.back() == guard);
        assert(legacyReads == uint64_t(ZORN_SCANOUT_HEIGHT) * ZORN_SCANOUT_WIDTH * 4);
        assert(cachedReads == uint64_t(Scanout::Height) * Scanout::Width);
        std::printf("PASS v505 %s, identical %u output pixels, %llu -> %llu source reads\n",
                    marks ? "marked source" : "clean source", unsigned(targetPixels),
                    static_cast<unsigned long long>(legacyReads), static_cast<unsigned long long>(cachedReads));
    }
}
