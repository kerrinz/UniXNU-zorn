// SPDX-License-Identifier: GPL-2.0-only
/* Copyright (c) 2022-2024 Qualcomm Innovation Center, Inc. All rights reserved.
 * Adapted from Linux iris_hfi_queue.c at the revision in SOURCES.json.
 * Preserve its shared ABI, wrap-copy algorithm, request fields and barriers.
 * Add bounds checks before touching firmware-controlled offsets or lengths.
 */
#include "IrisHfiQueue.h"

_Static_assert(sizeof(struct iris_hfi_queue_header) == 56, "Iris queue ABI");
_Static_assert(offsetof(struct iris_hfi_queue_header, read_idx) == 48, "Iris read index");
_Static_assert(offsetof(struct iris_hfi_queue_header, write_idx) == 52, "Iris write index");
_Static_assert(offsetof(struct iris_hfi_queue_table, q_hdr) == 288, "Iris table ABI");
_Static_assert(sizeof(struct iris_hfi_queue_table) == 456, "Iris table size");
#if __BYTE_ORDER__ != __ORDER_LITTLE_ENDIAN__
#error Iris shared-memory ABI requires a little-endian host
#endif

static void copy_bytes(void *dst, const void *src, size_t n)
{
    uint8_t *d = dst;
    const uint8_t *s = src;
    for (size_t i = 0; i < n; ++i) d[i] = s[i];
}

static int span_valid(const void *p, size_t bytes)
{
    return p && bytes && (uintptr_t)p <= UINTPTR_MAX - bytes;
}

static int overlaps(const void *a, size_t na, const void *b, size_t nb)
{
    return (uintptr_t)a < (uintptr_t)b + nb && (uintptr_t)b < (uintptr_t)a + na;
}

enum iris_hfi_result iris_hfi_queues_format(void *cpu, size_t bytes, uint64_t iova,
    uint64_t cookie, struct iris_hfi_queue_view views[IRIS_HFI_QUEUE_COUNT])
{
    if (!span_valid(cpu, bytes) || bytes < IRIS_HFI_TABLE_BYTES ||
        (uintptr_t)cpu % IRIS_HFI_DMA_ALIGNMENT || !iova ||
        iova % IRIS_HFI_DMA_ALIGNMENT || iova > UINT32_MAX - (IRIS_HFI_TABLE_BYTES - 1) ||
        !span_valid(views, sizeof(*views) * IRIS_HFI_QUEUE_COUNT) ||
        (uintptr_t)views % _Alignof(struct iris_hfi_queue_view) ||
        overlaps(cpu, bytes, views, sizeof(*views) * IRIS_HFI_QUEUE_COUNT))
        return IRIS_HFI_INVALID;

    uint8_t *raw = cpu;
    for (size_t n = 0; n < IRIS_HFI_TABLE_BYTES; ++n) raw[n] = 0;
    struct iris_hfi_queue_table *table = cpu;
    table->size = sizeof(*table);
    table->qhdr0_offset = offsetof(struct iris_hfi_queue_table, q_hdr);
    table->qhdr_size = sizeof(table->q_hdr[0]);
    table->num_q = table->num_active_q = IRIS_HFI_QUEUE_COUNT;
    table->host_cookie = cookie;
    static const char name[] = "iris-hfi-queues";
    copy_bytes(table->name, name, sizeof(name));
    for (unsigned id = 0; id < IRIS_HFI_QUEUE_COUNT; ++id) {
        const uint32_t offset = sizeof(*table) + id * IRIS_HFI_QUEUE_BYTES;
        struct iris_hfi_queue_header *h = &table->q_hdr[id];
        h->status = 1;
        h->start_addr = (uint32_t)(iova + offset);
        h->queue_type = id;
        h->header_type = 0x0101;
        h->q_size = IRIS_HFI_QUEUE_BYTES / sizeof(uint32_t);
        h->rx_wm = h->tx_wm = 1;
        h->rx_req = id != IRIS_HFI_DEBUG;
        views[id].header = h;
        views[id].data = raw + offset;
        views[id].capacity = IRIS_HFI_QUEUE_BYTES;
    }
    iris_hfi_memory_barrier();
    return IRIS_HFI_OK;
}

static enum iris_hfi_result validate(struct iris_hfi_queue_view *q,
    uint32_t *read, uint32_t *write)
{
    if (!span_valid(q, sizeof(*q)) || (uintptr_t)q % _Alignof(struct iris_hfi_queue_view) ||
        q->capacity != IRIS_HFI_QUEUE_BYTES ||
        !span_valid(q->data, q->capacity) || (uintptr_t)q->data % 4 ||
        !span_valid((const void *)q->header, sizeof(*q->header)) ||
        (uintptr_t)q->header % _Alignof(struct iris_hfi_queue_header) ||
        overlaps(q->data, q->capacity, (const void *)q->header, sizeof(*q->header)) ||
        overlaps(q, sizeof(*q), q->data, q->capacity) ||
        overlaps(q, sizeof(*q), (const void *)q->header, sizeof(*q->header)))
        return IRIS_HFI_INVALID;
    volatile struct iris_hfi_queue_header *h = q->header;
    if (h->status != 1 || h->header_type != 0x0101 ||
        h->queue_type >= IRIS_HFI_QUEUE_COUNT || h->pkt_size ||
        h->q_size != IRIS_HFI_QUEUE_BYTES / sizeof(uint32_t))
        return IRIS_HFI_CORRUPT;
    const uint32_t r = h->read_idx, w = h->write_idx;
    /* Order firmware's index publication before reading data or reusing space. */
    iris_hfi_memory_barrier();
    if (r >= IRIS_HFI_QUEUE_BYTES / 4 || w >= IRIS_HFI_QUEUE_BYTES / 4)
        return IRIS_HFI_CORRUPT;
    *read = r * 4;
    *write = w * 4;
    return IRIS_HFI_OK;
}

static int separate_buffer(const struct iris_hfi_queue_view *q, const void *p, size_t n)
{
    return span_valid(p, n) && !overlaps(p, n, q->data, q->capacity) &&
        !overlaps(p, n, (const void *)q->header, sizeof(*q->header)) &&
        !overlaps(p, n, q, sizeof(*q));
}

enum iris_hfi_result iris_hfi_queue_write(struct iris_hfi_queue_view *q,
    const void *packet, uint32_t bytes)
{
    uint32_t r, w;
    enum iris_hfi_result result = validate(q, &r, &w);
    if (result != IRIS_HFI_OK) return result;
    if (q->header->queue_type != IRIS_HFI_COMMAND || bytes < 4 || bytes % 4 ||
        bytes > IRIS_HFI_CORE_PACKET_BYTES || !separate_buffer(q, packet, bytes))
        return IRIS_HFI_INVALID;
    uint32_t declared;
    copy_bytes(&declared, packet, sizeof(declared));
    if (declared != bytes) return IRIS_HFI_INVALID;
    const uint32_t space = w < r ? r - w : IRIS_HFI_QUEUE_BYTES - (w - r);
    /* Equal indices mean empty: leave one word so full can never alias empty. */
    if (bytes >= space) return IRIS_HFI_FULL;
    q->header->tx_req = 0;
    uint32_t first = IRIS_HFI_QUEUE_BYTES - w;
    if (first > bytes) first = bytes;
    copy_bytes(q->data + w, packet, first);
    copy_bytes(q->data, (const uint8_t *)packet + first, bytes - first);
    iris_hfi_memory_barrier();
    q->header->write_idx = ((w + bytes) % IRIS_HFI_QUEUE_BYTES) / 4;
    iris_hfi_memory_barrier();
    return IRIS_HFI_OK;
}

enum iris_hfi_result iris_hfi_queue_read(struct iris_hfi_queue_view *q,
    void *packet, size_t capacity, uint32_t *bytes)
{
    uint32_t r, w;
    enum iris_hfi_result result = validate(q, &r, &w);
    if (result != IRIS_HFI_OK) return result;
    if (q->header->queue_type == IRIS_HFI_COMMAND ||
        !separate_buffer(q, packet, capacity) ||
        !separate_buffer(q, bytes, sizeof(*bytes)) ||
        (uintptr_t)bytes % _Alignof(uint32_t) || overlaps(packet, capacity, bytes, sizeof(*bytes)))
        return IRIS_HFI_INVALID;
    const uint32_t request = q->header->queue_type == IRIS_HFI_MESSAGE;
    if (r == w) {
        q->header->rx_req = request;
        iris_hfi_memory_barrier();
        return IRIS_HFI_EMPTY;
    }
    uint32_t length;
    copy_bytes(&length, q->data + r, sizeof(length));
    const uint32_t available = w >= r ? w - r : IRIS_HFI_QUEUE_BYTES - (r - w);
    if (length < 4 || length % 4 || length > IRIS_HFI_CORE_PACKET_BYTES || length > available)
        return IRIS_HFI_CORRUPT;
    if (length > capacity) return IRIS_HFI_OUTPUT_SMALL;
    uint32_t first = IRIS_HFI_QUEUE_BYTES - r;
    if (first > length) first = length;
    copy_bytes(packet, q->data + r, first);
    copy_bytes((uint8_t *)packet + first, q->data, length - first);
    /* Finish the CPU read before firmware is allowed to reuse its storage. */
    iris_hfi_memory_barrier();
    q->header->rx_req = request;
    q->header->read_idx = ((r + length) % IRIS_HFI_QUEUE_BYTES) / 4;
    iris_hfi_memory_barrier();
    *bytes = length;
    return IRIS_HFI_OK;
}
