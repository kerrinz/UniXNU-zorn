/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#ifndef ZORN_IRIS_FIRMWARE_IMAGE_H
#define ZORN_IRIS_FIRMWARE_IMAGE_H
#include "../firmware/QcomMdt.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Immutable flat MBN file and its checked load plan. The caller retains the
 * file storage and must not modify this object or its bytes after open.
 * Only public loading metadata is interpreted; loadable bytes stay opaque. */
typedef struct {
    QcomMdtImage mdt;
    const uint8_t *file;
    size_t file_bytes, metadata_bytes, region_bytes;
    uint64_t region_base, span;
    unsigned ready;
} IrisFirmwareImage;

/* No allocation, physical mapping, SCM operation or firmware execution. All
 * source/destination extents are preflighted before ready is set. Split files
 * need the existing QcomMdt joining API before use here. */
int iris_firmware_open(IrisFirmwareImage *image, const void *file, size_t file_bytes,
    uint64_t region_base, size_t region_bytes);
int iris_firmware_metadata(const IrisFirmwareImage *image, void *to, size_t capacity);

/* Run only when the actual owner holds exclusive CPU access to the whole
 * supplied region. The native owner orders PAS_INIT_IMAGE/MEM_SETUP before
 * this copy and cache publication/sealing/AUTH_AND_RESET after it. This function
 * cannot infer that ownership from an address. It never frees the reservation.
 * Zeroes the reservation, copies segments and leaves BSS/gaps zero. */
int iris_firmware_copy(const IrisFirmwareImage *image, void *region, size_t capacity);

#ifdef __cplusplus
}
#endif
#endif
