// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdint.h>
#include <stddef.h>
#define ZORN_CRASH_SYSCTL26 "kern.zorn26_crash_report"
#define ZORN_CRASH_RUN_ID26 {0xcc,0xe9,0x6d,0x56,0x63,0xb,0x4b,0x6,0x80,0xfe,0x31,0x84,0x51,0x2,0xc7,0x30}
enum { ZornCrashNotStarted26=0, ZornCrashPolling26=1, ZornCrashFound26=2,
       ZornCrashTimeout26=3, ZornCrashError26=4 };
enum { ZornCrashASI26=1, ZornCrashTermination26=2, ZornCrashException26=4,
       ZornCrashTruncated26=8, ZornCrashBudget26=16 };
typedef struct ZornCrashReport26 {
    uint32_t version, state;
    int32_t targetPid;
    uint32_t flags;
    uint64_t targetIdentity;
    uint8_t runId[16];
    uint32_t polls, files, parseErrors;
    int32_t lastError, reportPid;
    uint32_t messageLength;
    char message[128];
} ZornCrashReport26;
#if defined(__cplusplus)
static_assert(sizeof(ZornCrashReport26)==192 && offsetof(ZornCrashReport26,message)==64,"crash diagnostic ABI");
extern "C" {
#else
_Static_assert(sizeof(ZornCrashReport26)==192 && offsetof(ZornCrashReport26,message)==64,"crash diagnostic ABI");
#endif
void zorn26_crash_helper_begin(const char *,uint64_t);
int zorn26_crash_snapshot(ZornCrashReport26 *);
int zorn26_crash_submit(uint64_t,const ZornCrashReport26 *);
#if defined(__cplusplus)
}
#endif
