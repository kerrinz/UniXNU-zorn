// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once

#include "ZornVigMediaGeometry.h"

namespace ZornQseedScanout {

struct RegisterValue {
    uint32_t offset, value;
};

inline constexpr uint32_t SourceWidth = 1125, SourceHeight = 2436;
inline constexpr uint32_t PhaseOne = 1 << 21;
inline constexpr unsigned PipeRegisters = 24;

struct Configuration {
    RegisterValue pipes[2][PipeRegisters];
};

constexpr uint32_t pair(uint32_t low, uint32_t high) { return low | (high << 16); }

// Geometry and packed BGRA format verified on the inherited K80 route. The
// candidate keeps both destination rectangles, format and physical pitch.
// Parameters follow the fixed MiCode sde_plane.c, sde_hw_sspp.c and sde_hw_util.c.
inline bool build(const uint32_t (&inherited)[ZornVigMediaGeometry::Words],
                  uint64_t sourceBytes, Configuration &output)
{
    namespace V = ZornVigMediaGeometry;
    constexpr auto tile = ZORN_SCANOUT_WIDTH / 2;
    constexpr auto unitySize = pair(tile, ZORN_SCANOUT_HEIGHT);
    constexpr uint64_t minimum = uint64_t(SourceHeight) * ZORN_SCANOUT_STRIDE;
    if (inherited[0] != V::Observed || sourceBytes < minimum) return false;
    for (unsigned pipe = 0; pipe != 2; ++pipe) {
        const auto *row = inherited + 1 + pipe * V::PipeWords;
        const uint32_t origin = tile * pipe;
        if (row[V::SourceSize] != unitySize || row[V::DestinationSize] != unitySize ||
            row[V::SourceOrigin] != origin || row[V::DestinationOrigin] != origin ||
            row[V::Address] != ZORN_SCANOUT_FRONT || row[V::Stride] != ZORN_SCANOUT_STRIDE ||
            row[V::Format] != 0x237ff || row[V::Unpack] != 0x03020001 ||
            row[V::Operation] != 0x80000000 || row[V::MultiRect] ||
            row[V::ScalerVersion] != 0x3003 || row[V::ScalerMode]) return false;
    }

    constexpr auto stepX = uint32_t(uint64_t(PhaseOne) * SourceWidth / ZORN_SCANOUT_WIDTH);
    constexpr auto stepY = uint32_t(uint64_t(PhaseOne) * SourceHeight / ZORN_SCANOUT_HEIGHT);
    constexpr uint32_t bilinearRgbAndAlpha = (1u << 31) | (1u << 29) | (3u << 16) |
        (1u << 14) | (1u << 10) | 1u;
    // sde_init_scaler_blk selects horizontal 4, vertical 2 from 0x3000 onward.
    constexpr uint32_t preload = 0x02040204;
    Configuration configuration{};
    for (unsigned pipe = 0; pipe != 2; ++pipe) {
        const auto base = ZornDpuHandoff321::PipeOffsets[pipe];
        const auto scaler = base + V::Qseed;
        const uint32_t first = pipe * tile * stepX;
        const uint32_t left = first / PhaseOne;
        const uint32_t last = (first + (tile - 1) * stepX) / PhaseOne;
        const uint32_t end = last + 2 < SourceWidth ? last + 2 : SourceWidth;
        const uint32_t cropSize = pair(end - left, SourceHeight);
        const uint32_t phase = first % PhaseOne;
        const RegisterValue wanted[PipeRegisters] = {
            {base + 0x00, cropSize}, {base + 0x08, left},
            {base + 0x100, 0}, {base + 0x104, 0}, {base + 0x108, cropSize},
            {base + 0x110, 0}, {base + 0x114, 0}, {base + 0x118, cropSize},
            {base + 0x120, 0}, {base + 0x124, 0}, {base + 0x128, cropSize},
            {scaler + 0x90, phase}, {scaler + 0x94, 0},
            {scaler + 0x98, phase}, {scaler + 0x9c, 0},
            {scaler + 0x10, stepX}, {scaler + 0x14, stepY},
            {scaler + 0x18, stepX}, {scaler + 0x1c, stepY}, {scaler + 0x20, preload},
            {scaler + 0x40, cropSize}, {scaler + 0x44, cropSize}, {scaler + 0x48, unitySize},
            {scaler + 0x04, bilinearRgbAndAlpha},
        };
        for (unsigned index = 0; index != PipeRegisters; ++index)
            configuration.pipes[pipe][index] = wanted[index];
    }
    output = configuration;
    return true;
}

} // namespace ZornQseedScanout
