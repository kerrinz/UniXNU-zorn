// SPDX-License-Identifier: BSD-2-Clause-Patent
/*
 * Bounded read-only FAT32 + Qualcomm split-MDT firmware reader backed by
 * ZornUfsCore26's LUN 4 ("modem_a" and "modemfirmware_a") reader. Replaces 1179-HoujiFirmware.cpo
 * when --zorn-audio is enabled.
 */
#include <IOKit/IOLib.h>
#include <libkern/libkern.h>
#include <sys/errno.h>
#include "FatVolume.h"
#include "QcomMdt.h"

extern "C" {
int zorn_fw_partition(bool mpss, uint64_t *blocks);
int zorn_fw_read(bool mpss, uint64_t relative_lba, uint32_t blocks, void *to);
}

namespace {

struct Volume {
    bool mpss;
    FatVolume fat;
    uint64_t bytes;
    uint64_t cached;
    uint8_t block[4096];
};

struct Image {
    Volume *volume;
    QcomMdtSplit split;
    FatFile pieces[QCOM_MDT_MAX_SEGMENTS];
};

Volume *gVolumes[2] = {};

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
            if (!zorn_fw_read(v->mpss, lba, blocks, out)) return EIO;
            const size_t n = static_cast<size_t>(blocks) * 4096u;
            out += n;
            offset += n;
            length -= n;
        } else {
            if (v->cached != lba) {
                v->cached = UINT64_MAX;
                if (!zorn_fw_read(v->mpss, lba, 1u, v->block)) return EIO;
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

int mountVolume(bool mpss, Volume *&gVolume)
{
    if (gVolume) return 0;
    uint64_t blocks = 0;
    if (!zorn_fw_partition(mpss, &blocks)) return ENXIO;
    if (!blocks || blocks > UINT64_MAX / 4096u) return EINVAL;
    Volume *v = static_cast<Volume *>(IOMalloc(sizeof(Volume)));
    if (!v) return ENOMEM;
    bzero(v, sizeof(*v));
    v->mpss = mpss;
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
    return fat_read(&m->volume->fat, &m->pieces[index], offset, to, length);
}

}  // namespace

extern "C" int houji_fw_open(const char *name, void **handle, uint64_t *size)
{
    if (!name || !handle || !size || (strcmp(name, "adsp") && strcmp(name, "adsp_dtb") &&
        strcmp(name, "modem") && strcmp(name, "modem_dtb") && strcmp(name, "ipa_fws"))) {
        return EINVAL;
    }
    *handle = nullptr;
    *size = 0;
    const bool mpss = !strcmp(name, "modem") || !strcmp(name, "modem_dtb");
    Volume *&volume = gVolumes[mpss ? 1 : 0];
    int rc = mountVolume(mpss, volume);
    if (rc) return rc;
    Image *m = static_cast<Image *>(IOMalloc(sizeof(Image)));
    if (!m) return ENOMEM;
    bzero(m, sizeof(*m));
    m->volume = volume;
    char path[48];
    FatFile headers = {};
    snprintf(path, sizeof(path), "image/%s.b00", name);
    rc = fat_open(&m->volume->fat, path, &headers);
    if (rc) rc = (rc == FatNotFound) ? ENOENT : EIO;
    if (!rc && (headers.size < 52 || headers.size > 65536)) rc = EFTYPE;
    uint8_t *bytes = nullptr;
    if (!rc) {
        bytes = static_cast<uint8_t *>(IOMalloc(headers.size));
        if (!bytes) rc = ENOMEM;
    }
    if (!rc && fat_read(&m->volume->fat, &headers, 0, bytes, headers.size)) rc = EIO;
    if (!rc && qcom_mdt_split(&m->split, bytes, headers.size)) rc = EFTYPE;
    if (bytes) IOFree(bytes, headers.size);
    for (unsigned i = 0; !rc && i < m->split.count; ++i) {
        if (!m->split.piece[i].size) continue;
        snprintf(path, sizeof(path), "image/%s.b%02u", name, i);
        if (fat_open(&m->volume->fat, path, &m->pieces[i])) rc = ENOENT;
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
    if (!handle || (!to && length)) return EINVAL;
    Image *m = static_cast<Image *>(handle);
    return qcom_mdt_split_read(&m->split, pieceRead, m, offset, to, length) ? EIO : 0;
}

extern "C" void houji_fw_close(void *handle)
{
    if (handle) IOFree(handle, sizeof(Image));
}

// Read only MPSS carrier files from the already verified modemfirmware_a.
// Called serially on the transport worker after the PIL copy has finished.
extern "C" bool zorn_mcfg_read(const char *name,uint32_t offset,uint8_t *data,
                               uint32_t length,uint32_t *size)
{
    auto *v=gVolumes[1];
    if (!v || !name || (strncmp(name,"image/modem_pr/",15) && strncmp(name,"image/mcfg/",11))) return false;
    for (const char *p=name; *p; ++p)
        if (*p=='.' && p[1]=='.') return false;
    static char cached[192];
    static FatFile file;
    if (!cached[0] || strcmp(name,cached)) {
        cached[0]=0;
        if (strlen(name)>=sizeof cached || fat_open(&v->fat,name,&file) || file.directory ||
            file.size>8u*1024*1024) return false;
        strlcpy(cached,name,sizeof cached);
    }
    if (size) *size=file.size;
    return !length || (data && !fat_read(&v->fat,&file,offset,data,length));
}
