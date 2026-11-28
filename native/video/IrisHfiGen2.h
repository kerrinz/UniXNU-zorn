/* SPDX-License-Identifier: GPL-2.0-only */
/* Copyright (c) 2022-2024 Qualcomm Innovation Center, Inc. All rights reserved.
 * Adapted from Linux Iris Gen2 packet/response code; see SOURCES.json.
 */
#ifndef ZORN_IRIS_HFI_GEN2_H
#define ZORN_IRIS_HFI_GEN2_H
#include "IrisHfiQueue.h"

#ifdef __cplusplus
extern "C" {
#endif

struct iris_hfi_gen2_header {
    uint32_t size, session_id, header_id, reserved[4], num_packets;
};
struct iris_hfi_gen2_packet {
    uint32_t size, type, flags, payload_info, port, packet_id, reserved[2];
};

enum {
    IRIS_GEN2_CMD_INIT = 0x01000001,
    IRIS_GEN2_PROP_IMAGE_VERSION = 0x03000001,
    IRIS_GEN2_PROP_UBWC_MAX_CHANNELS = 0x03000003,
    IRIS_GEN2_PROP_UBWC_MAL_LENGTH = 0x03000004,
    IRIS_GEN2_PROP_UBWC_HBB = 0x03000005,
    IRIS_GEN2_PROP_UBWC_SWIZZLE1 = 0x03000006,
    IRIS_GEN2_PROP_UBWC_SWIZZLE2 = 0x03000007,
    IRIS_GEN2_PROP_UBWC_SWIZZLE3 = 0x03000008,
    IRIS_GEN2_PROP_UBWC_BANK_SPREADING = 0x03000009,
    IRIS_GEN2_HOST_INTERRUPT = 1, IRIS_GEN2_HOST_RESPONSE = 2,
    IRIS_GEN2_HOST_NON_DISCARDABLE = 4, IRIS_GEN2_HOST_GET_PROPERTY = 8,
    IRIS_GEN2_FW_SUCCESS = 1, IRIS_GEN2_FW_INFORMATION = 2,
    IRIS_GEN2_FW_SESSION_ERROR = 4, IRIS_GEN2_FW_SYSTEM_ERROR = 8,
    IRIS_GEN2_PAYLOAD_NONE = 0, IRIS_GEN2_PAYLOAD_U32 = 1,
    IRIS_GEN2_PORT_NONE = 0
};

/* All values come from the verified board's UBWC configuration; no device
 * defaults. The encoding fields are unused when enabled is zero, as upstream. */
struct iris_hfi_gen2_ubwc {
    uint32_t enabled, max_channels, min_access_length, highest_bank_bit;
    uint32_t swizzle_mask, bank_spreading;
};

/* Build CPU-owned packet storage, then submit through iris_hfi_queue_write.
 * IDs belong to the owner; construction never changes its counters. Neither
 * construction nor queue submission establishes firmware initialization. */
enum iris_hfi_result iris_hfi_gen2_init(void *buffer, size_t capacity,
    uint32_t header_id, uint32_t first_packet_id, const struct iris_hfi_gen2_ubwc *ubwc);
enum iris_hfi_result iris_hfi_gen2_image_version(void *buffer, size_t capacity,
    uint32_t header_id, uint32_t packet_id);

/* Validate the entire CPU-owned response copied from the queue before exposing
 * any packet. The buffer must remain immutable during inspection. Unknown
 * packet types are retained for the owner; known scalar payloads need space. */
enum iris_hfi_result iris_hfi_gen2_validate(const void *buffer, size_t bytes);
const struct iris_hfi_gen2_packet *iris_hfi_gen2_packet_at(const void *buffer,
    size_t bytes, uint32_t ordinal);

enum iris_hfi_gen2_init_reply {
    IRIS_GEN2_REPLY_INVALID, IRIS_GEN2_REPLY_UNRELATED,
    IRIS_GEN2_REPLY_INIT_SUCCESS, IRIS_GEN2_REPLY_ERROR
};

/* Check a response against the actually submitted initialization packet ID.
 * All packets are checked first, so a late error cannot be hidden by an early
 * successful INIT. Unrelated IDs and duplicate INIT packets within a message
 * do not report success. The owner must track pending state, avoid reusing IDs
 * while old responses are possible, and enforce the bounded deadline. */
enum iris_hfi_gen2_init_reply iris_hfi_gen2_init_response(const void *buffer,
    size_t bytes, uint32_t expected_packet_id);

#ifdef __cplusplus
}
#endif
#endif
