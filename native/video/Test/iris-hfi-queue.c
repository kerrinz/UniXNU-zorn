// SPDX-License-Identifier: GPL-2.0-only
#include "../IrisHfiQueue.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int upstream_write(volatile void *, void *, void *, uint32_t);
int upstream_read(volatile void *, void *, void *);

static unsigned barriers;
static void (*observe)(void);
void iris_hfi_memory_barrier(void)
{
    ++barriers;
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    if (observe) observe();
}
void upstream_barrier(void) { __atomic_thread_fence(__ATOMIC_SEQ_CST); }

static uint32_t random_state = 0x865026;
static uint32_t random_word(void)
{
    random_state = random_state * 1664525 + 1013904223;
    return random_state;
}

static struct iris_hfi_queue_view *observed;
static uint32_t observed_packet[4] = {16, 0x01000001, 7, 0};
static uint32_t observed_output[4];
static void check_publish(void)
{
    if (barriers == 1) assert(observed->header->write_idx == 0);
    if (barriers >= 2) assert(!memcmp(observed->data, observed_packet, 16));
    if (barriers == 2) assert(observed->header->write_idx == 0);
    if (barriers == 3) assert(observed->header->write_idx == 4);
}

static void check_consume(void)
{
    if (barriers == 1) {
        assert(observed->header->read_idx == 0);
        assert(observed_output[0] == 0xa5a5a5a5);
    }
    if (barriers >= 2) assert(!memcmp(observed_output, observed_packet, 16));
    if (barriers == 2) assert(observed->header->read_idx == 0);
    if (barriers == 3) assert(observed->header->read_idx == 4);
}

int main(void)
{
    const size_t cpu_bytes = (IRIS_HFI_TABLE_BYTES + 16383) & ~(size_t)16383;
    uint8_t *a = aligned_alloc(16384, cpu_bytes), *b = aligned_alloc(16384, cpu_bytes);
    assert(a && b);
    struct iris_hfi_queue_view qa[3], qb[3];
    memset(a, 0xa5, cpu_bytes);
    assert(iris_hfi_queues_format(a, cpu_bytes, 0x25800000, 0x1234, qa) == IRIS_HFI_OK);
    assert(iris_hfi_queues_format(b, cpu_bytes, 0x25800000, 0x1234, qb) == IRIS_HFI_OK);
    struct iris_hfi_queue_table *t = (void *)a;
    assert(t->version == 0 && t->size == 456 && t->qhdr0_offset == 288);
    assert(t->qhdr_size == 56 && t->num_q == 3 && t->num_active_q == 3);
    assert(t->host_cookie == 0x1234 && !strcmp(t->name, "iris-hfi-queues"));
    for (unsigned id = 0; id < 3; ++id) {
        assert(qa[id].data == a + 456 + id * IRIS_HFI_QUEUE_BYTES);
        assert(qa[id].header->start_addr == 0x258001c8 + id * IRIS_HFI_QUEUE_BYTES);
        assert(qa[id].header->rx_req == (id != 2));
    }
    for (size_t i = IRIS_HFI_TABLE_BYTES; i < cpu_bytes; ++i) assert(a[i] == 0xa5);
    assert(iris_hfi_queues_format(a + 1, cpu_bytes - 1, 0x25800000, 0, qa) == IRIS_HFI_INVALID);
    assert(iris_hfi_queues_format(a, cpu_bytes, 0xfffff000, 0, qa) == IRIS_HFI_INVALID);
    assert(iris_hfi_queues_format(a, IRIS_HFI_TABLE_BYTES - 1, 0x25800000, 0, qa) == IRIS_HFI_INVALID);
    assert(iris_hfi_queues_format(a, cpu_bytes, 0x25800000, 0, (void *)a) == IRIS_HFI_INVALID);

    observed = &qa[0]; barriers = 0; observe = check_publish;
    assert(iris_hfi_queue_write(&qa[0], observed_packet, 16) == IRIS_HFI_OK);
    assert(barriers == 3); observe = NULL;
    qa[0].header->queue_type = IRIS_HFI_MESSAGE;
    memset(observed_output, 0xa5, sizeof(observed_output));
    uint32_t observed_length = 0;
    barriers = 0; observe = check_consume;
    assert(iris_hfi_queue_read(&qa[0], observed_output, sizeof(observed_output), &observed_length) == IRIS_HFI_OK);
    assert(barriers == 3 && observed_length == 16); observe = NULL;
    assert(iris_hfi_queues_format(a, cpu_bytes, 0x25800000, 0x1234, qa) == IRIS_HFI_OK);

    uint32_t input[1024], out_a[1024], out_b[1024], length = 0;
    unsigned written = 0, read = 0, full = 0;
    /* Valid traffic is compared against the actual pinned upstream functions,
     * compiled without rewriting their bodies by check-iris-hfi-queue.py. */
    for (unsigned step = 0; step < 12000; ++step) {
        const uint32_t words = random_word() % 1024 + 1;
        input[0] = words * 4;
        for (uint32_t i = 1; i < words; ++i) input[i] = random_word();
        qa[0].header->queue_type = qb[0].header->queue_type = IRIS_HFI_COMMAND;
        enum iris_hfi_result result = iris_hfi_queue_write(&qa[0], input, input[0]);
        if (result == IRIS_HFI_OK) {
            assert(upstream_write(qb[0].header, qb[0].data, input, input[0]) == 0); ++written;
        } else {
            assert(result == IRIS_HFI_FULL); ++full;
        }
        assert(!memcmp(a, b, IRIS_HFI_TABLE_BYTES));
        if (step % 5 || result == IRIS_HFI_FULL) {
            qa[0].header->queue_type = qb[0].header->queue_type = IRIS_HFI_MESSAGE;
            assert(iris_hfi_queue_read(&qa[0], out_a, sizeof(out_a), &length) == IRIS_HFI_OK);
            assert(upstream_read(qb[0].header, qb[0].data, out_b) == 0);
            assert(length == out_a[0] && !memcmp(out_a, out_b, length)); ++read;
            assert(!memcmp(a, b, IRIS_HFI_TABLE_BYTES));
        }
    }
    assert(written > 2000 && read > 2000 && full > 0);

    /* Exact-end and split transfers, including a packet header at last word. */
    const uint32_t positions[] = {IRIS_HFI_QUEUE_BYTES / 4 - 4, IRIS_HFI_QUEUE_BYTES / 4 - 1};
    for (unsigned i = 0; i < 2; ++i) {
        qa[0].header->queue_type = IRIS_HFI_COMMAND;
        qa[0].header->read_idx = qa[0].header->write_idx = positions[i];
        assert(iris_hfi_queue_write(&qa[0], observed_packet, 16) == IRIS_HFI_OK);
        qa[0].header->queue_type = IRIS_HFI_MESSAGE;
        assert(iris_hfi_queue_read(&qa[0], out_a, sizeof(out_a), &length) == IRIS_HFI_OK);
        assert(length == 16 && !memcmp(out_a, observed_packet, 16));
    }
    /* Full must not become indistinguishable from empty. */
    qa[0].header->queue_type = IRIS_HFI_COMMAND;
    qa[0].header->read_idx = 4; qa[0].header->write_idx = 0;
    assert(iris_hfi_queue_write(&qa[0], observed_packet, 16) == IRIS_HFI_FULL);
    assert(qa[0].header->write_idx == 0);

    /* Reject bad firmware state without output writes or consuming the queue. */
    assert(iris_hfi_queues_format(a, cpu_bytes, 0x25800000, 0, qa) == IRIS_HFI_OK);
    struct iris_hfi_queue_view *q = &qa[1];
    q->header->write_idx = 4;
    const uint32_t bad_lengths[] = {0, 1, 3, 5, 20, 4097, UINT32_MAX};
    for (unsigned i = 0; i < sizeof(bad_lengths)/sizeof(bad_lengths[0]); ++i) {
        memcpy(q->data, &bad_lengths[i], 4);
        memset(out_a, 0xa5, sizeof(out_a)); length = 0xdeadbeef;
        assert(iris_hfi_queue_read(q, out_a, sizeof(out_a), &length) == IRIS_HFI_CORRUPT);
        assert(q->header->read_idx == 0 && length == 0xdeadbeef);
        for (unsigned n = 0; n < 1024; ++n) assert(out_a[n] == 0xa5a5a5a5);
    }
    memcpy(q->data, observed_packet, 16);
    assert(iris_hfi_queue_read(q, out_a, 4, &length) == IRIS_HFI_OUTPUT_SMALL);
    assert(q->header->read_idx == 0);
    assert(iris_hfi_queue_read(q, q->data, 16, &length) == IRIS_HFI_INVALID);
    assert(iris_hfi_queue_read(q, q, sizeof(*q), &length) == IRIS_HFI_INVALID);
    assert(iris_hfi_queue_read(q, out_a, sizeof(out_a), out_a) == IRIS_HFI_INVALID);
    q->header->write_idx = UINT32_MAX;
    assert(iris_hfi_queue_read(q, out_a, sizeof(out_a), &length) == IRIS_HFI_CORRUPT);
    q->header->write_idx = 4; q->header->read_idx = IRIS_HFI_QUEUE_BYTES / 4;
    assert(iris_hfi_queue_read(q, out_a, sizeof(out_a), &length) == IRIS_HFI_CORRUPT);
    q->header->read_idx = 0; q->header->q_size = 0;
    assert(iris_hfi_queue_read(q, out_a, sizeof(out_a), &length) == IRIS_HFI_CORRUPT);
    q->header->q_size = IRIS_HFI_QUEUE_BYTES / 4;
    assert(iris_hfi_queue_read(q, out_a, sizeof(out_a), &length) == IRIS_HFI_OK);
    assert(iris_hfi_queue_read(q, out_a, sizeof(out_a), &length) == IRIS_HFI_EMPTY);
    assert(q->header->rx_req == 1);
    assert(iris_hfi_queue_read(&qa[2], out_a, sizeof(out_a), &length) == IRIS_HFI_EMPTY);
    assert(qa[2].header->rx_req == 0);
    input[0] = 8;
    assert(iris_hfi_queue_write(&qa[0], input, 4) == IRIS_HFI_INVALID);
    assert(iris_hfi_queue_write(&qa[0], input, 3) == IRIS_HFI_INVALID);
    assert(iris_hfi_queue_write(&qa[1], input, 8) == IRIS_HFI_INVALID);
    assert(iris_hfi_queue_read(&qa[0], out_a, sizeof(out_a), &length) == IRIS_HFI_INVALID);
    free(a); free(b);
    printf("passed: ABI, 16KiB allocation, differential written=%u read=%u full=%u, wrap, publication, corruption\n",
        written, read, full);
    return 0;
}
