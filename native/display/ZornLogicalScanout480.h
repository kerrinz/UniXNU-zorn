// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once

#include "ZornScanoutHandoff345.h"

namespace ZornLogicalScanout480 {

constexpr uint32_t Width = 1125, Height = 2436;
constexpr uint32_t StridePixels = ZORN_SCANOUT_STRIDE / sizeof(uint32_t);

// Before the first logical flip, partial layers still need the previous
// screen as their background. The caller holds both slot ownership and the
// writer lock, and the source always remains in the other slot.
inline void seedFromNative(uint8_t *target, const uint8_t *previous)
{
    auto *dst = reinterpret_cast<volatile uint32_t *>(target);
    auto *src = reinterpret_cast<const volatile uint32_t *>(previous);
    for (uint32_t y = 0; y < Height; ++y) {
        const auto *row = src + (y * ZORN_SCANOUT_HEIGHT / Height) * StridePixels;
        for (uint32_t x = 0; x < Width; ++x)
            dst[y * StridePixels + x] = row[x * ZORN_SCANOUT_WIDTH / Width];
    }
}

inline uint32_t interpolate(uint32_t a, uint32_t b, uint32_t weight)
{
    constexpr uint32_t lanes = 0x00ff00ff;
    const auto low = (((a & lanes) * (256 - weight) + (b & lanes) * weight) >> 8) & lanes;
    const auto high = ((((a >> 8) & lanes) * (256 - weight) + ((b >> 8) & lanes) * weight)) & 0xff00ff00;
    return low | high;
}

// Rebuild a native-size frame in the inactive slot before switching QSEED
// off. The logical slot can still be the DSI source while this runs.
inline void expandForRestore(uint8_t *target, const uint8_t *previous)
{
    auto *dst = reinterpret_cast<volatile uint32_t *>(target);
    auto *src = reinterpret_cast<const volatile uint32_t *>(previous);
    for (uint32_t y = 0; y < ZORN_SCANOUT_HEIGHT; ++y) {
        const uint32_t phaseY = y * Height * 256u / ZORN_SCANOUT_HEIGHT;
        const uint32_t y0 = phaseY >> 8;
        const auto *top = src + y0 * StridePixels;
        const auto *bottom = y0 + 1 < Height ? top + StridePixels : top;
        for (uint32_t x = 0; x < ZORN_SCANOUT_WIDTH; ++x) {
            const uint32_t phaseX = x * Width * 256u / ZORN_SCANOUT_WIDTH;
            const uint32_t x0 = phaseX >> 8;
            const uint32_t x1 = x0 + 1 < Width ? x0 + 1 : x0;
            const uint32_t upper = interpolate(top[x0], top[x1], phaseX & 255u);
            const uint32_t lower = interpolate(bottom[x0], bottom[x1], phaseX & 255u);
            dst[y * StridePixels + x] = interpolate(upper, lower, phaseY & 255u);
        }
    }
}

inline uint32_t signature(const uint8_t *memory)
{
    const auto *pixels = reinterpret_cast<const volatile uint32_t *>(memory);
    uint32_t hash = 2166136261u;
    for (unsigned y = 0; y < 8; ++y)
        for (unsigned x = 0; x < 8; ++x) {
            const uint32_t index = ((2 * y + 1) * Height / 16) * StridePixels + (2 * x + 1) * Width / 16;
            hash = (hash ^ (pixels[index] & 0x00ffffffu)) * 16777619u;
        }
    return hash;
}

} // namespace ZornLogicalScanout480
