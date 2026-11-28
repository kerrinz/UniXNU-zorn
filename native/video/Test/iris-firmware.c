// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "../IrisFirmwareImage.h"
#include "../board/ZornIrisResources.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Existing upstream MDT tests and synthetic ELF fixture, extracted unchanged
 * by the test runner from the pinned houji source. No firmware code inspected. */
size_t upstream_make_elf32(uint8_t *, int, uint32_t);
void upstream_test_mdt(void);

static void word(uint8_t *p, uint32_t n)
{
    p[0] = n; p[1] = n >> 8; p[2] = n >> 16; p[3] = n >> 24;
}
static void unchanged(const uint8_t *data, size_t bytes)
{
    for (size_t i = 0; i < bytes; ++i) assert(data[i] == 0xa5);
}

static void verify_copy(const IrisFirmwareImage *image, const uint8_t *region)
{
    /* Build an independent expected reservation from public segment extents;
     * compare opaque bytes, BSS, unused gaps and tail. No instruction decode. */
    uint8_t *expected = calloc(1, image->region_bytes); assert(expected);
    for (unsigned i = 0; i < image->mdt.count; ++i) {
        const QcomMdtSegment *s = &image->mdt.segment[i];
        if (!s->load) continue;
        uint64_t offset = s->address - (image->mdt.relocatable ? image->mdt.min_address : image->region_base);
        assert(offset < image->region_bytes && s->memory_size <= image->region_bytes - offset);
        memcpy(expected + offset, image->file + s->file_offset, (size_t)s->file_size);
    }
    assert(!memcmp(expected, region, image->region_bytes));
    free(expected);
}

int main(int argc, char **argv)
{
    upstream_test_mdt();
    uint8_t *file = malloc(4096), *region = malloc(0x3000), *metadata = malloc(4096);
    assert(file && region && metadata);
    IrisFirmwareImage image;
    size_t bytes = upstream_make_elf32(file, 1, QCOM_MDT_RELOCATABLE);
    assert(!iris_firmware_open(&image, file, bytes, ZORN_IRIS_FIRMWARE_BASE, 0x2000));
    assert(image.ready && image.span == 0x2000 && image.metadata_bytes == 244);
    memset(metadata, 0xa5, 4096); memset(region, 0xa5, 0x3000);
    assert(iris_firmware_metadata(&image, metadata, 243) == QcomMdtTooSmall);
    unchanged(metadata, 4096);
    assert(!iris_firmware_metadata(&image, metadata, 4096));
    assert(!memcmp(metadata, file, 180) && !memcmp(metadata + 180, file + 0x200, 64));
    unchanged(metadata + 244, 4096 - 244);
    assert(iris_firmware_copy(&image, region, 0x1fff) == QcomMdtTooSmall);
    unchanged(region, 0x3000);
    assert(!iris_firmware_copy(&image, region, 0x3000));
    verify_copy(&image, region); unchanged(region + 0x2000, 0x1000);
    assert(iris_firmware_metadata(&image, file, bytes) == QcomMdtOutside);
    assert(iris_firmware_copy(&image, &image, sizeof(image)) != QcomMdtOk);
    assert(iris_firmware_open((void *)file, file, bytes, ZORN_IRIS_FIRMWARE_BASE, 0x2000) == QcomMdtOutside);
    assert(file[0] == 0x7f);

    /* Fixed-address image, then destination/address-range errors. */
    bytes = upstream_make_elf32(file, 1, 0);
    assert(!iris_firmware_open(&image, file, bytes, 0x8a100000, 0x2000));
    assert(!iris_firmware_copy(&image, region, 0x2000)); verify_copy(&image, region);
    assert(iris_firmware_open(&image, file, bytes, ZORN_IRIS_FIRMWARE_BASE, 0x2000) != QcomMdtOk);
    assert(!image.ready);
    bytes = upstream_make_elf32(file, 1, QCOM_MDT_RELOCATABLE);
    assert(iris_firmware_open(&image, file, bytes, UINT64_MAX - 4095, 0x2000) != QcomMdtOk);
    assert(iris_firmware_open(&image, file, bytes, ZORN_IRIS_FIRMWARE_BASE + 1, 0x2000) != QcomMdtOk);
    assert(iris_firmware_open(&image, file, bytes, ZORN_IRIS_FIRMWARE_BASE, 0x1000) == QcomMdtTooSmall);
    assert(iris_firmware_open(&image, file, bytes - 1, ZORN_IRIS_FIRMWARE_BASE, 0x2000) != QcomMdtOk);

    /* The entire plan is refused before any segment is copied. */
    word(file + 52 + 3 * 32 + 12, 0x8a100080); /* overlapping memory ranges */
    assert(iris_firmware_open(&image, file, bytes, ZORN_IRIS_FIRMWARE_BASE, 0x2000) == QcomMdtBadHeaders);
    memset(region, 0xa5, 0x3000);
    assert(iris_firmware_copy(&image, region, 0x3000) != QcomMdtOk); unchanged(region, 0x3000);
    bytes = upstream_make_elf32(file, 1, QCOM_MDT_RELOCATABLE);
    word(file + 52 + 32 + 16, UINT32_MAX); /* excessive hash length */
    assert(iris_firmware_open(&image, file, bytes, ZORN_IRIS_FIRMWARE_BASE, 0x2000) != QcomMdtOk);
    bytes = upstream_make_elf32(file, 0, QCOM_MDT_RELOCATABLE);
    assert(iris_firmware_open(&image, file, bytes, ZORN_IRIS_FIRMWARE_BASE, 0x2000) == QcomMdtNoHash);
    free(file); free(region); free(metadata);
    puts("passed: retained upstream MDT checks, opaque metadata/segment copy, BSS/gaps, preflight refusals");

    if (argc == 2) {
        FILE *f = fopen(argv[1], "rb"); assert(f);
        assert(!fseek(f, 0, SEEK_END)); long length = ftell(f); assert(length > 0 && length < 8 * 1024 * 1024);
        rewind(f); file = malloc((size_t)length); assert(file);
        assert(fread(file, 1, (size_t)length, f) == (size_t)length); fclose(f);
        assert(!iris_firmware_open(&image, file, (size_t)length, ZORN_IRIS_FIRMWARE_BASE, ZORN_IRIS_FIRMWARE_BYTES));
        metadata = malloc(image.metadata_bytes); region = malloc(image.region_bytes); assert(metadata && region);
        assert(!iris_firmware_metadata(&image, metadata, image.metadata_bytes));
        assert(!iris_firmware_copy(&image, region, image.region_bytes)); verify_copy(&image, region);
        assert(!memcmp(metadata, file, image.mdt.header_size));
        const QcomMdtSegment *hash = &image.mdt.segment[image.mdt.hash];
        const uint64_t hash_at = image.mdt.header_size + hash->file_size == image.file_bytes ? image.mdt.header_size : hash->file_offset;
        assert(!memcmp(metadata + image.mdt.header_size, file + hash_at, (size_t)hash->file_size));
        printf("K80 opaque firmware staging passed: metadata_bytes=%zu span_bytes=%llu reservation_bytes=%zu\n",
            image.metadata_bytes, (unsigned long long)image.span, image.region_bytes);
        free(metadata); free(region); free(file);
    }
    return 0;
}
