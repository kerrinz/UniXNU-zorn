// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdint.h>
typedef struct ZornOSFilePath26 {int32_t pid;uint32_t op;int32_t result;uint32_t flags;int32_t dirfd,copyStatus;uint32_t length;uint8_t path[127];} ZornOSFilePath26;
typedef struct ZornOSFiles26 {uint32_t calls[4],errors[4];uint32_t attempts,copyErrors,contention,busy,tracked,registryDrops,reservationDrops,priority,registryBusy;int32_t pids[4];uint32_t active[4];ZornOSFilePath26 firstWrite,candidate;} ZornOSFiles26;
#ifdef __cplusplus
extern "C" {
#endif
void zorn26_osfiles_exec_begin(const char *,int32_t,uint64_t);
void zorn26_osfiles_exec_end(uint64_t,int32_t);
void zorn26_osfiles_exit(uint64_t);
uint32_t zorn26_osfiles_note(uint64_t,uint32_t,int32_t);
void zorn26_osfiles_commit(uint64_t,uint32_t,uint32_t,int32_t,uint32_t,int32_t,int32_t,const uint8_t *,uint32_t);
void zorn26_osfiles_snapshot(ZornOSFiles26 *);
#ifdef __cplusplus
}
#endif
