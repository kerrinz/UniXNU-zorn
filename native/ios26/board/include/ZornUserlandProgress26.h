// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
typedef struct {
    uint64_t entries,returns;
    uint32_t entered,returned;
    int32_t error;
    uint32_t exec_object,exec_phase;
    int32_t exec_result;
    uint32_t stock_main,exit_seen,exit_namespace;
    uint64_t exit_code;
    int32_t exit_status;
} ZornUserlandProgress26;
int zorn26_userland_progress_enabled(void);
void zorn26_userland_progress_enter(uint32_t);
void zorn26_userland_progress_return(uint32_t,int);
void zorn26_userland_progress_exec(uint32_t,int,int);
void zorn26_userland_progress_main(void);
void zorn26_userland_progress_exit(uint32_t,uint64_t,int);
int zorn26_userland_progress_snapshot(ZornUserlandProgress26 *);
#ifdef __cplusplus
}
#endif
