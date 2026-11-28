/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#ifndef ZORN_IRIS_RESOURCES_H
#define ZORN_IRIS_RESOURCES_H
#include <stdint.h>

/* 92988a43 Recovery-selected FDT, SHA-256
 * 98a54d307507fa9e18705946238b129c31b81b8bee4344c60a310c58a192a77a.
 * These constants describe resources, not ownership or permission to map them.
 * qcom,sm8650-vidc-v2 / qcom,pineapple-videocc-v2. */
#define ZORN_IRIS_FIRMWARE_BASE UINT64_C(0x9bb00000)
#define ZORN_IRIS_FIRMWARE_BYTES UINT64_C(0x800000)
#define ZORN_IRIS_REG_BASE UINT64_C(0x0aa00000)
#define ZORN_IRIS_REG_BYTES UINT64_C(0x000f0000)
#define ZORN_IRIS_VIDEOCC_BASE UINT64_C(0x0aaf0000)
#define ZORN_IRIS_VIDEOCC_BYTES UINT64_C(0x00010000)
/* Relative VIDEOCC offsets. Both domains use CFG_GDSCR at control+4. */
#define ZORN_IRIS_MVS0C_GDSCR 0x804cu
#define ZORN_IRIS_MVS0_GDSCR 0x80a4u
#define ZORN_IRIS_GIC_SPI 174u
#define ZORN_IRIS_NS_SID 0x1940u
#define ZORN_IRIS_PIXEL_SID 0x1947u
#define ZORN_IRIS_NS_IOVA_BASE UINT64_C(0x25800000)
#define ZORN_IRIS_NS_IOVA_BYTES UINT64_C(0xba800000)
#define ZORN_IRIS_PIXEL_IOVA_BASE UINT64_C(0x00100000)
#define ZORN_IRIS_PIXEL_IOVA_BYTES UINT64_C(0xdff00000)
/* Linux Iris SM8650 PAS identity and TZ video configuration, pin4dce97c6.
 * Boundaries agree with this K80 FDT's nonsecure/secure-nonpixel pools. */
#define ZORN_IRIS_PAS_ID 9u
#define ZORN_IRIS_CP_START 0u
#define ZORN_IRIS_CP_BYTES 0x25800000u
#define ZORN_IRIS_CP_NONPIXEL_START 0x01000000u
#define ZORN_IRIS_CP_NONPIXEL_BYTES 0x24800000u
#endif
