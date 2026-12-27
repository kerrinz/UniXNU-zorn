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
template<class ReadPixel>
inline void expandForRestoreWith(uint8_t *target, ReadPixel read)
{
    auto *dst = reinterpret_cast<volatile uint32_t *>(target);
    for (uint32_t y = 0; y < ZORN_SCANOUT_HEIGHT; ++y) {
        const uint32_t phaseY = y * Height * 256u / ZORN_SCANOUT_HEIGHT;
        const uint32_t y0 = phaseY >> 8;
        const uint32_t y1 = y0 + 1 < Height ? y0 + 1 : y0;
        for (uint32_t x = 0; x < ZORN_SCANOUT_WIDTH; ++x) {
            const uint32_t phaseX = x * Width * 256u / ZORN_SCANOUT_WIDTH;
            const uint32_t x0 = phaseX >> 8;
            const uint32_t x1 = x0 + 1 < Width ? x0 + 1 : x0;
            const uint32_t upper = interpolate(read(y0, x0), read(y0, x1), phaseX & 255u);
            const uint32_t lower = interpolate(read(y1, x0), read(y1, x1), phaseX & 255u);
            dst[y * StridePixels + x] = interpolate(upper, lower, phaseY & 255u);
        }
    }
}

struct RestoreRows {
    uint32_t source[Width];
    uint32_t expanded[2][ZORN_SCANOUT_WIDTH];
};

// Cache CPU data only. The original slot stays immutable and the caller
// exclusively owns the destination and this scratch for the whole restore.
template<class ReadPixel>
inline void expandForRestoreCached(uint8_t *target, ReadPixel read, RestoreRows &scratch)
{
    const auto loadRow = [&](uint32_t y) {
        for (uint32_t x = 0; x < Width; ++x)
            scratch.source[x] = read(y, x);
        auto &out = scratch.expanded[y & 1];
        for (uint32_t x = 0; x < ZORN_SCANOUT_WIDTH; ++x) {
            const uint32_t phase = x * Width * 256u / ZORN_SCANOUT_WIDTH;
            const uint32_t x0 = phase >> 8;
            const uint32_t x1 = x0 + 1 < Width ? x0 + 1 : x0;
            out[x] = interpolate(scratch.source[x0], scratch.source[x1], phase & 255u);
        }
    };

    auto *dst = reinterpret_cast<volatile uint32_t *>(target);
    uint32_t nextSource = 0;
    for (uint32_t y = 0; y < ZORN_SCANOUT_HEIGHT; ++y) {
        const uint32_t phase = y * Height * 256u / ZORN_SCANOUT_HEIGHT;
        const uint32_t y0 = phase >> 8;
        const uint32_t y1 = y0 + 1 < Height ? y0 + 1 : y0;
        while (nextSource <= y1) loadRow(nextSource++);
        const auto &upper = scratch.expanded[y0 & 1];
        const auto &lower = scratch.expanded[y1 & 1];
        for (uint32_t x = 0; x < ZORN_SCANOUT_WIDTH; ++x)
            dst[y * StridePixels + x] = interpolate(upper[x], lower[x], phase & 255u);
    }
}

inline void expandForRestore(uint8_t *target, const uint8_t *previous)
{
    auto *src = reinterpret_cast<const volatile uint32_t *>(previous);
    expandForRestoreWith(target, [&](unsigned y, unsigned x) { return src[y*StridePixels+x]; });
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
