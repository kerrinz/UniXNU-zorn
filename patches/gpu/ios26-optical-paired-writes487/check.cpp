// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "ZornOpticalPresentMarkers486.h"
#include <cassert>
#include <cstdio>
#include <vector>

int main()
{
    namespace O = ZornOpticalPresentMarkers486;
    namespace L = ZornLogicalScanout480;
    constexpr auto Count = L::StridePixels * ZORN_SCANOUT_HEIGHT;
    std::vector<uint32_t> original(Count);
    for (size_t pixel = 0; pixel < original.size(); ++pixel)
        original[pixel] = uint32_t(pixel * 2654435761u);
    std::vector<uint32_t> tagged = original, restored(Count), expected(Count);
    auto *pixels = reinterpret_cast<uint8_t *>(tagged.data());
    const auto baseline = L::signature(pixels);
    auto *overlay = new O::Overlay;
    overlay->draw(pixels, 193, 0x25481);
    assert(overlay->valid && L::signature(pixels) == baseline);
    L::expandForRestoreWith(reinterpret_cast<uint8_t *>(restored.data()), [&](unsigned y, unsigned x) {
        return overlay->pristine(tagged.data(),y,x);
    });
    L::expandForRestore(reinterpret_cast<uint8_t *>(expected.data()), reinterpret_cast<uint8_t *>(original.data()));
    assert(restored == expected && tagged != original);
    overlay->repaint(pixels);
    assert(tagged == original);
    delete overlay;
    for (unsigned band=0; band<O::Bands; ++band) std::printf("%x\n",O::dataCells(193,0x25481,band));
}
