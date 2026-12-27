// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdint.h>

enum {
    ZornSBUlockNoOwner26 = 0,
    ZornSBUlockSameTaskOwner26 = 1,
    ZornSBUlockOtherTaskOwner26 = 2,
    ZornSBUlockTimed26 = 4,
    ZornSBUlockObservationBytes26 = 6,
};

#ifdef __cplusplus
extern "C" {
#endif
struct ZornThreadCensus26;
uint64_t zorn26_sb_ulock_observation(uint64_t threadId);
int32_t zorn26_ui_display_census_with_ulock(int32_t springboardPid, struct ZornThreadCensus26 *rows,
                                         uint32_t *firstThreadWait, uint64_t *springboardUlock);
#ifdef __cplusplus
}
#endif
