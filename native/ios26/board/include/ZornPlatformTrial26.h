// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdbool.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
// These functions are the independent K80 platform-trial entry,not a grant
// producer for GPU/clock/SMMU/IRQ providers. Actual device execution remains
// separately authorized by an exact future fixed-runner scope.
bool zorn26_platform_trial_admit(void);
bool zorn26_platform_trial_start(void);
void zorn26_platform_terminal_init(uint64_t actual_deadline);
void zorn26_reset_prearmed_recovery(void) __attribute__((noreturn));
#ifdef __cplusplus
}
#endif
