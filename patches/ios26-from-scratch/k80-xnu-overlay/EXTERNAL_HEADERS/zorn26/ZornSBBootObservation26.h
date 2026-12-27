// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdint.h>

#define ZORN_SB_BOOTARG_READ_LIMIT26 8u
#define ZORN_SB_STDERR_PROBE_BYTES26 96u
#define ZORN_SB_WALLPAPER_OPTION26 "sb_wallpaper=0"

enum {
    ZornSBBootArgsReplyWithOption26 = 1u << 0,
    ZornSBBootArgsReplyWithoutOption26 = 1u << 1,
    ZornSBBootArgsReplyLengthUnconfirmed26 = 1u << 2,
    ZornSBBootArgsError26 = 1u << 3,
};

typedef struct ZornSBBootObservation26 {
    uint32_t reads;
    uint32_t readFlags;
    int32_t firstReadError;
    uint32_t moreReads;
    uint32_t markerBits;
} ZornSBBootObservation26;

#ifdef __cplusplus
extern "C" {
#endif
int zorn26_sb_boot_target_active(uint64_t);
void zorn26_sb_bootargs_observe(uint64_t, int32_t, uint32_t);
void zorn26_sb_boot_observation(ZornSBBootObservation26 *);
#ifdef __cplusplus
}
#endif
