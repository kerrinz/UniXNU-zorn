/* SPDX-License-Identifier: GPL-2.0-only */
/* Copyright (c) 2022-2024 Qualcomm Innovation Center, Inc. All rights reserved.
 * Adapted from Linux iris_hfi_queue.[ch]; see SOURCES.json and README.md.
 */
#ifndef ZORN_IRIS_HFI_QUEUE_H
#define ZORN_IRIS_HFI_QUEUE_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum {
    IRIS_HFI_COMMAND = 0, IRIS_HFI_MESSAGE = 1, IRIS_HFI_DEBUG = 2,
    IRIS_HFI_QUEUE_COUNT = 3,
    IRIS_HFI_QUEUE_BYTES = 1024 * 64 * 16,
    IRIS_HFI_CORE_PACKET_BYTES = 4096,
    IRIS_HFI_DMA_ALIGNMENT = 4096
};

/* Firmware ABI: offsets and units are independent of the CPU page size. */
struct iris_hfi_queue_header {
    uint32_t status, start_addr;
    uint16_t queue_type, header_type;
    uint32_t q_size, pkt_size, pkt_drop_cnt, rx_wm, tx_wm;
    uint32_t rx_req, tx_req, rx_irq_status, tx_irq_status;
    uint32_t read_idx, write_idx;
};

struct iris_hfi_queue_table {
    uint32_t version, size, qhdr0_offset, qhdr_size, num_q, num_active_q;
    uint64_t host_cookie; /* Linux device_addr: opaque host context, not an IOVA. */
    char name[256];
    struct iris_hfi_queue_header q_hdr[IRIS_HFI_QUEUE_COUNT];
};

#define IRIS_HFI_TABLE_BYTES \
    ((sizeof(struct iris_hfi_queue_table) + IRIS_HFI_QUEUE_COUNT * IRIS_HFI_QUEUE_BYTES + \
      IRIS_HFI_DMA_ALIGNMENT - 1) & ~(size_t)(IRIS_HFI_DMA_ALIGNMENT - 1))

struct iris_hfi_queue_view {
    volatile struct iris_hfi_queue_header *header;
    uint8_t *data;
    size_t capacity;
};

enum iris_hfi_result {
    IRIS_HFI_OK, IRIS_HFI_EMPTY, IRIS_HFI_FULL, IRIS_HFI_OUTPUT_SMALL,
    IRIS_HFI_INVALID, IRIS_HFI_CORRUPT
};

/* Supplied by the OS port: full coherent-DMA barrier, NOT cache maintenance.
 * Memory must already have a coherent CPU/device mapping. */
void iris_hfi_memory_barrier(void);

/* Only before exposing freshly allocated memory to firmware, or after proven
 * quiescence. This function allocates/frees nothing and starts no hardware.
 * The owner rounds its CPU allocation to the actual CPU page size separately. */
enum iris_hfi_result iris_hfi_queues_format(void *cpu, size_t bytes, uint64_t iova,
    uint64_t host_cookie, struct iris_hfi_queue_view views[IRIS_HFI_QUEUE_COUNT]);

/* One serialized host producer for COMMAND, one serialized host consumer for
 * MESSAGE/DEBUG. Firmware owns the other index. A successful write publishes
 * bytes and index before returning; the owner then raises the real interrupt.
 * CORRUPT means stop using the queue and retain DMA resources until quiescent.
 * A failed read does not consume the packet or silently discard queued data. */
enum iris_hfi_result iris_hfi_queue_write(struct iris_hfi_queue_view *q,
    const void *packet, uint32_t bytes);
enum iris_hfi_result iris_hfi_queue_read(struct iris_hfi_queue_view *q,
    void *packet, size_t capacity, uint32_t *bytes);

#ifdef __cplusplus
}
#endif
#endif
