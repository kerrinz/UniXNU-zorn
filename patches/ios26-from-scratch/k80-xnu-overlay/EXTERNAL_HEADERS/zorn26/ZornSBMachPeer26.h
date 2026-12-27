// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include "ZornSBUlockOwner26.h"

enum {
    ZornSBPeerNotApplicable26 = 0,
    ZornSBPeerReplyUnavailable26,
    ZornSBPeerNoPortLink26,
    ZornSBPeerWorkloopKnote26,
    ZornSBPeerWorkloopStash26,
    ZornSBPeerReceiveThreadLink26,
    ZornSBPeerDestinationUnbound26,
    ZornSBPeerKernel26,
    ZornSBPeerSameTask26,
    ZornSBPeerOtherUser26,
    ZornSBPeerKnownUser26,
    ZornSBPeerWaitChanged26,
    ZornSBPeerBootstrap26,
    ZornSBPeerIOKitConnection26,
    ZornSBPeerIOKitObject26,
    ZornSBPeerObservationBytes26 = 2,
};

#ifdef __cplusplus
extern "C" {
#endif
int32_t zorn26_ui_display_census_with_mach_peer(int32_t springboardPid,
    struct ZornThreadCensus26 *rows, uint32_t *firstThreadWait,
    uint64_t *springboardUlock, uint16_t *springboardOwner, uint16_t *springboardPeer);
#ifdef __cplusplus
}
#endif
