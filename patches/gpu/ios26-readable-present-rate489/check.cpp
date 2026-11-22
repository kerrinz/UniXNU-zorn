// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "ZornOpticalPresentMarkers486.h"
#include <cassert>
#include <cstdio>
#include <memory>
#include <vector>

namespace O = ZornOpticalPresentMarkers486;
namespace S = ZornScanoutSeconds482;
namespace L = ZornLogicalScanout480;

int main()
{
    constexpr uint32_t start = 130000000;
    S::Trace trace{};
    S::Bin rate{};
    trace.note(start, start + 1000, true);
    trace.note(start, start + 999999, false);
    trace.note(start, start + 1000000, true);
    assert(!trace.previousSecond(start, start - 1, rate));
    assert(!trace.previousSecond(start, start + 999999, rate));
    assert(trace.previousSecond(start, start + 1000000, rate));
    assert(rate.completed == 2 && rate.changed == 1);
    assert(trace.previousSecond(start, start + 2000000, rate));
    assert(rate.completed == 1 && rate.changed == 1);
    assert(trace.previousSecond(start, start + 3000000, rate));
    assert(rate.completed == 0 && rate.changed == 0);
    assert(!trace.previousSecond(start, start + uint64_t(S::Seconds + 1) * S::SecondUs, rate));
    trace.note(start, start - 1, false);
    assert(!trace.previousSecond(start, start + 1000000, rate));

    std::vector<uint32_t> original(L::StridePixels * ZORN_SCANOUT_HEIGHT);
    for (size_t i = 0; i < original.size(); ++i) original[i] = uint32_t(i * 2654435761u);
    std::vector<uint32_t> pixels = original;
    auto *bytes = reinterpret_cast<uint8_t *>(pixels.data());
    static_assert(O::rateAvoidsSamples());
    const auto sample = L::signature(bytes);
    auto overlay = std::make_unique<O::Overlay>();
    const auto verifyAndRestore = [&] {
        assert(L::signature(bytes) == sample);
        for (unsigned y = O::RateY; y < O::RateY + O::RateHeight; ++y) {
            for (unsigned x = O::RateX; x < O::RateX + O::RateWidth; ++x) {
                assert(overlay->pristine(pixels.data(), y, x) == original[y * L::StridePixels + x]);
            }
        }
        for (unsigned b = 0; b < O::Bands; ++b) {
            const unsigned y = O::Rows[b];
            const uint32_t wire = O::dataCells(193, 0x25481, b);
            for (unsigned bit = 0; bit < O::Cells; ++bit)
                assert(pixels[y * L::StridePixels + O::X + bit * O::Cell] ==
                       (wire & (1u << bit) ? O::White : O::Black));
        }
        overlay->repaint(bytes);
        assert(pixels == original);
    };
    const auto glyphRow = [&](unsigned glyph, unsigned row) {
        unsigned bits = 0;
        for (unsigned column = 0; column < 3; ++column) {
            const unsigned x = O::RateX + glyph * O::RateGlyphStep + column * O::RateScale;
            const auto pixel = pixels[(O::RateY + row * O::RateScale) * L::StridePixels + x];
            assert(pixel == O::White || pixel == O::Black);
            bits = (bits << 1) | (pixel == O::White);
        }
        return bits;
    };
    overlay->draw(bytes, 193, 0x25481, true);
    assert(glyphRow(0, 0) == 0 && glyphRow(0, 2) == 7);
    verifyAndRestore();
    rate = {24, 13};
    overlay->draw(bytes, 193, 0x25481, true, &rate);
    constexpr unsigned expected[] = {5, 7, 7, 2, 5, 2, 7};
    for (unsigned glyph = 0; glyph < 7; ++glyph) assert(glyphRow(glyph, 2) == expected[glyph]);
    verifyAndRestore();
    overlay->draw(bytes, 193, 0x25481);
    assert(!overlay->rateValid);
    verifyAndRestore();
    std::puts("PASS v489 DSI/RGB window, warm-up, idle, glyphs, optical wire and pristine restore");
}
