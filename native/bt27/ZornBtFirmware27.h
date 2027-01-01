/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#ifndef ZORN_BLUETOOTH_FIRMWARE_H
#define ZORN_BLUETOOTH_FIRMWARE_H
#include <stddef.h>
#include <stdint.h>
#define ZORN_BT_FIRMWARE_ROOT "/private/var/ngpu/bluetooth"
#ifdef __cplusplus
extern "C" {
#endif
int zorn_bt_firmware_read(const char *name, uint8_t **data, size_t *size);
void zorn_bt_firmware_release(uint8_t *data, size_t size);
#ifdef __cplusplus
}
#endif
#endif
