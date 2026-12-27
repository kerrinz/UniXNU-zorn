// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once

#include "ZornLogicalScanout480.h"
#include "ZornScanoutSeconds482.h"

namespace ZornOpticalPresentMarkers486 {

constexpr uint32_t X = 120, Cell = 42, Cells = 21, Width = Cell * Cells, Height = 36;
constexpr uint32_t Rows[] = {200, 1134, 2168};
constexpr unsigned Bands = sizeof(Rows) / sizeof(Rows[0]);
constexpr uint32_t Black = 0xff000000, White = 0xffffffff;

constexpr bool avoidsSamples()
{
    for (const auto top : Rows) {
        if (top + Height > ZornLogicalScanout480::Height) return false;
        for (unsigned i = 0; i < 8; ++i) {
            const auto sample = (2*i+1)*ZornLogicalScanout480::Height/16;
            if (sample >= top && sample < top + Height) return false;
        }
    }
    return X + Width <= ZornLogicalScanout480::Width;
}
static_assert(avoidsSamples());

inline uint32_t dataCells(uint32_t frameId, uint32_t tag, unsigned band)
{
    const uint32_t data = frameId | (((tag >> (6 * band)) & 63) << 11);
    uint32_t crc = band;
    for (unsigned i = 0; i < 17; ++i) {
        const uint32_t feedback = (crc ^ (data >> i)) & 1;
        crc = (crc >> 1) ^ (feedback ? 3u : 0u);
    }
    return 1u | (data << 1) | (crc << 18); // white reference, 17 data bits, two check bits, black reference
}

static_assert((X | Cell | Width | ZornLogicalScanout480::StridePixels) % 2 == 0);

// Center the numbers in the clear space below the first optical strip.
constexpr unsigned RateScale = 12, RateGlyphStep = 4 * RateScale;
constexpr unsigned RateX = 394, RateY = 268, RateWidth = 7 * RateGlyphStep, RateHeight = 5 * RateScale;
static_assert((RateX | RateScale) % 2 == 0 && RateX + RateWidth <= ZornLogicalScanout480::Width);
static_assert(RateY >= Rows[0] + Height && RateY + RateHeight <= Rows[1]);
constexpr bool rateAvoidsSamples()
{
    for (unsigned i = 0; i < 8; ++i) {
        const auto sample = (2*i+1)*ZornLogicalScanout480::Height/16;
        if (sample >= RateY && sample < RateY + RateHeight) return false;
    }
    return true;
}
static_assert(rateAvoidsSamples());

inline uint32_t ratePixel(const char (&text)[7], unsigned x, unsigned y)
{
    constexpr uint16_t glyphs[] = {
        0x7b6f, 0x2c97, 0x73e7, 0x73cf, 0x5bc9, 0x79cf,
        0x79ef, 0x7292, 0x7bef, 0x7bcf, 0x12a4, 0x01c0,
    };
    const unsigned column = (x % RateGlyphStep) / RateScale;
    if (column == 3) return Black;
    const char character = text[x / RateGlyphStep];
    const unsigned glyph = character == '-' ? 11 : character == '/' ? 10 : unsigned(character - '0');
    return glyphs[glyph] & (1u << ((4 - y / RateScale) * 3 + (2 - column))) ? White : Black;
}

struct Overlay {
    uint64_t saved[Bands][Height][Width/2]{};
    uint64_t savedRate[RateHeight][RateWidth / 2]{};
    bool valid = false;
    bool rateValid = false;

    void draw(uint8_t *memory, uint32_t frameId, uint32_t tag, bool showRate = false, const ZornScanoutSeconds482::Bin *rate = nullptr)
    {
        constexpr auto pitch = ZornLogicalScanout480::StridePixels;
        auto *pixels = reinterpret_cast<volatile uint64_t *>(memory);
        for (unsigned band = 0; band < Bands; ++band) {
            const auto cells = dataCells(frameId, tag, band);
            uint64_t pairs[Cells];
            for (unsigned cell = 0; cell < Cells; ++cell) {
                const auto color = cells & (1u << cell) ? White : Black;
                pairs[cell] = (uint64_t(color) << 32) | color;
            }
            for (unsigned y = 0; y < Height; ++y) {
                auto *row = pixels + ((Rows[band] + y) * pitch + X) / 2;
                // Snapshot a contiguous device row before issuing stores to it.
                for (unsigned x = 0; x < Width / 2; ++x)
                    saved[band][y][x] = row[x];
                for (unsigned cell = 0; cell < Cells; ++cell)
                    for (unsigned i = 0; i < Cell / 2; ++i)
                        row[cell * (Cell / 2) + i] = pairs[cell];
            }
        }
        rateValid = showRate;
        if (rateValid) {
            char text[7] = {'-', '-', '-', '/', '-', '-', '-'};
            const auto digits = [](char *out, unsigned value) {
                out[0] = char('0' + value / 100);
                out[1] = char('0' + value / 10 % 10);
                out[2] = char('0' + value % 10);
            };
            if (rate) {
                digits(text, rate->completed);
                digits(text + 4, rate->changed);
            }
            // Each glyph pixel is a uniform RateScale-by-RateScale block.
            for (unsigned top = 0; top < RateHeight; top += RateScale) {
                uint64_t pairs[RateWidth / RateScale];
                for (unsigned block = 0; block < RateWidth / RateScale; ++block) {
                    const uint64_t color = ratePixel(text, block * RateScale, top);
                    pairs[block] = (color << 32) | color;
                }
                for (unsigned y = top; y < top + RateScale; ++y) {
                    auto *row = pixels + ((RateY + y) * pitch + RateX) / 2;
                    for (unsigned x = 0; x < RateWidth / 2; ++x)
                        savedRate[y][x] = row[x];
                    for (unsigned block = 0; block < RateWidth / RateScale; ++block)
                        for (unsigned i = 0; i < RateScale / 2; ++i)
                            row[block * (RateScale / 2) + i] = pairs[block];
                }
            }
        }
        valid = true;
    }

    void repaint(uint8_t *memory) const
    {
        if (!valid) return;
        constexpr auto pitch = ZornLogicalScanout480::StridePixels;
        auto *pixels = reinterpret_cast<volatile uint64_t *>(memory);
        for (unsigned band = 0; band < Bands; ++band)
            for (unsigned y = 0; y < Height; ++y)
                for (unsigned x = 0; x < Width / 2; ++x)
                    pixels[((Rows[band]+y)*pitch + X) / 2 + x] = saved[band][y][x];
        if (rateValid)
            for (unsigned y = 0; y < RateHeight; ++y)
                for (unsigned x = 0; x < RateWidth / 2; ++x)
                    pixels[((RateY + y) * pitch + RateX) / 2 + x] = savedRate[y][x];
    }

    uint32_t pristine(const volatile uint32_t *pixels, unsigned y, unsigned x) const
    {
        if (valid && x >= X && x < X + Width)
            for (unsigned band = 0; band < Bands; ++band)
                if (y >= Rows[band] && y < Rows[band] + Height)
                    return uint32_t(saved[band][y-Rows[band]][(x-X)/2] >> ((x & 1) * 32));
        if (valid && rateValid && x >= RateX && x < RateX + RateWidth &&
            y >= RateY && y < RateY + RateHeight)
            return uint32_t(savedRate[y - RateY][(x - RateX) / 2] >> ((x & 1) * 32));
        return pixels[y*ZornLogicalScanout480::StridePixels + x];
    }
};

} // namespace ZornOpticalPresentMarkers486
