// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif
struct ZornThreadCensus26;
void zorn26_note_backboard_display_client(void);
int32_t zorn26_ui_display_census(int32_t springboardPid, struct ZornThreadCensus26 *rows,
                              uint32_t *firstThreadWait);
#ifdef __cplusplus
}

struct ZornUIDisplayReturns26 {
    uint64_t swapEnd, surfaceInit, surfaceInitSizes, surfaceCreate, framebufferUnsupported;
    uint32_t backboardPid;
};

static constexpr unsigned ZornUIWaitRowBytes26 = 19;
static constexpr unsigned ZornUIDisplayReturnsBytes26 = 44;

static inline void zorn26_write_ui_scalar(uint8_t *&output, uint64_t value, unsigned bytes)
{
    for (unsigned i = 0; i < bytes; ++i) {
        *output++ = uint8_t(value);
        value >>= 8;
    }
}

static inline void zorn26_write_ui_wait_row(uint8_t *output, const ZornThreadCensus26 &row,
                                         uint32_t firstThreadWait)
{
    zorn26_write_ui_scalar(output, row.total, 4);
    *output++ = row.present | (row.active << 1) | (row.truncated << 2);
    *output++ = row.sampled;
    *output++ = row.runnable;
    *output++ = row.waiting;
    *output++ = row.portReceive;
    zorn26_write_ui_scalar(output, firstThreadWait, 2);
    zorn26_write_ui_scalar(output, row.waitHints, 8);
}

static inline void zorn26_write_ui_display_returns(uint8_t *output, const ZornUIDisplayReturns26 &row)
{
    zorn26_write_ui_scalar(output, row.swapEnd, 8);
    zorn26_write_ui_scalar(output, row.surfaceInit, 8);
    zorn26_write_ui_scalar(output, row.surfaceInitSizes, 8);
    zorn26_write_ui_scalar(output, row.surfaceCreate, 8);
    zorn26_write_ui_scalar(output, row.framebufferUnsupported, 8);
    zorn26_write_ui_scalar(output, row.backboardPid, 4);
}
#endif
