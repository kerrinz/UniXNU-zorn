// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdint.h>

struct ZornFramebufferProgress26 {
    uint32_t backboardOpens;
    uint32_t backboardStarts;
    uint32_t backboardSwapEnds;
    bool firstSwapEndReturned;
    uint32_t firstSwapEndRaw;
    uint64_t queued;
    uint64_t pixelCopies;
    uint32_t firstFrameStages;
    enum : uint32_t {
        VSyncPort = 1U << 0,
        VSyncCallback = 1U << 1,
        VSyncArmed = 1U << 2,
        VSyncFired = 1U << 3,
        VSyncEnqueued = 1U << 4,
        VSyncSendFailed = 1U << 5,
        VSyncNoSendRight = 1U << 6,
        DefaultSurfaceRequested = 1U << 7,
        DefaultSurfaceRightReturned = 1U << 8,
        SwapBeginRequested = 1U << 9,
    };
};

ZornFramebufferProgress26 zorn26_framebuffer_progress();
