// SPDX-License-Identifier: BSD-2-Clause-Patent
/*
 * Bounded read-only FAT32 + Qualcomm split-MDT firmware reader backed by
 * ZornUfsCore26's LUN 4 ("modem_a") reader. Replaces 1179-HoujiFirmware.cpo
 * when --zorn-audio is enabled.
 */
#include <IOKit/IOLib.h>
#include <libkern/libkern.h>
#include <sys/errno.h>
#include "FatVolume.h"
#include "QcomMdt.h"

extern "C" {
int zorn_modem_partition(uint64_t *blocks);
int zorn_modem_read(uint64_t relative_lba, uint32_t blocks, void *to);
}

namespace {

struct Volume {
    FatVolume fat;
    uint64_t bytes;
    uint64_t cached;
    uint8_t block[4096];
};

struct Image {
    QcomMdtSplit split;
    FatFile pieces[QCOM_MDT_MAX_SEGMENTS];
};

Volume *gVolume = nullptr;

int partitionRead(void *context, uint64_t offset, void *to, size_t length)
{
    Volume *v = static_cast<Volume *>(context);
    uint8_t *out = static_cast<uint8_t *>(to);
    if (offset > v->bytes || length > v->bytes - offset || (!to && length)) return EINVAL;
    while (length) {
        const uint64_t lba = offset / 4096u;
        const size_t within = offset % 4096u;
        if (!within && length >= 4096u) {
            uint32_t blocks = static_cast<uint32_t>(length / 4096u);
            if (blocks > 32u) blocks = 32u;
            if (!zorn_modem_read(lba, blocks, out)) return EIO;
            const size_t n = static_cast<size_t>(blocks) * 4096u;
            out += n;
            offset += n;
            length -= n;
        } else {
            if (v->cached != lba) {
                v->cached = UINT64_MAX;
                if (!zorn_modem_read(lba, 1u, v->block)) return EIO;
                v->cached = lba;
            }
            size_t n = 4096u - within;
            if (n > length) n = length;
            memcpy(out, v->block + within, n);
            out += n;
            offset += n;
            length -= n;
        }
    }
    return 0;
}

int mountVolume()
{
    if (gVolume) return 0;
    uint64_t blocks = 0;
    if (!zorn_modem_partition(&blocks)) return ENXIO;
    if (!blocks || blocks > UINT64_MAX / 4096u) return EINVAL;
    Volume *v = static_cast<Volume *>(IOMalloc(sizeof(Volume)));
    if (!v) return ENOMEM;
    bzero(v, sizeof(*v));
    v->bytes = blocks * 4096u;
    v->cached = UINT64_MAX;
    const int rc = fat_mount(&v->fat, v->bytes, partitionRead, v);
    if (rc) {
        IOFree(v, sizeof(*v));
        return EFTYPE;
    }
    gVolume = v;
    return 0;
}

int pieceRead(void *context, unsigned index, uint64_t offset, void *to, size_t length)
{
    Image *m = static_cast<Image *>(context);
    if (index >= m->split.count) return EINVAL;
    return fat_read(&gVolume->fat, &m->pieces[index], offset, to, length);
}

}  // namespace

extern "C" int houji_fw_open(const char *name, void **handle, uint64_t *size)
{
    if (!name || !handle || !size || (strcmp(name, "adsp") && strcmp(name, "adsp_dtb"))) {
        return EINVAL;
    }
    *handle = nullptr;
    *size = 0;
    int rc = mountVolume();
    if (rc) return rc;
    Image *m = static_cast<Image *>(IOMalloc(sizeof(Image)));
    if (!m) return ENOMEM;
    bzero(m, sizeof(*m));
    char path[48];
    FatFile headers = {};
    snprintf(path, sizeof(path), "image/%s.b00", name);
    rc = fat_open(&gVolume->fat, path, &headers);
    if (rc) rc = (rc == FatNotFound) ? ENOENT : EIO;
    if (!rc && (headers.size < 52 || headers.size > 65536)) rc = EFTYPE;
    uint8_t *bytes = nullptr;
    if (!rc) {
        bytes = static_cast<uint8_t *>(IOMalloc(headers.size));
        if (!bytes) rc = ENOMEM;
    }
    if (!rc && fat_read(&gVolume->fat, &headers, 0, bytes, headers.size)) rc = EIO;
    if (!rc && qcom_mdt_split(&m->split, bytes, headers.size)) rc = EFTYPE;
    if (bytes) IOFree(bytes, headers.size);
    for (unsigned i = 0; !rc && i < m->split.count; ++i) {
        if (!m->split.piece[i].size) continue;
        snprintf(path, sizeof(path), "image/%s.b%02u", name, i);
        if (fat_open(&gVolume->fat, path, &m->pieces[i])) rc = ENOENT;
        else if (m->pieces[i].size != m->split.piece[i].size) rc = EFTYPE;
    }
    if (rc) {
        IOFree(m, sizeof(*m));
        return rc;
    }
    *handle = m;
    *size = m->split.size;
    return 0;
}

extern "C" int houji_fw_read(void *handle, uint64_t offset, void *to, size_t length)
{
    if (!handle || (!to && length) || !gVolume) return EINVAL;
    Image *m = static_cast<Image *>(handle);
    return qcom_mdt_split_read(&m->split, pieceRead, m, offset, to, length) ? EIO : 0;
}

extern "C" void houji_fw_close(void *handle)
{
    if (handle) IOFree(handle, sizeof(Image));
}
