// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdint.h>
typedef struct ZornSBOutLog26 {uint32_t probes,writes,copyErrors,contention,busy,skipped,priority,truncated,length;uint64_t nativeBytes;uint32_t historyLength,historyTruncated,redactions,deniedLines,partialLine,overflowLines;uint8_t message[127];} ZornSBOutLog26;
typedef struct ZornSBOutMeta26 {uint32_t skip[4];int32_t lastIov;uint32_t firstState,firstReason;int32_t firstIov,firstType,firstError;int64_t firstAccepted;} ZornSBOutMeta26;
enum { ZornSBOutHistoryBytes26 = 1920 };
typedef struct ZornSBOut26 {uint32_t reservations,reservationDrops,nativeErrors[2],zeroReturns[2],vectorSkips[2],invalidAccept[2],gaps[2],multiIov[2];ZornSBOutLog26 channel[2];ZornSBOutMeta26 metadata[2];uint8_t history[ZornSBOutHistoryBytes26];} ZornSBOut26;

static inline uint32_t
zorn26_sbout_history_offset(const ZornSBOut26 *out, unsigned channel)
{
    uint32_t stdoutLength = out->channel[0].historyLength;
    return channel == 0 ? 0 : (stdoutLength < 256 ? stdoutLength : 256);
}

static inline uint32_t
zorn26_sbout_history_count(const ZornSBOut26 *out, unsigned channel)
{
    uint32_t capacity = channel == 0 ? 256 : ZornSBOutHistoryBytes26 - zorn26_sbout_history_offset(out, channel);
    uint32_t length = out->channel[channel].historyLength;
    return length < capacity ? length : capacity;
}
#ifdef __cplusplus
extern "C" {
#endif
uint32_t zorn26_pb_source_markers(void);
int zorn26_sbout_target_active(uint64_t);
int zorn26_sbout_reserve(uint64_t,int);
void zorn26_sbout_skip(uint64_t,int,uint32_t);
void zorn26_sbout_iov_seen(uint64_t,int,int32_t);
void zorn26_sbout_meta_end(uint64_t,int,uint32_t,int32_t,int32_t,int64_t,int32_t);
void zorn26_sbout_multi(uint64_t,int);
void zorn26_sbout_result(uint64_t,int,int,int64_t,int);
void zorn26_sbout_invalid(uint64_t,int);
void zorn26_sbout_commit(uint64_t,int,const uint8_t *,uint32_t,uint64_t,int32_t);
void zorn26_sbout_snapshot(ZornSBOut26 *);
#ifdef __cplusplus
}
#endif
