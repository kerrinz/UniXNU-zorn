// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
enum { ZORN_WCN_WIFI = 1, ZORN_WCN_BT = 2 };
int zorn_wcn_power_get(uint32_t owner_bit);
int zorn_wcn_power_put(uint32_t owner_bit);
uint32_t zorn_wcn_power_owners(void);
#ifdef __cplusplus
}
#endif
