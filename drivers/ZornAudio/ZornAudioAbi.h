/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/* Shared ABI between ZornAudio kernel IOService (ZornAudioService.cpp / ZornAudioProbe26.cpp)
 * and the CoreAudio HAL AudioServerPlugIn (ZornAudioPlugIn.c) on Redmi K80 (SM8650-AB). */
#ifndef ZORN_AUDIO_ABI_H
#define ZORN_AUDIO_ABI_H
#include <stdint.h>

#define ZORN_AUDIO_CLASS "ZornAudio"
#define ZORN_AUDIO_MAGIC 0x5A4F4155u        /* 'ZOAU' */
#define ZORN_AUDIO_VERSION 1u
#define ZORN_AUDIO_RATE 48000u
#define ZORN_AUDIO_OUT_CHANNELS 2u
#define ZORN_AUDIO_PERIOD_FRAMES 480u       /* 10 ms at 48 kHz */
#define ZORN_AUDIO_RING_FRAMES 65536u       /* ~1.37 s stereo int16 ring */

/* Hard safety ceiling: <= 30% full scale (9830 / 32767 = 30.00%, -10.46 dB). */
#define ZORN_AUDIO_MAX_SAMPLE_S16 9830

/* Hard earpiece safety ceiling: <= 30% full scale (9830 / 32767 = 30.00%, -10.46 dB). */
#define ZORN_AUDIO_MAX_RECEIVER_S16 9830

enum {
    ZornAudioMemoryControl = 0,
    ZornAudioMemoryOutput = 1,
};

enum {
    ZornAudioStartOutput = 0,
    ZornAudioStopOutput = 1,
    ZornAudioStartReceiver = 2,
    ZornAudioStopReceiver = 3,
    ZornAudioSetHostClock = 4,
};

enum {
    ZornAudioOutputRunning = 1u << 0,
    ZornAudioReceiverActive = 1u << 1,
    ZornAudioOutputReady = 1u << 2,
};

typedef struct {
    uint32_t magic, version;
    uint32_t rate, out_channels, period_frames, ring_frames, lead_frames;
    volatile uint32_t state;                /* ZornAudioOutput* bits */
    uint64_t ticks_per_frame_q32;           /* host ticks per frame, 32.32 fixed point */
    volatile uint64_t out_anchor_host;
    volatile uint64_t out_frames;           /* frames consumed by DSP so far */
    volatile uint32_t out_late;             /* periods taken without fresh data */
    volatile uint32_t out_seq;              /* odd while updating anchor */
    volatile uint64_t out_written;          /* sample time after last HAL write */
    volatile uint64_t out_written_host;     /* host time of last HAL write */
    volatile uint32_t out_holes;
} ZornAudioControl;

#define ZORN_AUDIO_DIAG_OFFSET 2048u
#define ZORN_AUDIO_DIAG_SLOTS 32u

typedef struct {
    volatile uint32_t count, loads;
    volatile uint32_t selector[ZORN_AUDIO_DIAG_SLOTS], where[ZORN_AUDIO_DIAG_SLOTS];
    volatile uint32_t volume_milli, volume_sets;
    volatile uint32_t mix_peak;
    volatile int32_t ahead_min, ahead_max;
    volatile uint32_t io_frames, writes;
    volatile uint32_t overlaps, overlap_max;
    volatile uint32_t frames_total, gaps, gap_frames;
    volatile uint32_t interval[6];
    volatile uint64_t last_end, last_host;
    volatile int32_t skew_min, skew_max;
    volatile uint32_t host_clock;
    volatile int32_t host_clock_result;
} ZornAudioDiag;

#endif
