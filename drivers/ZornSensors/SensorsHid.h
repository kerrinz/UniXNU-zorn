/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/* Copyright (c) 2026, UniXNU contributors. All rights reserved. */
#pragma once
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
enum { SNS_ACCEL, SNS_GYRO, SNS_MAG, SNS_LIGHT, SNS_PROX, SNS_PRESSURE,
       SNS_HID_ORIENT, SNS_COMPASS, SNS_FUSION6, SNS_MOTION9, SNS_HID_KINDS };
#define SNS_MASK 0x3d7u
typedef struct {
    uint16_t page, usage;
    const char *product;               /* the device's Product: the personality matches it */
    uint32_t placement;                /* 0: not set */
} SnsHidKind;
const SnsHidKind *sns_hid_kind(unsigned kind);

/* The report descriptor of a kind (its length in *length). */
const uint8_t *sns_hid_descriptor(unsigned kind, uint32_t *length);
/* The IOKit personalities (an XML array, one dictionary per kind in mask) matching the original IOHIDEventDriver to our devices; the
 * length written (terminated), 0 when it did not fit. */
uint32_t sns_hid_personalities(uint32_t mask, char *out, uint32_t capacity);
uint32_t sns_hid_orient_report(int state, uint8_t out[2]);
#define SNS_HID_SPU_CLIENT 0x61736864u   /* 'ashd' */
#define SNS_HID_SPU_PLUGIN_TYPE "7ACF5332-1A35-4893-87CB-BA64E1887FAE"
#define SNS_HID_SPU_PLUGIN_PATH "AppleSPU.kext/PlugIns/AppleSPULib.plugin"
#ifdef __cplusplus
}
#endif
