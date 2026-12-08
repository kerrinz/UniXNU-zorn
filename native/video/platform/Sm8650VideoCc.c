/* SPDX-License-Identifier: GPL-2.0-only */
/* SM8650 (Pineapple) GCC + VIDEO_CC clock, Lucid OLE PLL0, MVS0/MVS0C GDSC, and reset sequences.
 * Offsets verified against videocc-pineapple.c, gcc-pineapple.c, and ZornVideoPllConfiguration.h. */
#include "Sm8650VideoCc.h"

#define GCC_VIDEO_AHB_CBCR     0x32004u
#define GCC_VIDEO_AXI0_CBCR    0x32018u

#define VIDEO_CC_PLL0_MODE     0x0000u
#define VIDEO_CC_PLL0_OPMODE   0x0004u
#define VIDEO_CC_PLL0_L_VAL    0x0010u
#define VIDEO_CC_PLL0_ALPHA    0x0014u
#define VIDEO_CC_PLL0_USER_CTL 0x0018u
#define VIDEO_CC_PLL0_USER_U   0x001cu
#define VIDEO_CC_PLL0_CFG_CTL  0x0020u
#define VIDEO_CC_PLL0_CFG_U    0x0024u
#define VIDEO_CC_PLL0_CFG_U1   0x0028u
#define VIDEO_CC_PLL0_TEST_CTL 0x002cu
#define VIDEO_CC_PLL0_TEST_U   0x0030u
#define VIDEO_CC_PLL0_TEST_U1  0x0034u
#define VIDEO_CC_PLL0_TEST_U2  0x0038u

#define VIDEO_CC_MVS0_CMD      0x8000u
#define VIDEO_CC_MVS0_CFG      0x8004u
#define VIDEO_CC_MVS0C_GDSCR   0x804cu
#define VIDEO_CC_MVS0C_CFG_GD  0x8050u
#define VIDEO_CC_MVS0C_CBCR    0x8064u
#define VIDEO_CC_MVS0_GDSCR    0x80a4u
#define VIDEO_CC_MVS0_CFG_GD   0x80a8u
#define VIDEO_CC_MVS0_CBCR     0x80b8u
#define VIDEO_CC_AHB_CBCR      0x80f4u
#define VIDEO_CC_XO_CBCR       0x8124u
#define VIDEO_CC_SLEEP_CBCR    0x8150u

#define CBCR_ENABLE            (1u << 0)
#define CBCR_HW_CTL            (1u << 1)
#define CBCR_ARES              (1u << 2)
#define CBCR_CLK_OFF           (1u << 31)

#define GDSCR_COLLAPSE         (1u << 0)
#define GDSCR_HW_CTRL          (1u << 1)
#define GDSCR_OVERRIDE         (1u << 2)
#define GDSCR_RETAIN           (1u << 11)
#define CFG_GDSCR_PWR_DOWN     (1u << 15)
#define CFG_GDSCR_PWR_UP       (1u << 16)

#define PLL_OUTCTRL            (1u << 0)
#define PLL_RESET_N            (1u << 2)
#define PLL_LOCK_DET           (1u << 31)

static uint32_t rd(const struct sm8650_video_cc_io *io, enum sm8650_video_cc_window w, uint32_t off)
{
    return io->read(io->context, w, off);
}

static void wr(const struct sm8650_video_cc_io *io, enum sm8650_video_cc_window w, uint32_t off, uint32_t val)
{
    io->write(io->context, w, off, val);
}

static void rmw(const struct sm8650_video_cc_io *io, enum sm8650_video_cc_window w, uint32_t off, uint32_t mask, uint32_t val)
{
    wr(io, w, off, (rd(io, w, off) & ~mask) | (val & mask));
}

static bool poll_eq(const struct sm8650_video_cc_io *io, enum sm8650_video_cc_window w, uint32_t off,
                    uint32_t mask, uint32_t want, unsigned step_us, unsigned timeout_us, uint32_t *last)
{
    for (unsigned waited = 0;; waited += step_us) {
        const uint32_t v = rd(io, w, off);
        if ((v & mask) == want) {
            if (last) *last = v;
            return true;
        }
        if (waited >= timeout_us) {
            if (last) *last = v;
            return false;
        }
        io->delay_us(io->context, step_us);
    }
}

static bool fail_step(struct sm8650_video_cc_state *st, uint32_t step, uint32_t val)
{
    st->failed_step = step;
    st->failed_value = val;
    return false;
}

static bool gdsc_enable(const struct sm8650_video_cc_io *io, struct sm8650_video_cc_state *st,
                        uint32_t gdscr, uint32_t step_base)
{
    rmw(io, Sm8650VideoCc, gdscr, GDSCR_HW_CTRL | GDSCR_OVERRIDE, 0);
    rmw(io, Sm8650VideoCc, gdscr, GDSCR_COLLAPSE, 0);
    (void)rd(io, Sm8650VideoCc, gdscr);
    io->delay_us(io->context, 1);
    uint32_t last = 0;
    if (!poll_eq(io, Sm8650VideoCc, gdscr + 4u, CFG_GDSCR_PWR_UP, CFG_GDSCR_PWR_UP, 10, 2000, &last))
        return fail_step(st, step_base, last);
    rmw(io, Sm8650VideoCc, gdscr, GDSCR_RETAIN, GDSCR_RETAIN);
    io->delay_us(io->context, 2);
    return true;
}

static void gdsc_disable(const struct sm8650_video_cc_io *io, uint32_t gdscr)
{
    rmw(io, Sm8650VideoCc, gdscr, GDSCR_HW_CTRL, 0);
    rmw(io, Sm8650VideoCc, gdscr, GDSCR_COLLAPSE, GDSCR_COLLAPSE);
    (void)rd(io, Sm8650VideoCc, gdscr);
    io->delay_us(io->context, 1);
    uint32_t last = 0;
    (void)poll_eq(io, Sm8650VideoCc, gdscr + 4u, CFG_GDSCR_PWR_DOWN, CFG_GDSCR_PWR_DOWN, 10, 2000, &last);
}

static bool configure_and_enable_pll0(const struct sm8650_video_cc_io *io, struct sm8650_video_cc_state *st, uint32_t mvs0_hz)
{
    /* Enable GCC video AHB clock so VIDEO_CC register writes complete cleanly. */
    rmw(io, Sm8650VideoGcc, GCC_VIDEO_AHB_CBCR, CBCR_ENABLE, CBCR_ENABLE);
    io->delay_us(io->context, 2);

    /* Keep interface/XO/SLEEP controller clocks on across runtime transitions. */
    rmw(io, Sm8650VideoCc, VIDEO_CC_AHB_CBCR, CBCR_ENABLE, CBCR_ENABLE);
    rmw(io, Sm8650VideoCc, VIDEO_CC_XO_CBCR, CBCR_ENABLE, CBCR_ENABLE);
    rmw(io, Sm8650VideoCc, VIDEO_CC_SLEEP_CBCR, CBCR_ENABLE, CBCR_ENABLE);

    /* Target rate: L = hz / 19.2 MHz, alpha = round((rem / 19.2 MHz) * 65536). */
    const uint64_t xo = 19200000ULL;
    const uint32_t target_l = mvs0_hz ? (uint32_t)(mvs0_hz / xo) : 0x4bu;
    const uint32_t target_alpha = mvs0_hz ? (uint32_t)(((uint64_t)(mvs0_hz % xo) * 65536ULL + xo / 2u) / xo) : 0u;

    const uint32_t cur_mode = rd(io, Sm8650VideoCc, VIDEO_CC_PLL0_MODE);
    const uint32_t cur_opmode = rd(io, Sm8650VideoCc, VIDEO_CC_PLL0_OPMODE);
    const uint32_t cur_l = rd(io, Sm8650VideoCc, VIDEO_CC_PLL0_L_VAL) & 0xffffu;
    const uint32_t cur_alpha = rd(io, Sm8650VideoCc, VIDEO_CC_PLL0_ALPHA) & 0xffffu;

    if (!((cur_mode & PLL_OUTCTRL) && (cur_opmode & 1u) && (cur_mode & PLL_LOCK_DET) &&
          cur_l == target_l && cur_alpha == target_alpha)) {
        /* If PLL0 is currently running at a different rate, put it in standby before reprogramming. */
        rmw(io, Sm8650VideoCc, VIDEO_CC_PLL0_MODE, PLL_OUTCTRL, 0);
        wr(io, Sm8650VideoCc, VIDEO_CC_PLL0_OPMODE, 0);
        io->delay_us(io->context, 2);

        rmw(io, Sm8650VideoCc, VIDEO_CC_PLL0_USER_CTL, 7u, 7u);
        rmw(io, Sm8650VideoCc, VIDEO_CC_PLL0_L_VAL, 0xffffu, target_l);
        rmw(io, Sm8650VideoCc, VIDEO_CC_PLL0_L_VAL, 0x00ff0000u, 0x44u << 16u);
        rmw(io, Sm8650VideoCc, VIDEO_CC_PLL0_L_VAL, 0xff000000u, 0x44u << 24u);
        wr(io, Sm8650VideoCc, VIDEO_CC_PLL0_ALPHA, target_alpha);
        wr(io, Sm8650VideoCc, VIDEO_CC_PLL0_USER_U, 0x00000005u);
        wr(io, Sm8650VideoCc, VIDEO_CC_PLL0_CFG_CTL, 0x20485699u);
        wr(io, Sm8650VideoCc, VIDEO_CC_PLL0_CFG_U, 0x00182261u);
        wr(io, Sm8650VideoCc, VIDEO_CC_PLL0_CFG_U1, 0x82aa299cu);
        wr(io, Sm8650VideoCc, VIDEO_CC_PLL0_TEST_CTL, 0u);
        wr(io, Sm8650VideoCc, VIDEO_CC_PLL0_TEST_U, 0x00000003u);
        wr(io, Sm8650VideoCc, VIDEO_CC_PLL0_TEST_U1, 0x00009000u);
        wr(io, Sm8650VideoCc, VIDEO_CC_PLL0_TEST_U2, 0x00000034u);

        rmw(io, Sm8650VideoCc, VIDEO_CC_PLL0_MODE, PLL_RESET_N, PLL_RESET_N);
        io->delay_us(io->context, 1);
        wr(io, Sm8650VideoCc, VIDEO_CC_PLL0_OPMODE, 1u);
        io->delay_us(io->context, 5);
        uint32_t last = 0;
        if (!poll_eq(io, Sm8650VideoCc, VIDEO_CC_PLL0_MODE, PLL_LOCK_DET, PLL_LOCK_DET, 10, 2000, &last))
            return fail_step(st, 1u, last);
        rmw(io, Sm8650VideoCc, VIDEO_CC_PLL0_USER_CTL, 1u, 1u);
        io->delay_us(io->context, 1);
        rmw(io, Sm8650VideoCc, VIDEO_CC_PLL0_MODE, PLL_OUTCTRL, PLL_OUTCTRL);
    }

    /* Switch video_cc_mvs0_clk_src to PLL0 (src=1, div=1, HW_CLK_CTRL_MODE). */
    wr(io, Sm8650VideoCc, VIDEO_CC_MVS0_CFG, (1u << 20) | (1u << 8) | 1u);
    rmw(io, Sm8650VideoCc, VIDEO_CC_MVS0_CMD, 1u, 1u);
    uint32_t last = 0;
    if (!poll_eq(io, Sm8650VideoCc, VIDEO_CC_MVS0_CMD, 1u, 0u, 10, 2000, &last))
        return fail_step(st, 2u, last);
    return true;
}

bool sm8650_video_cc_configure(const struct sm8650_video_cc_io *io, struct sm8650_video_cc_state *st, uint32_t mvs0_hz)
{
    if (!io || !st) return false;
    if (!configure_and_enable_pll0(io, st, mvs0_hz)) return false;
    st->configured = true;
    return true;
}

bool sm8650_video_cc_controller_on(const struct sm8650_video_cc_io *io, struct sm8650_video_cc_state *st)
{
    if (!io || !st) return false;
    if (!gdsc_enable(io, st, VIDEO_CC_MVS0C_GDSCR, 3u)) return false;

    /* Reset pulse on GCC_VIDEO_AXI0_CLK_ARES + VIDEO_CC_MVS0C_CLK_ARES (IrisClockProbeOwner26 sequence). */
    rmw(io, Sm8650VideoGcc, GCC_VIDEO_AXI0_CBCR, CBCR_ARES, CBCR_ARES);
    rmw(io, Sm8650VideoCc, VIDEO_CC_MVS0C_CBCR, CBCR_ARES, CBCR_ARES);
    io->delay_us(io->context, 100);
    rmw(io, Sm8650VideoGcc, GCC_VIDEO_AXI0_CBCR, CBCR_ARES, 0);
    rmw(io, Sm8650VideoCc, VIDEO_CC_MVS0C_CBCR, CBCR_ARES, 0);

    rmw(io, Sm8650VideoGcc, GCC_VIDEO_AXI0_CBCR, CBCR_ENABLE, CBCR_ENABLE);
    io->delay_us(io->context, 5);

    rmw(io, Sm8650VideoCc, VIDEO_CC_MVS0C_CBCR, CBCR_ENABLE, CBCR_ENABLE);
    uint32_t last = 0;
    if (!poll_eq(io, Sm8650VideoCc, VIDEO_CC_MVS0C_CBCR, CBCR_CLK_OFF, 0u, 10, 2000, &last))
        return fail_step(st, 4u, last);
    st->ctrl_on = true;
    return true;
}

bool sm8650_video_cc_hardware_on(const struct sm8650_video_cc_io *io, struct sm8650_video_cc_state *st)
{
    if (!io || !st) return false;
    if (!gdsc_enable(io, st, VIDEO_CC_MVS0_GDSCR, 5u)) return false;
    rmw(io, Sm8650VideoCc, VIDEO_CC_MVS0_CBCR, CBCR_ENABLE, CBCR_ENABLE);
    uint32_t last = 0;
    if (!poll_eq(io, Sm8650VideoCc, VIDEO_CC_MVS0_CBCR, CBCR_CLK_OFF, 0u, 10, 2000, &last))
        return fail_step(st, 6u, last);
    st->hw_on = true;
    return true;
}

bool sm8650_video_cc_hardware_mode(const struct sm8650_video_cc_io *io, struct sm8650_video_cc_state *st, bool enable)
{
    if (!io || !st) return false;
    rmw(io, Sm8650VideoCc, VIDEO_CC_MVS0_GDSCR, GDSCR_HW_CTRL, enable ? GDSCR_HW_CTRL : 0);
    (void)rd(io, Sm8650VideoCc, VIDEO_CC_MVS0_GDSCR);
    io->delay_us(io->context, 1);
    if (!enable && st->hw_on) {
        uint32_t last = 0;
        if (!poll_eq(io, Sm8650VideoCc, VIDEO_CC_MVS0_CFG_GD, CFG_GDSCR_PWR_UP, CFG_GDSCR_PWR_UP, 10, 2000, &last))
            return fail_step(st, 7u, last);
    }
    return true;
}

void sm8650_video_cc_hardware_off(const struct sm8650_video_cc_io *io, struct sm8650_video_cc_state *st)
{
    if (!io || !st) return;
    rmw(io, Sm8650VideoCc, VIDEO_CC_MVS0_CBCR, CBCR_ENABLE, 0);
    io->delay_us(io->context, 2);
    gdsc_disable(io, VIDEO_CC_MVS0_GDSCR);
    st->hw_on = false;
}

void sm8650_video_cc_controller_off(const struct sm8650_video_cc_io *io, struct sm8650_video_cc_state *st)
{
    if (!io || !st) return;
    rmw(io, Sm8650VideoCc, VIDEO_CC_MVS0C_CBCR, CBCR_ENABLE, 0);
    io->delay_us(io->context, 2);
    gdsc_disable(io, VIDEO_CC_MVS0C_GDSCR);
    rmw(io, Sm8650VideoGcc, GCC_VIDEO_AXI0_CBCR, CBCR_ENABLE, 0);
    st->ctrl_on = false;
}

void sm8650_video_cc_reset_clocks(const struct sm8650_video_cc_io *io)
{
    if (!io) return;
    /* sm8650_clk_reset_table: {"bus" (GCC_VIDEO_AXI0_CLK_ARES), "core" (VIDEO_CC_MVS0C_CLK_ARES)}. */
    rmw(io, Sm8650VideoGcc, GCC_VIDEO_AXI0_CBCR, CBCR_ARES, CBCR_ARES);
    rmw(io, Sm8650VideoCc, VIDEO_CC_MVS0C_CBCR, CBCR_ARES, CBCR_ARES);
    io->delay_us(io->context, 100);
    rmw(io, Sm8650VideoGcc, GCC_VIDEO_AXI0_CBCR, CBCR_ARES, 0);
    rmw(io, Sm8650VideoCc, VIDEO_CC_MVS0C_CBCR, CBCR_ARES, 0);
}

void sm8650_video_cc_assert_xo_reset(const struct sm8650_video_cc_io *io, bool asserted)
{
    if (!io) return;
    rmw(io, Sm8650VideoCc, VIDEO_CC_XO_CBCR, CBCR_ARES, asserted ? CBCR_ARES : 0);
}
