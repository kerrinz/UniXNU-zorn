// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdint.h>
// Only the ordinary kernel-owned EXIT_REASON_USER_DESC diagnostic string.
// Status:0 pending/unseen,1 no reason,2 no buffer,3 invalid begin,4 no desc,
// 5 item budget,6 invalid desc size,7 missing bounded NUL,8 text,9 filtered.
typedef struct ZornSBReason26 {uint32_t state,status,items,sourceBytes,length,redactions,clipped,sanitized;uint8_t text[191];} ZornSBReason26;
#ifdef __cplusplus
extern "C" {
#endif
int zorn26_sb_reason_begin(uint64_t);
void zorn26_sb_reason_finish(uint32_t,uint32_t,const uint8_t *,uint32_t);
void zorn26_sb_reason_snapshot(ZornSBReason26 *);
#ifdef __cplusplus
}
#endif
