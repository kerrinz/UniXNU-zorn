// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdint.h>
typedef struct ZornCrashDelivery26 {
    uint32_t prepareState; uint64_t reasonFlags; uint32_t corpseSource, currentProcess;
    uint32_t notifyState; int32_t notifyResult; uint32_t corpseRequested;
    uint32_t markState; int32_t markResult;
} ZornCrashDelivery26;
typedef struct ZornReporter26 {
    uint32_t attempts; int32_t pid; uint32_t activationState; int32_t activationResult;
    uint32_t exitState; int32_t exitStatus;
    uint32_t writes, nativeErrors, copyErrors, contention, busy, length;
    int32_t firstWriteError; uint64_t nativeBytes; uint8_t tail[64];
} ZornReporter26;
#ifdef __cplusplus
extern "C" {
#endif
void zorn26_delivery_prepare(uint64_t,uint64_t,uint32_t,uint32_t);
void zorn26_delivery_notify_begin(uint64_t);
void zorn26_delivery_notify_end(uint64_t,int32_t,uint32_t);
void zorn26_delivery_mark_begin(uint64_t);
void zorn26_delivery_mark_end(uint64_t,int32_t);
void zorn26_delivery_snapshot(ZornCrashDelivery26 *);
void zorn26_reporter_begin(const char *,int32_t,uint64_t);
void zorn26_reporter_activation_end(uint64_t,int32_t);
void zorn26_reporter_exit(uint64_t,int32_t);
int zorn26_reporter_write_reserve(uint64_t);
void zorn26_reporter_write_commit(uint64_t,int32_t,const uint8_t *,uint32_t,uint64_t,int32_t);
void zorn26_reporter_snapshot(ZornReporter26 *);
#ifdef __cplusplus
}
#endif
