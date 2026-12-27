// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdint.h>
typedef struct ZornOSAnalytics26 {int32_t pid;uint32_t activationState;int32_t activationResult;uint32_t exitState;int32_t exitStatus;uint32_t attempts;} ZornOSAnalytics26;
#ifdef __cplusplus
extern "C" {
#endif
void zorn26_osanalytics_begin(const char *,int32_t,uint64_t);
void zorn26_osanalytics_activation_end(uint64_t,int32_t);
void zorn26_osanalytics_exit(uint64_t,int32_t);
void zorn26_osanalytics_snapshot(ZornOSAnalytics26 *);
#ifdef __cplusplus
}
#endif
