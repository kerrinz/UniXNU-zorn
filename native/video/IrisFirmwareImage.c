// SPDX-License-Identifier: BSD-2-Clause-Patent
// Reuse UniXNU-houji QcomMdt; segment-copy sequence follows its
// HoujiAdspTransport.cpp image loader. No board values or PAS calls are copied.
#include "IrisFirmwareImage.h"

static int span_valid(const void *p, size_t n)
{
    return p && n && (uintptr_t)p <= UINTPTR_MAX - n;
}
static int overlaps(const void *a, size_t na, const void *b, size_t nb)
{
    return (uintptr_t)a < (uintptr_t)b + nb && (uintptr_t)b < (uintptr_t)a + na;
}
static void copy_bytes(void *to, const void *from, size_t bytes)
{
    uint8_t *dst = to;
    const uint8_t *src = from;
    for (size_t i = 0; i < bytes; ++i) dst[i] = src[i];
}
static int read_file(void *context, uint64_t offset, void *to, size_t bytes)
{
    const IrisFirmwareImage *image = context;
    if (offset > image->file_bytes || bytes > image->file_bytes - offset) return -1;
    copy_bytes(to, image->file + offset, bytes);
    return 0;
}

static int validate(const IrisFirmwareImage *image)
{
    if (!image || !span_valid(image->file, image->file_bytes) ||
        !image->region_base || !image->region_bytes ||
        (image->region_base & 4095) || (image->region_bytes & 4095) ||
        image->region_base > UINT64_MAX - image->region_bytes) return QcomMdtOutside;
    const QcomMdtImage *mdt = &image->mdt;
    if (!mdt->count || mdt->count > QCOM_MDT_MAX_SEGMENTS ||
        mdt->hash < 0 || (unsigned)mdt->hash >= mdt->count ||
        mdt->file_size != image->file_bytes || !mdt->header_size ||
        mdt->header_size > image->file_bytes || mdt->max_address <= mdt->min_address ||
        mdt->max_address > UINT64_MAX - 4095 || (mdt->min_address & 4095))
        return QcomMdtBadHeaders;
    const QcomMdtSegment *hash = &mdt->segment[mdt->hash];
    if (!hash->file_size || hash->file_size > image->file_bytes - mdt->header_size)
        return QcomMdtBadHeaders;
    if (mdt->header_size + hash->file_size != image->file_bytes &&
        (hash->file_offset > image->file_bytes || hash->file_size > image->file_bytes - hash->file_offset))
        return QcomMdtOutside;
    if (!qcom_mdt_span(mdt) || qcom_mdt_span(mdt) > image->region_bytes)
        return QcomMdtTooSmall;
    unsigned loads = 0;
    for (unsigned i = 0; i < mdt->count; ++i) {
        const QcomMdtSegment *s = &mdt->segment[i];
        if (!s->load) continue;
        ++loads;
        uint64_t offset = 0;
        if (!s->memory_size || s->file_size > s->memory_size ||
            s->address > UINT64_MAX - s->memory_size ||
            qcom_mdt_place(mdt, i, image->region_base, image->region_bytes, &offset))
            return QcomMdtOutside;
        /* Overlap could let a later zero-fill erase an earlier segment. */
        for (unsigned j = 0; j < i; ++j) {
            const QcomMdtSegment *other = &mdt->segment[j];
            if (other->load && s->address < other->address + other->memory_size &&
                other->address < s->address + s->memory_size) return QcomMdtBadHeaders;
        }
    }
    return loads ? QcomMdtOk : QcomMdtNoSegments;
}

int iris_firmware_open(IrisFirmwareImage *image, const void *file, size_t file_bytes,
    uint64_t region_base, size_t region_bytes)
{
    if (!span_valid(image, sizeof(*image)) ||
        (uintptr_t)image % _Alignof(IrisFirmwareImage) || !span_valid(file, file_bytes) ||
        overlaps(image, sizeof(*image), file, file_bytes)) return QcomMdtOutside;
    *image = (IrisFirmwareImage){0};
    image->file = file;
    image->file_bytes = file_bytes;
    image->region_base = region_base;
    image->region_bytes = region_bytes;
    int rc = qcom_mdt_parse(&image->mdt, file_bytes, read_file, image);
    if (!rc) rc = validate(image);
    if (rc) return rc;
    image->metadata_bytes = (size_t)qcom_mdt_metadata_size(&image->mdt);
    image->span = qcom_mdt_span(&image->mdt);
    image->ready = 1;
    return QcomMdtOk;
}

static int output_valid(const IrisFirmwareImage *image, void *to, size_t capacity, size_t needed)
{
    if (!image || !image->ready) return QcomMdtBadHeaders;
    int rc = validate(image);
    if (rc) return rc;
    if (!span_valid(to, capacity) || capacity < needed) return QcomMdtTooSmall;
    if (overlaps(to, capacity, image->file, image->file_bytes) ||
        overlaps(to, capacity, image, sizeof(*image))) return QcomMdtOutside;
    return QcomMdtOk;
}

int iris_firmware_metadata(const IrisFirmwareImage *image, void *to, size_t capacity)
{
    int rc = output_valid(image, to, capacity, image ? image->metadata_bytes : 0);
    if (rc) return rc;
    return qcom_mdt_metadata(&image->mdt, read_file, (void *)image, to, capacity);
}

int iris_firmware_copy(const IrisFirmwareImage *image, void *region, size_t capacity)
{
    int rc = output_valid(image, region, capacity, image ? image->region_bytes : 0);
    if (rc) return rc;
    uint8_t *bytes = region;
    for (size_t i = 0; i < image->region_bytes; ++i) bytes[i] = 0;
    for (unsigned i = 0; i < image->mdt.count; ++i) {
        const QcomMdtSegment *s = &image->mdt.segment[i];
        if (!s->load) continue;
        uint64_t offset = 0;
        /* All placements were checked before the first output write. */
        rc = qcom_mdt_place(&image->mdt, i, image->region_base, image->region_bytes, &offset);
        if (rc) return rc;
        if (s->file_size && read_file((void *)image, s->file_offset, bytes + offset, (size_t)s->file_size))
            return QcomMdtReadError;
    }
    return QcomMdtOk;
}
