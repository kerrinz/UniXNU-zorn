// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once

#import <Metal/Metal.h>
#include "ScreenProbeGeometry.h"

namespace ScreenProbe {
inline void drawScissor(id<MTLRenderCommandEncoder> encoder, MTLScissorRect rectangle)
{
    [encoder setScissorRect:rectangle];
    [encoder drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
}

// Reuse the authored v193 full-screen triangle and checkerboard fragment.
// Each mark draws one of two cells per bit, with a black and a lit reference.
// The number of draw calls is constant for every frame, including markers.
inline void draw(id<MTLRenderCommandEncoder> encoder, id<MTLRenderPipelineState> pipeline,
                 unsigned frame, unsigned motion)
{
    [encoder setRenderPipelineState:pipeline];
    [encoder setViewport:(MTLViewport){0, 0, Side, Side, 0, 1}];
    const uint16_t word = codeword(frame);
    for (unsigned top : BandTop) {
        drawScissor(encoder, {OriginX + (CellCount - 1) * CellWidth, top, CellWidth, BandHeight});
        for (unsigned bit = 0; bit < 16; ++bit) {
            const unsigned cell = 1 + 2 * bit + ((word >> (15 - bit)) & 1u);
            drawScissor(encoder, {OriginX + cell * CellWidth, top, CellWidth, BandHeight});
        }
    }
    const unsigned shift = (motion % 97u) * 6u;
    drawScissor(encoder, {92 + shift, 240, 196, 128});
    drawScissor(encoder, {668 - shift, 590, 196, 128});
}
}
