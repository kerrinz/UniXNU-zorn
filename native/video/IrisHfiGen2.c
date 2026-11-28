// SPDX-License-Identifier: GPL-2.0-only
/* Copyright (c) 2022-2024 Qualcomm Innovation Center, Inc. All rights reserved.
 * Linux iris_hfi_gen2_packet.c and iris_hfi_gen2_response.c port.
 */
#include "IrisHfiGen2.h"

_Static_assert(sizeof(struct iris_hfi_gen2_header) == 32, "Gen2 header ABI");
_Static_assert(sizeof(struct iris_hfi_gen2_packet) == 32, "Gen2 packet ABI");
_Static_assert(offsetof(struct iris_hfi_gen2_header, num_packets) == 28, "Gen2 count ABI");
_Static_assert(offsetof(struct iris_hfi_gen2_packet, packet_id) == 20, "Gen2 ID ABI");
#if __BYTE_ORDER__ != __ORDER_LITTLE_ENDIAN__
#error Iris Gen2 shared-memory ABI requires a little-endian host
#endif

static int storage_valid(const void *buffer, size_t bytes)
{
    return buffer && !((uintptr_t)buffer % 4) && bytes &&
        (uintptr_t)buffer <= UINTPTR_MAX - bytes;
}

static void clear(void *buffer, size_t bytes)
{
    uint8_t *p = buffer;
    for (size_t i = 0; i < bytes; ++i) p[i] = 0;
}

static void header_init(struct iris_hfi_gen2_header *header, uint32_t id)
{
    clear(header, sizeof(*header));
    header->size = sizeof(*header);
    header->header_id = id;
}

/* Only called after the public builder preflights the complete output span. */
static void append(struct iris_hfi_gen2_header *header, uint32_t type,
    uint32_t flags, uint32_t id, const uint32_t *payload)
{
    struct iris_hfi_gen2_packet *packet = (void *)((uint8_t *)header + header->size);
    const uint32_t bytes = sizeof(*packet) + (payload ? sizeof(*payload) : 0);
    clear(packet, bytes);
    packet->size = bytes;
    packet->type = type;
    packet->flags = flags;
    packet->payload_info = payload ? IRIS_GEN2_PAYLOAD_U32 : IRIS_GEN2_PAYLOAD_NONE;
    packet->packet_id = id;
    if (payload) *(uint32_t *)(packet + 1) = *payload;
    header->num_packets++;
    header->size += bytes;
}

enum iris_hfi_result iris_hfi_gen2_init(void *buffer, size_t capacity,
    uint32_t header_id, uint32_t first_id, const struct iris_hfi_gen2_ubwc *ubwc)
{
    if (!storage_valid(buffer, capacity) || !storage_valid(ubwc, sizeof(*ubwc)))
        return IRIS_HFI_INVALID;
    /* Snapshot before modifying output, even if configuration shares storage. */
    const struct iris_hfi_gen2_ubwc cfg = *ubwc;
    if (cfg.enabled > 1 || (cfg.enabled &&
        ((cfg.max_channels != 4 && cfg.max_channels != 8) ||
         (cfg.min_access_length != 32 && cfg.min_access_length != 64) ||
         cfg.swizzle_mask > 7 || cfg.bank_spreading > 1))) return IRIS_HFI_INVALID;
    const uint32_t count = cfg.enabled ? 8 : 1;
    if (first_id > UINT32_MAX - (count - 1)) return IRIS_HFI_INVALID;
    if (capacity < sizeof(struct iris_hfi_gen2_header) + count * 36)
        return IRIS_HFI_OUTPUT_SMALL;
    struct iris_hfi_gen2_header *header = buffer;
    header_init(header, header_id);
    const uint32_t architecture = 1; /* HFI_VIDEO_ARCH_LX */
    append(header, IRIS_GEN2_CMD_INIT,
        IRIS_GEN2_HOST_INTERRUPT | IRIS_GEN2_HOST_RESPONSE | IRIS_GEN2_HOST_NON_DISCARDABLE,
        first_id++, &architecture);
    if (!cfg.enabled) return IRIS_HFI_OK;
    const uint32_t values[7] = {cfg.max_channels, cfg.min_access_length, cfg.highest_bank_bit,
        !!(cfg.swizzle_mask & 1), !!(cfg.swizzle_mask & 2), !!(cfg.swizzle_mask & 4), cfg.bank_spreading};
    for (unsigned i = 0; i < 7; ++i)
        append(header, IRIS_GEN2_PROP_UBWC_MAX_CHANNELS + i, 0, first_id + i, &values[i]);
    return IRIS_HFI_OK;
}

enum iris_hfi_result iris_hfi_gen2_image_version(void *buffer, size_t capacity,
    uint32_t header_id, uint32_t packet_id)
{
    if (!storage_valid(buffer, capacity)) return IRIS_HFI_INVALID;
    if (capacity < sizeof(struct iris_hfi_gen2_header) + sizeof(struct iris_hfi_gen2_packet))
        return IRIS_HFI_OUTPUT_SMALL;
    struct iris_hfi_gen2_header *header = buffer;
    header_init(header, header_id);
    append(header, IRIS_GEN2_PROP_IMAGE_VERSION,
        IRIS_GEN2_HOST_INTERRUPT | IRIS_GEN2_HOST_RESPONSE | IRIS_GEN2_HOST_GET_PROPERTY,
        packet_id, 0);
    return IRIS_HFI_OK;
}

enum iris_hfi_result iris_hfi_gen2_validate(const void *buffer, size_t bytes)
{
    if (!storage_valid(buffer, bytes) || bytes % 4 ||
        bytes < sizeof(struct iris_hfi_gen2_header) + sizeof(struct iris_hfi_gen2_packet) ||
        bytes > IRIS_HFI_CORE_PACKET_BYTES) return IRIS_HFI_INVALID;
    const struct iris_hfi_gen2_header *header = buffer;
    if (header->size != bytes || !header->num_packets ||
        header->num_packets > (bytes - sizeof(*header)) / sizeof(struct iris_hfi_gen2_packet))
        return IRIS_HFI_CORRUPT;
    size_t offset = sizeof(*header);
    for (uint32_t i = 0; i < header->num_packets; ++i) {
        if (bytes - offset < sizeof(struct iris_hfi_gen2_packet)) return IRIS_HFI_CORRUPT;
        const struct iris_hfi_gen2_packet *packet = (const void *)((const uint8_t *)buffer + offset);
        if (packet->size < sizeof(*packet) || packet->size % 4 || packet->size > bytes - offset)
            return IRIS_HFI_CORRUPT;
        uint32_t minimum = 0;
        switch (packet->payload_info) {
        case 1: case 2: case 8: case 9: case 10: minimum = 4; break;
        case 3: case 4: case 13: minimum = 8; break;
        default: break; /* Blob/array/structure consumers validate their content. */
        }
        if (packet->size - sizeof(*packet) < minimum) return IRIS_HFI_CORRUPT;
        offset += packet->size;
    }
    return offset == bytes ? IRIS_HFI_OK : IRIS_HFI_CORRUPT;
}

const struct iris_hfi_gen2_packet *iris_hfi_gen2_packet_at(const void *buffer,
    size_t bytes, uint32_t ordinal)
{
    if (iris_hfi_gen2_validate(buffer, bytes) != IRIS_HFI_OK) return 0;
    const struct iris_hfi_gen2_header *header = buffer;
    if (ordinal >= header->num_packets) return 0;
    const struct iris_hfi_gen2_packet *packet = (const void *)(header + 1);
    while (ordinal--) packet = (const void *)((const uint8_t *)packet + packet->size);
    return packet;
}

enum iris_hfi_gen2_init_reply iris_hfi_gen2_init_response(const void *buffer,
    size_t bytes, uint32_t expected_id)
{
    if (iris_hfi_gen2_validate(buffer, bytes) != IRIS_HFI_OK) return IRIS_GEN2_REPLY_INVALID;
    const struct iris_hfi_gen2_header *header = buffer;
    const struct iris_hfi_gen2_packet *packet = (const void *)(header + 1);
    unsigned matched = 0, failed = 0, system_error = 0;
    for (uint32_t i = 0; i < header->num_packets; ++i) {
        if ((packet->flags & IRIS_GEN2_FW_SYSTEM_ERROR) ||
            (packet->type > 0x05000000 && packet->type < 0x05ffffff)) system_error = 1;
        if (!header->session_id && packet->type == IRIS_GEN2_CMD_INIT &&
            packet->packet_id == expected_id) {
            ++matched;
            if (!(packet->flags & IRIS_GEN2_FW_SUCCESS) ||
                (packet->flags & IRIS_GEN2_FW_SESSION_ERROR)) failed = 1;
        }
        packet = (const void *)((const uint8_t *)packet + packet->size);
    }
    if (system_error || failed) return IRIS_GEN2_REPLY_ERROR;
    if (matched > 1) return IRIS_GEN2_REPLY_INVALID;
    return matched == 1 ? IRIS_GEN2_REPLY_INIT_SUCCESS : IRIS_GEN2_REPLY_UNRELATED;
}
