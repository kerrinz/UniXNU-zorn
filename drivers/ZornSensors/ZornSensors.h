/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#pragma once
#include "QcomQrtr.h"
#ifdef __cplusplus
extern "C" {
#endif
enum { kSnsPort = 0x4015, kSnsService = 0x190 };
void zorn_sns_retry(void);
void zorn_rpc_register(void);
void zorn_rpc_start(uint8_t *dma, uint64_t dsp);
void zorn_sns_reset(QcomQrtr *router);
void zorn_sns_server(uint32_t node, uint32_t port, int added);
void zorn_sns_receive(uint32_t node, uint32_t port, const uint8_t *data, uint32_t length);
int zorn_hid27_report(unsigned kind, const uint8_t *bytes, unsigned length);
void zorn_hid27_reset_orientation(void);
extern volatile int32_t zorn_sns_stats[9];
#ifdef __cplusplus
}
#endif
