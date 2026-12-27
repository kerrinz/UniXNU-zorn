// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdint.h>
typedef struct ZornReporterFilePath26 {
    uint32_t op,flags,length;
    int32_t result,dirfd,copyStatus;
    uint8_t path[63];
} ZornReporterFilePath26;
typedef struct ZornReporterFiles26 {
    uint32_t calls[4],errors[4]; // readonly open,write/create open,mkdir,rename target
    uint32_t attempts,copyErrors,contention,busy,priority;
    ZornReporterFilePath26 firstWrite,candidate;
} ZornReporterFiles26;
#ifdef __cplusplus
extern "C" {
#endif
int zorn26_reporter_files_note(uint64_t,uint32_t,int32_t);
void zorn26_reporter_files_commit(uint64_t,uint32_t,int32_t,uint32_t,int32_t,int32_t,const uint8_t *,uint32_t);
void zorn26_reporter_files_snapshot(ZornReporterFiles26 *);
#ifdef __cplusplus
}
#endif
