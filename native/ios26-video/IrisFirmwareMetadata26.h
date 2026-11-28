/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#ifndef IRIS_FIRMWARE_METADATA26_H
#define IRIS_FIRMWARE_METADATA26_H
#include "NativeAdrenoMemory.h"
#include "../video/IrisFirmwareImage.h"

/* Reuses the linked iOS26 native allocator, not the legacy 4K backend.
 * Caller owns a fresh memory object and serializes all access. On success it
 * holds one device reference BEFORE returning the physical metadata address.
 * The PAS owner must retain it through INIT_IMAGE; a returned/failed SMC alone
 * is not proof of quiescence. Use the existing memory lifecycle only after
 * establishing the corresponding real completion condition.
 * On error PA stays zero. Caller retains memory and releases it if permitted
 * by the native backend (quarantined/uncertain allocations remain held).
 * This prepares metadata only; it does not call SCM or map a carveout. */
IOReturn IrisPrepareFirmwareMetadata26(const IrisFirmwareImage &image,
    NativeAdrenoMemory &memory, unsigned physical_bits, uint64_t &physical);
#endif
