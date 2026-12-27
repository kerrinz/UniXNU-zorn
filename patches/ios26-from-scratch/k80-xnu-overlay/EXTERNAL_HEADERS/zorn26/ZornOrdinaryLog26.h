// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdint.h>
#include "ZornLogContextRecord26.h"
enum { ZornOrdinarySourceBytes26=2048 };
typedef struct ZornOrdinaryLog26 {
    uint32_t probes,pathErrors,matched,skipped,writes,copyErrors,contention,busy;
    uint32_t priority,truncated,length; int32_t firstError;
    uint64_t nativeBytes; uint8_t message[127];
    uint32_t historyLength,historyTruncated,redactions,deniedLines,partialLine,overflowLines;
    uint8_t history[ZornOrdinarySourceBytes26];
} ZornOrdinaryLog26;
#ifdef __cplusplus
extern "C" {
#endif
int zorn26_log_reserve(uint64_t);
void zorn26_log_path_result(uint64_t,int32_t,int);
void zorn26_log_skip(uint64_t);
void zorn26_log_commit(uint64_t,const uint8_t *,uint32_t,uint64_t,int32_t);
void zorn26_log_snapshot(ZornOrdinaryLog26 *);
#ifdef __cplusplus
}
#endif
