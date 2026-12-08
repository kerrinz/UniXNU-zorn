/* SPDX-License-Identifier: GPL-2.0-only */
/* SM8650 (Pineapple) GCC + VIDEO_CC clock, GDSC, and reset control for Iris VPU33. */
#ifndef SM8650_VIDEO_CC_H
#define SM8650_VIDEO_CC_H
#include <stdbool.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

#define SM8650_GCC_BASE 0x00100000ULL
#define SM8650_GCC_SIZE 0x00040000ULL
#define SM8650_VIDEO_CC_BASE 0x0aaf0000ULL
#define SM8650_VIDEO_CC_SIZE 0x00010000ULL

enum sm8650_video_cc_window { Sm8650VideoGcc = 0, Sm8650VideoCc = 1 };

struct sm8650_video_cc_io {
    void *context;
    uint32_t (*read)(void *context, enum sm8650_video_cc_window w, uint32_t offset);
    void (*write)(void *context, enum sm8650_video_cc_window w, uint32_t offset, uint32_t value);
    void (*delay_us)(void *context, unsigned us);
};

struct sm8650_video_cc_state {
    bool configured;
    bool ctrl_on;
    bool hw_on;
    uint32_t failed_step;
    uint32_t failed_value;
};

bool sm8650_video_cc_configure(const struct sm8650_video_cc_io *io, struct sm8650_video_cc_state *st, uint32_t mvs0_hz);
bool sm8650_video_cc_controller_on(const struct sm8650_video_cc_io *io, struct sm8650_video_cc_state *st);
bool sm8650_video_cc_hardware_on(const struct sm8650_video_cc_io *io, struct sm8650_video_cc_state *st);
bool sm8650_video_cc_hardware_mode(const struct sm8650_video_cc_io *io, struct sm8650_video_cc_state *st, bool enable);
void sm8650_video_cc_hardware_off(const struct sm8650_video_cc_io *io, struct sm8650_video_cc_state *st);
void sm8650_video_cc_controller_off(const struct sm8650_video_cc_io *io, struct sm8650_video_cc_state *st);
void sm8650_video_cc_reset_clocks(const struct sm8650_video_cc_io *io);
void sm8650_video_cc_assert_xo_reset(const struct sm8650_video_cc_io *io, bool asserted);

#ifdef __cplusplus
}
#endif
#endif
