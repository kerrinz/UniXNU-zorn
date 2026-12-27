// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include "ZornSBUlock26.h"

enum {
    ZornSBOwnerNotApplicable26 = 0,
    ZornSBOwnerNotInTask26,
    ZornSBOwnerCensusClipped26,
    ZornSBOwnerTerminated26,
    ZornSBOwnerRunningOrRunnable26,
    ZornSBOwnerWaiting26,
    ZornSBOwnerOtherState26,
    ZornSBOwnerWaitChanged26,
    ZornSBOwnerSyncReceive26 = 0x80,
    ZornSBOwnerObservationBytes26 = 2,
};

#ifdef __cplusplus
extern "C" {
#endif
uint64_t zorn26_sb_ulock_with_owner(uint64_t threadId, uint64_t *ownerThreadId);
int32_t zorn26_ui_display_census_with_lock_owner(int32_t springboardPid,
    struct ZornThreadCensus26 *rows, uint32_t *firstThreadWait,
    uint64_t *springboardUlock, uint16_t *springboardOwner);
#ifdef __cplusplus
}
#endif
