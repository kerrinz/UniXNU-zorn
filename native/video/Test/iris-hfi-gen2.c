// SPDX-License-Identifier: GPL-2.0-only
#include "../IrisHfiGen2.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void upstream_init_packet(void *, uint32_t, uint32_t, const struct iris_hfi_gen2_ubwc *);
void upstream_version_packet(void *, uint32_t, uint32_t);
void iris_hfi_memory_barrier(void) { __atomic_thread_fence(__ATOMIC_SEQ_CST); }

static void unchanged(const uint8_t *data, size_t bytes)
{
    for (size_t n = 0; n < bytes; ++n) assert(data[n] == 0xa5);
}

static uint32_t state = 0x331126;
static uint32_t random_word(void)
{
    state ^= state << 13; state ^= state >> 17; state ^= state << 5;
    return state;
}

int main(void)
{
    _Alignas(8) uint8_t a[4096], b[4096];
    struct iris_hfi_gen2_ubwc cfg = {1, 8, 64, 13, 7, 1};
    unsigned compared = 0;
    /* Synthetic configurations exercise encoding; they are not K80 inputs. */
    for (unsigned channels = 4; channels <= 8; channels += 4)
        for (unsigned length = 32; length <= 64; length += 32)
            for (unsigned swizzle = 0; swizzle < 8; ++swizzle)
                for (unsigned spread = 0; spread < 2; ++spread) {
                    cfg.max_channels = channels; cfg.min_access_length = length;
                    cfg.swizzle_mask = swizzle; cfg.bank_spreading = spread;
                    memset(a, 0xa5, sizeof(a)); memset(b, 0xa5, sizeof(b));
                    assert(iris_hfi_gen2_init(a, sizeof(a), 300 + compared, compared, &cfg) == IRIS_HFI_OK);
                    upstream_init_packet(b, 300 + compared, compared, &cfg);
                    assert(!memcmp(a, b, sizeof(a)));
                    assert(iris_hfi_gen2_validate(a, 320) == IRIS_HFI_OK);
                    const struct iris_hfi_gen2_packet *p = iris_hfi_gen2_packet_at(a, 320, 7);
                    assert(p && p->type == IRIS_GEN2_PROP_UBWC_BANK_SPREADING);
                    assert(p->packet_id == compared + 7);
                    assert(!iris_hfi_gen2_packet_at(a, 320, 8));
                    ++compared;
                }
    cfg.enabled = 0;
    memset(a, 0xa5, sizeof(a)); memset(b, 0xa5, sizeof(b));
    assert(iris_hfi_gen2_init(a, sizeof(a), 0, UINT32_MAX, &cfg) == IRIS_HFI_OK);
    upstream_init_packet(b, 0, UINT32_MAX, &cfg);
    assert(!memcmp(a, b, sizeof(a)) && iris_hfi_gen2_validate(a, 68) == IRIS_HFI_OK);
    memset(a, 0xa5, sizeof(a)); memset(b, 0xa5, sizeof(b));
    assert(iris_hfi_gen2_image_version(a, sizeof(a), 7, 9) == IRIS_HFI_OK);
    upstream_version_packet(b, 7, 9);
    assert(!memcmp(a, b, sizeof(a)) && iris_hfi_gen2_validate(a, 64) == IRIS_HFI_OK);

    cfg.enabled = 1;
    memset(a, 0xa5, sizeof(a));
    assert(iris_hfi_gen2_init(a, 319, 0, 0, &cfg) == IRIS_HFI_OUTPUT_SMALL);
    assert(iris_hfi_gen2_init(a, sizeof(a), 0, UINT32_MAX, &cfg) == IRIS_HFI_INVALID);
    cfg.max_channels = 3;
    assert(iris_hfi_gen2_init(a, sizeof(a), 0, 0, &cfg) == IRIS_HFI_INVALID);
    cfg.max_channels = 8; cfg.swizzle_mask = 8;
    assert(iris_hfi_gen2_init(a, sizeof(a), 0, 0, &cfg) == IRIS_HFI_INVALID);
    cfg.swizzle_mask = 7;
    assert(iris_hfi_gen2_init(a + 1, sizeof(a) - 1, 0, 0, &cfg) == IRIS_HFI_INVALID);
    assert(iris_hfi_gen2_image_version(a, 63, 0, 0) == IRIS_HFI_OUTPUT_SMALL);
    unchanged(a, sizeof(a));

    /* Use the actual queue API to publish the init request and consume a
     * synthetic response, preserving the exact packet length at each boundary. */
    size_t alloc_bytes = (IRIS_HFI_TABLE_BYTES + 16383) & ~(size_t)16383;
    void *shared = aligned_alloc(16384, alloc_bytes); assert(shared);
    struct iris_hfi_queue_view queues[3];
    assert(iris_hfi_queues_format(shared, alloc_bytes, 0x25800000, 1, queues) == IRIS_HFI_OK);
    assert(iris_hfi_gen2_init(a, sizeof(a), 6, 7, &cfg) == IRIS_HFI_OK);
    assert(iris_hfi_queue_write(&queues[0], a, 320) == IRIS_HFI_OK);
    assert(queues[0].header->write_idx == 80 && !memcmp(queues[0].data, a, 320));
    cfg.enabled = 0;
    assert(iris_hfi_gen2_init(a, sizeof(a), 6, 7, &cfg) == IRIS_HFI_OK);
    struct iris_hfi_gen2_header *h = (void *)a;
    struct iris_hfi_gen2_packet *p = (void *)(h + 1);
    p->flags = IRIS_GEN2_FW_SUCCESS;
    memcpy(queues[1].data, a, 68); queues[1].header->write_idx = 17;
    uint32_t copied = 0;
    assert(iris_hfi_queue_read(&queues[1], b, sizeof(b), &copied) == IRIS_HFI_OK && copied == 68);
    assert(iris_hfi_gen2_init_response(b, copied, 7) == IRIS_GEN2_REPLY_INIT_SUCCESS);
    assert(iris_hfi_gen2_init_response(b, copied, 8) == IRIS_GEN2_REPLY_UNRELATED);
    h->session_id = 501;
    assert(iris_hfi_gen2_init_response(a, 68, 7) == IRIS_GEN2_REPLY_UNRELATED);
    h->session_id = 0; p->flags = 0;
    assert(iris_hfi_gen2_init_response(a, 68, 7) == IRIS_GEN2_REPLY_ERROR);
    p->flags = IRIS_GEN2_FW_SUCCESS;
    p->type = IRIS_GEN2_PROP_IMAGE_VERSION;
    assert(iris_hfi_gen2_init_response(a, 68, 7) == IRIS_GEN2_REPLY_UNRELATED);
    p->type = IRIS_GEN2_CMD_INIT;

    h->size = 104; h->num_packets = 2;
    struct iris_hfi_gen2_packet *second = (void *)(a + 68);
    memcpy(second, p, 36);
    assert(iris_hfi_gen2_init_response(a, 104, 7) == IRIS_GEN2_REPLY_INVALID);
    second->type = IRIS_GEN2_PROP_IMAGE_VERSION; second->flags = IRIS_GEN2_FW_SYSTEM_ERROR;
    assert(iris_hfi_gen2_init_response(a, 104, 7) == IRIS_GEN2_REPLY_ERROR);
    second->flags = 0; second->type = 0x05000001;
    assert(iris_hfi_gen2_init_response(a, 104, 7) == IRIS_GEN2_REPLY_ERROR);
    second->size = 0;
    assert(iris_hfi_gen2_init_response(a, 104, 7) == IRIS_GEN2_REPLY_INVALID);
    assert(!iris_hfi_gen2_packet_at(a, 104, 0));

    const uint32_t invalid_sizes[] = {0, 1, 31, 33, 40, UINT32_MAX};
    h->size = 68; h->num_packets = 1;
    for (unsigned i = 0; i < sizeof(invalid_sizes)/sizeof(invalid_sizes[0]); ++i) {
        p->size = invalid_sizes[i];
        assert(iris_hfi_gen2_validate(a, 68) == IRIS_HFI_CORRUPT);
    }
    p->size = 36;
    for (unsigned type = 0; type < 14; ++type) {
        p->payload_info = type;
        const int needs_eight = type == 3 || type == 4 || type == 13;
        assert(iris_hfi_gen2_validate(a, 68) == (needs_eight ? IRIS_HFI_CORRUPT : IRIS_HFI_OK));
    }
    p->payload_info = IRIS_GEN2_PAYLOAD_U32;
    h->num_packets = UINT32_MAX;
    assert(iris_hfi_gen2_validate(a, 68) == IRIS_HFI_CORRUPT);
    h->num_packets = 0;
    assert(iris_hfi_gen2_validate(a, 68) == IRIS_HFI_CORRUPT);
    h->num_packets = 1; h->size = 72;
    assert(iris_hfi_gen2_validate(a, 72) == IRIS_HFI_CORRUPT); /* unaccounted tail */
    assert(iris_hfi_gen2_validate(a, 68) == IRIS_HFI_CORRUPT); /* length mismatch */

    /* Sanitizers check exact-length allocations, including truncated headers. */
    for (unsigned trial = 0; trial < 12000; ++trial) {
        size_t n = (random_word() % 1024 + 1) * 4;
        uint8_t *raw = malloc(n); assert(raw);
        for (size_t i = 0; i < n / 4; ++i) ((uint32_t *)raw)[i] = random_word();
        if (n >= 32) { ((uint32_t *)raw)[0] = (uint32_t)n; ((uint32_t *)raw)[7] %= 128; }
        enum iris_hfi_result result = iris_hfi_gen2_validate(raw, n);
        assert(result == IRIS_HFI_OK || result == IRIS_HFI_INVALID || result == IRIS_HFI_CORRUPT);
        (void)iris_hfi_gen2_init_response(raw, n, 7);
        (void)iris_hfi_gen2_packet_at(raw, n, 0);
        free(raw);
    }
    free(shared);
    printf("passed: %u upstream init variants, version query, queue round trip, error precedence, malformed responses\n", compared);
    return 0;
}
