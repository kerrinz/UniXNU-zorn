// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdint.h>
typedef struct ZornCorpseNotify26 {
    uint32_t identityBound, state, crashInfoPresent, triageState;
    int32_t triageResult, result;
} ZornCorpseNotify26;
#ifdef __cplusplus
extern "C" {
#endif
void zorn26_corpse_bind(uint64_t,uint64_t);
int zorn26_corpse_notify_begin(uint64_t,int);
void zorn26_corpse_triage_begin(uint64_t);
void zorn26_corpse_triage_end(uint64_t,int32_t);
void zorn26_corpse_notify_end(uint64_t,int32_t);
void zorn26_corpse_notify_snapshot(ZornCorpseNotify26 *);
#ifdef __cplusplus
}
#endif
