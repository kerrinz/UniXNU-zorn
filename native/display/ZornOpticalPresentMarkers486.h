// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once

#include "ZornLogicalScanout480.h"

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

struct Overlay {
    uint32_t saved[Bands][Height][Width]{};
    bool valid = false;

    void draw(uint8_t *memory, uint32_t frameId, uint32_t tag)
    {
        constexpr auto pitch = ZornLogicalScanout480::StridePixels;
        auto *pixels = reinterpret_cast<volatile uint32_t *>(memory);
        for (unsigned band = 0; band < Bands; ++band) {
            const auto cells = dataCells(frameId, tag, band);
            for (unsigned y = 0; y < Height; ++y) {
                auto *row = pixels + (Rows[band] + y) * pitch + X;
                for (unsigned cell = 0; cell < Cells; ++cell) {
                    const auto color = cells & (1u << cell) ? White : Black;
                    for (unsigned i = 0; i < Cell; ++i) {
                        const auto x = cell * Cell + i;
                        saved[band][y][x] = row[x];
                        row[x] = color;
                    }
                }
            }
        }
        valid = true;
    }

    void repaint(uint8_t *memory) const
    {
        if (!valid) return;
        constexpr auto pitch = ZornLogicalScanout480::StridePixels;
        auto *pixels = reinterpret_cast<volatile uint32_t *>(memory);
        for (unsigned band = 0; band < Bands; ++band)
            for (unsigned y = 0; y < Height; ++y)
                for (unsigned x = 0; x < Width; ++x)
                    pixels[(Rows[band]+y)*pitch + X + x] = saved[band][y][x];
    }

    uint32_t pristine(const volatile uint32_t *pixels, unsigned y, unsigned x) const
    {
        if (valid && x >= X && x < X + Width)
            for (unsigned band = 0; band < Bands; ++band)
                if (y >= Rows[band] && y < Rows[band] + Height)
                    return saved[band][y-Rows[band]][x-X];
        return pixels[y*ZornLogicalScanout480::StridePixels + x];
    }
};

} // namespace ZornOpticalPresentMarkers486
