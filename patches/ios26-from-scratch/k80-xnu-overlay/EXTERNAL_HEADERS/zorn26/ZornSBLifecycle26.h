// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdint.h>
typedef struct ZornSBLifecycle26 {
    uint32_t attempts; int32_t pid;
    uint32_t activationState; int32_t activationResult;
    uint32_t spawnState; int32_t spawnResult;
    uint32_t exitState; int32_t exitStatus;
    uint32_t exitNamespace; uint64_t exitCode;
} ZornSBLifecycle26;
typedef struct ZornSBStderr26 {
    uint32_t attempts, captured, copyErrors, contention;
    uint64_t nativeBytes;
    uint32_t length, busy;
    uint8_t tail[48];
} ZornSBStderr26;
#ifdef __cplusplus
extern "C" {
#endif
int zorn26_pb_begin(const char *, int32_t, uint64_t);
void zorn26_pb_activation_end(uint64_t, int32_t);
void zorn26_pb_spawn_end(uint64_t, int32_t);
void zorn26_pb_exit(uint64_t, int32_t, uint32_t, uint64_t);
void zorn26_pb_snapshot(ZornSBLifecycle26 *);
int zorn26_sb_begin(const char *,int32_t,uint64_t);
void zorn26_sb_activation_end(uint64_t,int32_t);
void zorn26_sb_spawn_end(uint64_t,int32_t);
void zorn26_sb_exit(uint64_t,int32_t,uint32_t,uint64_t);
void zorn26_sb_snapshot(ZornSBLifecycle26 *);
int zorn26_sb_stderr_reserve(uint64_t);
void zorn26_sb_stderr_commit(uint64_t,const uint8_t *,uint32_t,uint64_t,int);
void zorn26_sb_stderr_snapshot(ZornSBStderr26 *);
#ifdef __cplusplus
}
#endif
